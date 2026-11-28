// SPDX-License-Identifier: GPL-2.0-only
/* Runtime handoff for the temporary Renoir entry diagnostic watchdog. */
#include <linux/arm-smccc.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/platform_device.h>
#include <linux/sizes.h>
#include <linux/watchdog.h>

#define GH_CONTROL 0x86000005
#define GH_STATUS  0x86000006
#define GH_PET     0x86000007
#define GH_TIME    0x86000008
#define GH_NO_CHANGE 0xffff
#define DIAG_BARK_MS 45000
#define DIAG_BITE_MS 50000

static int diag_wdt_call(u32 command, u32 arg1, u32 arg2,
			struct arm_smccc_res *result)
{
	arm_smccc_1_1_smc(command, arg1, arg2, result);
	return result->a0 ? -EIO : 0;
}

static int diag_wdt_ping(struct watchdog_device *wdd)
{
	struct arm_smccc_res result;

	return diag_wdt_call(GH_PET, 0, 0, &result);
}

static int diag_wdt_start(struct watchdog_device *wdd)
{
	struct arm_smccc_res result;
	int ret;

	ret = diag_wdt_call(GH_STATUS, 0, 0, &result);
	if (ret)
		return ret;
	if (!(result.a1 & 1)) {
		ret = diag_wdt_call(GH_CONTROL, 3, 0, &result);
		if (ret)
			return ret;
	}
	return diag_wdt_ping(wdd);
}

static int diag_wdt_stop(struct watchdog_device *wdd)
{
	struct arm_smccc_res result;

	return diag_wdt_call(GH_CONTROL, 2, 0, &result);
}

static const struct watchdog_info diag_wdt_info = {
	.identity = "Renoir diagnostic GH watchdog",
	.options = WDIOF_KEEPALIVEPING | WDIOF_MAGICCLOSE,
};

static const struct watchdog_ops diag_wdt_ops = {
	.owner = THIS_MODULE,
	.start = diag_wdt_start,
	.stop = diag_wdt_stop,
	.ping = diag_wdt_ping,
};

static int diag_wdt_handoff(struct watchdog_device *wdd)
{
	struct arm_smccc_res result;
	int ret;

	ret = diag_wdt_call(GH_STATUS, 0, 0, &result);
	if (ret)
		return ret;
	/* Only take over a running entry watchdog; never start one implicitly. */
	if (!(result.a1 & 1))
		return -ENODEV;
	ret = diag_wdt_call(GH_TIME, DIAG_BARK_MS, GH_NO_CHANGE, &result);
	if (ret)
		return ret;
	ret = diag_wdt_call(GH_TIME, GH_NO_CHANGE, DIAG_BITE_MS, &result);
	if (ret)
		return ret;
	ret = diag_wdt_ping(wdd);
	if (ret)
		return ret;
	wdd->timeout = DIAG_BITE_MS / 1000;
	wdd->max_hw_heartbeat_ms = DIAG_BITE_MS;
	set_bit(WDOG_HW_RUNNING, &wdd->status);
	return 0;
}

static bool diag_wdt_owned(void __iomem *state)
{
	/* Exact completed entry format; initial watchdog must have been off. */
	return readl(state) == 0x42524e52 && readl(state + 4) == 1 &&
		readl(state + 8) == 11 && !readq(state + 16) &&
		!(readq(state + 24) & 1) && !readq(state + 40) &&
		!readq(state + 48) && !readq(state + 56) &&
		!readq(state + 64) && !readq(state + 72) &&
		(readq(state + 80) & 1);
}

static int diag_wdt_probe(struct platform_device *pdev)
{
	struct device_node *memory;
	struct resource resource;
	struct watchdog_device *wdd;
	void __iomem *state;
	bool valid;
	int ret;

	if (!of_machine_is_compatible("qcom,shima"))
		return -ENODEV;
	if (!IS_ENABLED(CONFIG_WATCHDOG_HANDLE_BOOT_ENABLED))
		return dev_err_probe(&pdev->dev, -EINVAL, "GKI boot-watchdog handling is disabled\n");
	memory = of_parse_phandle(pdev->dev.of_node, "memory-region", 0);
	if (!memory)
		return -ENODEV;
	valid = of_property_read_bool(memory, "no-map");
	ret = of_address_to_resource(memory, 0, &resource);
	of_node_put(memory);
	if (ret || !valid || resource_size(&resource) != SZ_4M)
		return -EINVAL;
	state = ioremap_wc(resource.start, SZ_4K);
	if (!state)
		return -ENOMEM;
	valid = diag_wdt_owned(state);
	iounmap(state);
	if (!valid)
		return dev_err_probe(&pdev->dev, -EINVAL, "no owned entry watchdog to hand over\n");

	wdd = devm_kzalloc(&pdev->dev, sizeof(*wdd), GFP_KERNEL);
	if (!wdd)
		return -ENOMEM;
	wdd->parent = &pdev->dev;
	wdd->info = &diag_wdt_info;
	wdd->ops = &diag_wdt_ops;
	watchdog_set_nowayout(wdd, WATCHDOG_NOWAYOUT);
	watchdog_stop_on_reboot(wdd);
	watchdog_stop_on_unregister(wdd);
	ret = diag_wdt_handoff(wdd);
	if (ret)
		return dev_err_probe(&pdev->dev, ret, "entry watchdog handoff failed\n");
	ret = devm_watchdog_register_device(&pdev->dev, wdd);
	if (ret)
		return dev_err_probe(&pdev->dev, ret, "cannot register watchdog with GKI\n");
	dev_info(&pdev->dev, "entry watchdog handed to GKI: bark=%ums bite=%ums; boot keepalive enabled\n",
		 DIAG_BARK_MS, DIAG_BITE_MS);
	return 0;
}

static const struct of_device_id diag_wdt_match[] = {
	{ .compatible = "xiaomi,renoir-early-rawdump" },
	{}
};
MODULE_DEVICE_TABLE(of, diag_wdt_match);

static struct platform_driver diag_wdt_driver = {
	.probe = diag_wdt_probe,
	.driver = {
		.name = "renoir-diagnostic-watchdog",
		.of_match_table = diag_wdt_match,
	},
};
module_platform_driver(diag_wdt_driver);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("GKI watchdog handoff for the temporary Renoir entry diagnostic");
