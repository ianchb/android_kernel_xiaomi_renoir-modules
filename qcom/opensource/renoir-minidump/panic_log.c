// SPDX-License-Identifier: GPL-2.0-only
#include <linux/kmsg_dump.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/reboot.h>
#include <linux/sizes.h>
#include <generated/utsrelease.h>
#include <soc/qcom/minidump.h>
#include "minidump_private.h"

static char marker[64];
module_param_string(marker, marker, sizeof(marker), 0400);
static char *log_page;
static u64 probe_ns;

static void snapshot(struct kmsg_dumper *dumper, enum kmsg_dump_reason reason)
{
	struct kmsg_dump_iter iter;
	size_t header, used = 0;

	header = scnprintf(log_page, SZ_64K, "Renoir %s %s probe_ns=%llu %s\n",
			   UTS_RELEASE, marker, probe_ns,
			   reason == KMSG_DUMP_PANIC ? "PANIC" : "ARMED");
	kmsg_dump_rewind(&iter);
	kmsg_dump_get_buffer(&iter, true, log_page + header,
			     SZ_64K - header - 1, &used);
	memset(log_page + header + used, 0, SZ_64K - header - used);
	/* Make the complete region visible before the firmware can collect it. */
	wmb();
	if (reason == KMSG_DUMP_PANIC)
		WRITE_ONCE(reboot_mode, REBOOT_WARM);
}

static struct kmsg_dumper dumper = {
	.dump = snapshot,
	.max_reason = KMSG_DUMP_PANIC,
};

int msm_minidump_log_init(void)
{
	struct md_region region = { .name = "kmsg", .size = SZ_64K };
	int ret;

	if (!marker[0])
		return -EINVAL;

	log_page = (char *)__get_free_pages(GFP_KERNEL | __GFP_ZERO,
					   get_order(SZ_64K));
	if (!log_page)
		return -ENOMEM;

	probe_ns = ktime_get_boottime_ns();
	snapshot(&dumper, KMSG_DUMP_UNDEF);
	ret = kmsg_dump_register(&dumper);
	if (ret)
		goto free_log;

	region.virt_addr = (uintptr_t)log_page;
	region.phys_addr = virt_to_phys(log_page);
	ret = msm_minidump_add_region(&region);
	if (ret < 0)
		goto unregister_log;

	pr_info("Renoir minidump kmsg registered: %s\n", marker);
	return 0;

unregister_log:
	kmsg_dump_unregister(&dumper);
free_log:
	free_pages((unsigned long)log_page, get_order(SZ_64K));
	return ret;
}

MODULE_IMPORT_NS(MINIDUMP);
