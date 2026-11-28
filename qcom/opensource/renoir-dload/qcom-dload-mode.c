// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (c) 2020, The Linux Foundation. All rights reserved. */
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/panic_notifier.h>
#include <linux/platform_device.h>
#include <linux/qcom_scm.h>
#include <linux/reboot.h>
#include <soc/qcom/minidump.h>

#define QCOM_DOWNLOAD_NODUMP	0x00
#define QCOM_DOWNLOAD_FULLDUMP	0x10
#define QCOM_DOWNLOAD_MINIDUMP	0x20
#define QCOM_DOWNLOAD_BOTHDUMP	(QCOM_DOWNLOAD_FULLDUMP | \
				 QCOM_DOWNLOAD_MINIDUMP)
#define QCOM_DOWNLOAD_DEST_EMMC	2

struct qcom_dload {
	struct notifier_block panic_nb;
	struct notifier_block reboot_nb;
	void __iomem *dest_addr;
	phys_addr_t mode_addr;
	u32 saved_dest;
	u32 saved_mode;
	bool in_panic;
};

static char *rawdump_marker;
module_param(rawdump_marker, charp, 0400);
MODULE_PARM_DESC(rawdump_marker, "Marker identifying an armed Renoir rawdump boot");
static bool armed;
module_param(armed, bool, 0444);

static int read_dload_mode_addr(phys_addr_t *addr)
{
	struct device_node *scm, *tcsr_np;
	struct of_phandle_args tcsr;
	struct resource res;
	int ret;

	scm = of_find_compatible_node(NULL, NULL, "qcom,scm");
	if (!scm)
		return -ENODEV;
	ret = of_parse_phandle_with_fixed_args(scm, "qcom,dload-mode", 1, 0,
					       &tcsr);
	of_node_put(scm);
	if (ret)
		return ret;

	tcsr_np = tcsr.np;
	ret = of_address_to_resource(tcsr_np, 0, &res);
	of_node_put(tcsr_np);
	if (ret)
		return ret;
	if (!IS_ALIGNED(tcsr.args[0], sizeof(u32)) ||
	    (u64)tcsr.args[0] + sizeof(u32) > resource_size(&res))
		return -EINVAL;

	*addr = res.start + tcsr.args[0];
	return 0;
}

static int set_dump_mode(struct qcom_dload *dload, u32 mode)
{
	u32 readback;
	int ret;

	if ((mode & QCOM_DOWNLOAD_MINIDUMP) && !msm_minidump_enabled())
		return -ENODEV;

	ret = qcom_scm_io_writel(dload->mode_addr, mode);
	if (ret)
		return ret;
	ret = qcom_scm_io_readl(dload->mode_addr, &readback);
	if (ret)
		return ret;
	return readback == mode ? 0 : -EIO;
}

static int qcom_dload_panic(struct notifier_block *nb, unsigned long event,
			    void *ptr)
{
	struct qcom_dload *dload = container_of(nb, struct qcom_dload, panic_nb);
	int ret;

	dload->in_panic = true;
	ret = set_dump_mode(dload, QCOM_DOWNLOAD_BOTHDUMP);
	if (ret)
		pr_emerg("qcom-dload-mode: failed to arm minidump during panic: %d\n",
			 ret);
	return NOTIFY_OK;
}

static int qcom_dload_reboot(struct notifier_block *nb, unsigned long event,
			     void *ptr)
{
	struct qcom_dload *dload = container_of(nb, struct qcom_dload, reboot_nb);

	if (!dload->in_panic) {
		qcom_scm_io_writel(dload->mode_addr, dload->saved_mode);
		writel(dload->saved_dest, dload->dest_addr);
		readl(dload->dest_addr);
	}
	return NOTIFY_DONE;
}

static int qcom_dload_probe(struct platform_device *pdev)
{
	struct qcom_dload *dload;
	struct device_node *imem;
	int ret;

	if (!rawdump_marker || !*rawdump_marker)
		return -EINVAL;
	if (!qcom_scm_is_available())
		return -EPROBE_DEFER;

	dload = devm_kzalloc(&pdev->dev, sizeof(*dload), GFP_KERNEL);
	if (!dload)
		return -ENOMEM;

	ret = read_dload_mode_addr(&dload->mode_addr);
	if (ret)
		return dev_err_probe(&pdev->dev, ret, "cannot locate SCM dload register\n");
	ret = qcom_scm_io_readl(dload->mode_addr, &dload->saved_mode);
	if (ret)
		return dev_err_probe(&pdev->dev, ret, "cannot read SCM dload register\n");

	imem = of_find_compatible_node(NULL, NULL, "qcom,msm-imem-dload-type");
	if (!imem)
		return dev_err_probe(&pdev->dev, -ENODEV, "missing dload destination node\n");
	dload->dest_addr = of_iomap(imem, 0);
	of_node_put(imem);
	if (!dload->dest_addr)
		return dev_err_probe(&pdev->dev, -ENOMEM, "cannot map dload destination\n");
	dload->saved_dest = readl(dload->dest_addr);

	if (!msm_minidump_enabled()) {
		ret = -EPROBE_DEFER;
		goto unmap_dest;
	}

	writel(QCOM_DOWNLOAD_DEST_EMMC, dload->dest_addr);
	if (readl(dload->dest_addr) != QCOM_DOWNLOAD_DEST_EMMC) {
		ret = -EIO;
		goto restore_dest;
	}
	ret = set_dump_mode(dload, QCOM_DOWNLOAD_BOTHDUMP);
	if (ret)
		goto restore_dest;

	dload->panic_nb.notifier_call = qcom_dload_panic;
	dload->panic_nb.priority = INT_MAX;
	ret = atomic_notifier_chain_register(&panic_notifier_list,
					     &dload->panic_nb);
	if (ret)
		goto restore_mode;

	dload->reboot_nb.notifier_call = qcom_dload_reboot;
	dload->reboot_nb.priority = 255;
	ret = register_reboot_notifier(&dload->reboot_nb);
	if (ret)
		goto unregister_panic;

	platform_set_drvdata(pdev, dload);
	WRITE_ONCE(armed, true);
	dev_info(&pdev->dev, "EMMC rawdump armed: %s, mode=0x%x\n",
		 rawdump_marker, QCOM_DOWNLOAD_BOTHDUMP);
	return 0;

unregister_panic:
	atomic_notifier_chain_unregister(&panic_notifier_list, &dload->panic_nb);
restore_mode:
	qcom_scm_io_writel(dload->mode_addr, dload->saved_mode);
restore_dest:
	writel(dload->saved_dest, dload->dest_addr);
	readl(dload->dest_addr);
unmap_dest:
	iounmap(dload->dest_addr);
	return ret;
}

static int qcom_dload_remove(struct platform_device *pdev)
{
	struct qcom_dload *dload = platform_get_drvdata(pdev);

	WRITE_ONCE(armed, false);
	atomic_notifier_chain_unregister(&panic_notifier_list, &dload->panic_nb);
	unregister_reboot_notifier(&dload->reboot_nb);
	if (dload->dest_addr)
		iounmap(dload->dest_addr);
	return 0;
}

static const struct of_device_id qcom_dload_match[] = {
	{ .compatible = "qcom,dload-mode" },
	{}
};
MODULE_DEVICE_TABLE(of, qcom_dload_match);

static struct platform_driver qcom_dload_driver = {
	.probe = qcom_dload_probe,
	.remove = qcom_dload_remove,
	.driver = {
		.name = "qcom-dload-mode",
		.of_match_table = qcom_dload_match,
	},
};
module_platform_driver(qcom_dload_driver);

MODULE_IMPORT_NS(MINIDUMP);
MODULE_DESCRIPTION("Renoir Qualcomm minidump destination and panic mode driver");
MODULE_LICENSE("GPL v2");
