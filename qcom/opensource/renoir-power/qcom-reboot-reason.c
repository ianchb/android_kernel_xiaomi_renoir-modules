// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (c) 2019 The Linux Foundation. All rights reserved. */
#include <linux/device.h>
#include <linux/module.h>
#include <linux/nvmem-consumer.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/panic_notifier.h>
#include <linux/platform_device.h>
#include <linux/reboot.h>
#include <linux/regmap.h>

#include <linux/input/qpnp-power-on.h>

struct qcom_reboot_reason {
	struct device *dev;
	struct regmap *regmap;
	unsigned int reg, shift, mask;
	bool in_panic;
	struct notifier_block reboot_nb, restart_nb, panic_nb;
};

static const struct {
	const char *cmd;
	u8 code;
} reboot_reasons[] = {
	{ "recovery", PON_RESTART_REASON_RECOVERY },
	{ "bootloader", PON_RESTART_REASON_BOOTLOADER },
	{ "rtc", PON_RESTART_REASON_RTC },
	{ "dm-verity device corrupted", PON_RESTART_REASON_DMVERITY_CORRUPTED },
	{ "dm-verity enforcing", PON_RESTART_REASON_DMVERITY_ENFORCE },
	{ "keys clear", PON_RESTART_REASON_KEYS_CLEAR },
	{ "panic", PON_RESTART_REASON_PANIC },
};

static void record_reason(struct qcom_reboot_reason *reboot, u8 reason)
{
	int ret;

	ret = regmap_update_bits(reboot->regmap, reboot->reg, reboot->mask,
				(unsigned int)reason << reboot->shift);
	if (ret)
		dev_err(reboot->dev, "cannot record reboot reason %#x: %d\n",
			reason, ret);
}

static int qcom_reboot_reason_reboot(struct notifier_block *nb,
				    unsigned long event, void *data)
{
	struct qcom_reboot_reason *reboot =
		container_of(nb, struct qcom_reboot_reason, reboot_nb);
	const char *cmd = data;
	u8 code = PON_RESTART_REASON_NORMAL;
	int i;

	if (READ_ONCE(reboot->in_panic))
		return NOTIFY_DONE;
	if (cmd)
		for (i = 0; i < ARRAY_SIZE(reboot_reasons); i++)
			if (!strcmp(cmd, reboot_reasons[i].cmd)) {
				code = reboot_reasons[i].code;
				break;
			}
	record_reason(reboot, code);
	return NOTIFY_DONE;
}

static int qcom_reboot_reason_restart(struct notifier_block *nb,
				     unsigned long event, void *data)
{
	struct qcom_reboot_reason *reboot =
		container_of(nb, struct qcom_reboot_reason, restart_nb);
	const char *cmd = data;

	if (!READ_ONCE(reboot->in_panic) && cmd && !strcmp(cmd, "lp_kthread"))
		record_reason(reboot, 0x28);
	return NOTIFY_DONE;
}

static int qcom_reboot_reason_panic(struct notifier_block *nb,
				   unsigned long event, void *data)
{
	struct qcom_reboot_reason *reboot =
		container_of(nb, struct qcom_reboot_reason, panic_nb);

	WRITE_ONCE(reboot->in_panic, true);
	record_reason(reboot, PON_RESTART_REASON_PANIC);
	return NOTIFY_DONE;
}

static void put_supplier(void *data)
{
	put_device(data);
}

/* Resolve the real cell and its fast-I/O SPMI regmap before atomic callbacks. */
static int qcom_reboot_reason_get_cell(struct platform_device *pdev,
				     struct qcom_reboot_reason *reboot)
{
	struct device *dev = &pdev->dev;
	struct platform_device *supplier;
	struct device_node *cell, *sdam;
	struct nvmem_cell *nvmem;
	u32 base, reg[2], bits[2];
	int index, ret;

	nvmem = devm_nvmem_cell_get(dev, "restart_reason");
	if (IS_ERR(nvmem))
		return PTR_ERR(nvmem);
	index = of_property_match_string(dev->of_node, "nvmem-cell-names",
					"restart_reason");
	if (index < 0)
		return index;
	cell = of_parse_phandle(dev->of_node, "nvmem-cells", index);
	if (!cell)
		return -EINVAL;
	sdam = of_get_parent(cell);
	ret = -EINVAL;
	if (!of_device_is_compatible(sdam, "qcom,spmi-sdam"))
		goto put_nodes;
	if (of_property_read_u32(sdam, "reg", &base) ||
	    of_property_read_u32_array(cell, "reg", reg, 2) ||
	    of_property_read_u32_array(cell, "bits", bits, 2))
		goto put_nodes;
	if (base > 0xff00 || reg[0] < 0x40 || reg[0] > 0xff ||
	    reg[1] != 1 || bits[0] != 1 || bits[1] != 7)
		goto put_nodes;
	supplier = of_find_device_by_node(sdam);
	if (!supplier) {
		ret = -EPROBE_DEFER;
		goto put_nodes;
	}
	ret = devm_add_action_or_reset(dev, put_supplier, &supplier->dev);
	if (ret)
		goto put_nodes;
	if (!supplier->dev.parent ||
	    !of_device_is_compatible(supplier->dev.parent->of_node,
				     "qcom,spmi-pmic")) {
		ret = -EINVAL;
		goto put_nodes;
	}
	reboot->regmap = dev_get_regmap(supplier->dev.parent, NULL);
	if (!reboot->regmap) {
		ret = -EPROBE_DEFER;
		goto put_nodes;
	}
	if (!device_link_add(dev, &supplier->dev, DL_FLAG_AUTOREMOVE_CONSUMER)) {
		ret = -ENOMEM;
		goto put_nodes;
	}
	reboot->reg = base + reg[0];
	reboot->shift = bits[0];
	reboot->mask = GENMASK(bits[0] + bits[1] - 1, bits[0]);
	ret = 0;
put_nodes:
	of_node_put(sdam);
	of_node_put(cell);
	return ret;
}

static int qcom_reboot_reason_probe(struct platform_device *pdev)
{
	struct qcom_reboot_reason *reboot;
	int ret;

	reboot = devm_kzalloc(&pdev->dev, sizeof(*reboot), GFP_KERNEL);
	if (!reboot)
		return -ENOMEM;
	reboot->dev = &pdev->dev;
	ret = qcom_reboot_reason_get_cell(pdev, reboot);
	if (ret)
		return dev_err_probe(&pdev->dev, ret, "restart cell not ready\n");

	reboot->reboot_nb.notifier_call = qcom_reboot_reason_reboot;
	reboot->reboot_nb.priority = 255;
	ret = register_reboot_notifier(&reboot->reboot_nb);
	if (ret)
		return ret;
	reboot->restart_nb.notifier_call = qcom_reboot_reason_restart;
	reboot->restart_nb.priority = 200;
	ret = register_restart_handler(&reboot->restart_nb);
	if (ret)
		goto unregister_reboot;
	reboot->panic_nb.notifier_call = qcom_reboot_reason_panic;
	reboot->panic_nb.priority = INT_MAX;
	ret = atomic_notifier_chain_register(&panic_notifier_list,
					     &reboot->panic_nb);
	if (ret)
		goto unregister_restart;
	platform_set_drvdata(pdev, reboot);
	return 0;

unregister_restart:
	unregister_restart_handler(&reboot->restart_nb);
unregister_reboot:
	unregister_reboot_notifier(&reboot->reboot_nb);
	return ret;
}

static int qcom_reboot_reason_remove(struct platform_device *pdev)
{
	struct qcom_reboot_reason *reboot = platform_get_drvdata(pdev);

	atomic_notifier_chain_unregister(&panic_notifier_list, &reboot->panic_nb);
	unregister_restart_handler(&reboot->restart_nb);
	unregister_reboot_notifier(&reboot->reboot_nb);
	return 0;
}

static const struct of_device_id qcom_reboot_reason_match[] = {
	{ .compatible = "qcom,reboot-reason" },
	{}
};
MODULE_DEVICE_TABLE(of, qcom_reboot_reason_match);

static struct platform_driver qcom_reboot_reason_driver = {
	.probe = qcom_reboot_reason_probe,
	.remove = qcom_reboot_reason_remove,
	.driver = {
		.name = "qcom-reboot-reason",
		.of_match_table = qcom_reboot_reason_match,
	},
};
module_platform_driver(qcom_reboot_reason_driver);
MODULE_DESCRIPTION("Renoir PMIC reboot reasons with atomic-safe cell access");
MODULE_LICENSE("GPL v2");
