// SPDX-License-Identifier: GPL-2.0-only
#include <linux/kmsg_dump.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/reboot.h>
#include <linux/sizes.h>
#include <linux/workqueue.h>
#include <generated/utsrelease.h>
#include <soc/qcom/minidump.h>
#include "minidump_private.h"

#define LOG_HEADER_SIZE 256

static char marker[64];
module_param_string(marker, marker, sizeof(marker), 0400);
static bool capture_ready;
module_param(capture_ready, bool, 0444);
static char *log_pages[3];
static u64 probe_ns;
static unsigned int next_live;
static bool panicking;
static struct delayed_work refresh_work;

static void snapshot(char *page, bool panic)
{
	struct kmsg_dump_iter iter;
	char header[LOG_HEADER_SIZE];
	size_t header_len, used = 0;

	/* An interrupted refresh must not look like a completed snapshot. */
	WRITE_ONCE(page[0], '\0');
	wmb();
	header_len = scnprintf(header, sizeof(header),
			      "Renoir %s %s probe_ns=%llu %s snapshot_ns=%llu\n",
			      UTS_RELEASE, marker, probe_ns, panic ? "PANIC" : "ARMED",
			      ktime_get_boottime_ns());
	kmsg_dump_rewind(&iter);
	kmsg_dump_get_buffer(&iter, true, page + LOG_HEADER_SIZE,
			     SZ_64K - LOG_HEADER_SIZE - 1, &used);
	memmove(page + header_len, page + LOG_HEADER_SIZE, used);
	memset(page + header_len + used, 0, SZ_64K - header_len - used);
	memcpy(page + 1, header + 1, header_len - 1);
	wmb();
	WRITE_ONCE(page[0], header[0]);
	wmb();
}

static void refresh_log(struct work_struct *work)
{
	if (READ_ONCE(panicking))
		return;
	snapshot(log_pages[next_live], false);
	next_live ^= 1;
	if (!READ_ONCE(panicking))
		schedule_delayed_work(&refresh_work, msecs_to_jiffies(250));
}

static void dump_panic(struct kmsg_dumper *dumper, enum kmsg_dump_reason reason)
{
	WRITE_ONCE(panicking, true);
	/* The panic CPU never waits for or overwrites a live refresh. */
	snapshot(log_pages[2], true);
	WRITE_ONCE(reboot_mode, REBOOT_WARM);
}

static struct kmsg_dumper dumper = {
	.dump = dump_panic,
	.max_reason = KMSG_DUMP_PANIC,
};

int msm_minidump_log_init(void)
{
	struct md_region regions[] = {
		{ .name = "kmsg", .size = SZ_64K },
		{ .name = "kmsg_prev", .size = SZ_64K },
		{ .name = "kmsg_panic", .size = SZ_64K },
	};
	unsigned int allocated = 0, registered = 0;
	int ret;

	if (!marker[0])
		return -EINVAL;

	for (allocated = 0; allocated < ARRAY_SIZE(log_pages); allocated++) {
		log_pages[allocated] = (char *)__get_free_pages(GFP_KERNEL | __GFP_ZERO,
							     get_order(SZ_64K));
		if (!log_pages[allocated]) {
			ret = -ENOMEM;
			goto free_logs;
		}
		regions[allocated].virt_addr = (uintptr_t)log_pages[allocated];
		regions[allocated].phys_addr = virt_to_phys(log_pages[allocated]);
	}
	probe_ns = ktime_get_boottime_ns();
	snapshot(log_pages[0], false);
	snapshot(log_pages[1], false);
	for (registered = 0; registered < ARRAY_SIZE(regions); registered++) {
		ret = msm_minidump_add_region(&regions[registered]);
		if (ret < 0)
			goto remove_regions;
	}
	ret = kmsg_dump_register(&dumper);
	if (ret)
		goto remove_regions;

	INIT_DELAYED_WORK(&refresh_work, refresh_log);
	schedule_delayed_work(&refresh_work, msecs_to_jiffies(250));
	WRITE_ONCE(capture_ready, true);
	pr_info("Renoir minidump live and panic logs registered: %s\n", marker);
	return 0;

remove_regions:
	while (registered) {
		registered--;
		if (msm_minidump_remove_region(&regions[registered]))
			log_pages[registered] = NULL;
	}
free_logs:
	while (allocated)
		free_pages((unsigned long)log_pages[--allocated], get_order(SZ_64K));
	return ret;
}

MODULE_IMPORT_NS(MINIDUMP);
