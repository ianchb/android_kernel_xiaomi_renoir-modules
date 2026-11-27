// SPDX-License-Identifier: GPL-2.0-only
#include <linux/io.h>
#include <linux/kmsg_dump.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/of_address.h>
#include <linux/qcom_scm.h>
#include <linux/reboot.h>
#include <linux/sizes.h>
#include <generated/utsrelease.h>
#include <soc/qcom/minidump.h>
#include "minidump_private.h"

#define DLOAD_MINI	0x20
#define DLOAD_EMMC	2

static char marker[64];
module_param_string(marker, marker, sizeof(marker), 0400);
static char *log_page;
static u64 probe_ns;
static void __iomem *destination;
static phys_addr_t mode_addr;
static u32 saved_dest, saved_mode;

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
	/* Make the completed snapshot visible before Shima reads it. */
	wmb();
	/* Shima firmware consumes the published DRAM regions across a warm reset. */
	if (reason == KMSG_DUMP_PANIC)
		WRITE_ONCE(reboot_mode, REBOOT_WARM);
}

static struct kmsg_dumper dumper = {
	.dump = snapshot,
	.max_reason = KMSG_DUMP_PANIC,
};

static int disarm(struct notifier_block *nb, unsigned long action, void *unused)
{
	qcom_scm_io_writel(mode_addr, saved_mode);
	writel(saved_dest, destination);
	readl(destination);
	return NOTIFY_DONE;
}

static struct notifier_block normal_reboot = { .notifier_call = disarm };

static int get_mode_address(void)
{
	struct device_node *scm;
	struct of_phandle_args tcsr;
	struct resource res;
	int ret;

	scm = of_find_compatible_node(NULL, NULL, "qcom,scm");
	if (!scm)
		return -ENODEV;
	ret = of_parse_phandle_with_fixed_args(scm, "qcom,dload-mode", 1, 0, &tcsr);
	of_node_put(scm);
	if (ret)
		return ret;
	ret = of_address_to_resource(tcsr.np, 0, &res);
	of_node_put(tcsr.np);
	if (ret)
		return ret;
	if (!IS_ALIGNED(tcsr.args[0], sizeof(u32)) ||
	    (u64)tcsr.args[0] + sizeof(u32) > resource_size(&res))
		return -EINVAL;
	mode_addr = res.start + tcsr.args[0];
	return qcom_scm_io_readl(mode_addr, &saved_mode);
}

int msm_minidump_log_init(void)
{
	struct md_region region = { .name = "kmsg", .size = SZ_64K };
	struct device_node *imem;
	u32 mode;
	int ret;

	if (!marker[0])
		return -EINVAL;
	ret = get_mode_address();
	if (ret)
		return ret;
	imem = of_find_compatible_node(NULL, NULL, "qcom,msm-imem-dload-type");
	if (!imem)
		return -ENODEV;
	destination = of_iomap(imem, 0);
	of_node_put(imem);
	if (!destination)
		return -ENOMEM;
	saved_dest = readl(destination);
	ret = -ENOMEM;
	log_page = (char *)__get_free_pages(GFP_KERNEL | __GFP_ZERO, get_order(SZ_64K));
	if (!log_page)
		goto unmap;
	probe_ns = ktime_get_boottime_ns();
	snapshot(&dumper, KMSG_DUMP_UNDEF);
	ret = kmsg_dump_register(&dumper);
	if (ret)
		goto free_log;
	ret = register_reboot_notifier(&normal_reboot);
	if (ret)
		goto unregister_log;
	region.virt_addr = (uintptr_t)log_page;
	region.phys_addr = virt_to_phys(log_page);
	ret = msm_minidump_add_region(&region);
	if (ret < 0)
		goto unregister_reboot;
	writel(DLOAD_EMMC, destination);
	ret = -EIO;
	if (readl(destination) != DLOAD_EMMC)
		goto restore;
	ret = qcom_scm_io_writel(mode_addr, DLOAD_MINI);
	if (!ret)
		ret = qcom_scm_io_readl(mode_addr, &mode);
	if (!ret && mode != DLOAD_MINI)
		ret = -EIO;
	if (!ret) {
		pr_info("Renoir rawdump armed: %s\n", marker);
		return 0;
	}
restore:
	disarm(NULL, 0, NULL);
	/* Keep published memory alive if firmware can still reference it. */
	if (msm_minidump_remove_region(&region) < 0)
		return ret;
unregister_reboot:
	unregister_reboot_notifier(&normal_reboot);
unregister_log:
	kmsg_dump_unregister(&dumper);
free_log:
	free_pages((unsigned long)log_page, get_order(SZ_64K));
unmap:
	iounmap(destination);
	return ret;
}

MODULE_IMPORT_NS(MINIDUMP);
