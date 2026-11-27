// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2014-2019, The Linux Foundation. All rights reserved.
 */
#include <linux/interrupt.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm_wakeup.h>
#include <linux/slab.h>
#include <linux/soc/qcom/smem_state.h>
#include <linux/suspend.h>

#define PROC_AWAKE_ID 12
#define AWAKE_BIT BIT(PROC_AWAKE_ID)

struct smp2p_sleepstate {
	struct device *dev;
	struct qcom_smem_state *state;
	struct wakeup_source *notify_ws;
	struct notifier_block pm_nb;
};

static int sleepstate_pm_notifier(struct notifier_block *nb,
				  unsigned long event, void *unused)
{
	struct smp2p_sleepstate *sleepstate =
		container_of(nb, struct smp2p_sleepstate, pm_nb);
	int ret;

	switch (event) {
	case PM_SUSPEND_PREPARE:
		ret = qcom_smem_state_update_bits(sleepstate->state, AWAKE_BIT, 0);
		break;
	case PM_POST_SUSPEND:
		ret = qcom_smem_state_update_bits(sleepstate->state,
						 AWAKE_BIT, AWAKE_BIT);
		break;
	default:
		return NOTIFY_DONE;
	}

	if (ret)
		dev_err(sleepstate->dev, "failed to update sleep state: %d\n", ret);
	return notifier_from_errno(ret);
}

static irqreturn_t smp2p_sleepstate_handler(int irq, void *data)
{
	struct smp2p_sleepstate *sleepstate = data;

	__pm_wakeup_event(sleepstate->notify_ws, 100);
	return IRQ_HANDLED;
}

static void smp2p_sleepstate_ws_unregister(void *data)
{
	wakeup_source_unregister(data);
}

static void smp2p_sleepstate_pm_unregister(void *data)
{
	struct smp2p_sleepstate *sleepstate = data;

	unregister_pm_notifier(&sleepstate->pm_nb);
}

static int smp2p_sleepstate_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct smp2p_sleepstate *sleepstate;
	unsigned int bit;
	int ret, irq;

	sleepstate = devm_kzalloc(dev, sizeof(*sleepstate), GFP_KERNEL);
	if (!sleepstate)
		return -ENOMEM;
	sleepstate->dev = dev;
	sleepstate->state = devm_qcom_smem_state_get(dev, NULL, &bit);
	if (IS_ERR(sleepstate->state))
		return dev_err_probe(dev, PTR_ERR(sleepstate->state),
				     "failed to get sleepstate SMEM state\n");
	ret = qcom_smem_state_update_bits(sleepstate->state,
					  AWAKE_BIT, AWAKE_BIT);
	if (ret)
		return ret;

	sleepstate->notify_ws = wakeup_source_register(dev, "smp2p-sleepstate");
	if (!sleepstate->notify_ws)
		return -ENOMEM;
	ret = devm_add_action_or_reset(dev, smp2p_sleepstate_ws_unregister,
				      sleepstate->notify_ws);
	if (ret)
		return ret;

	irq = platform_get_irq_byname(pdev, "smp2p-sleepstate-in");
	if (irq < 0)
		return irq;
	ret = devm_request_threaded_irq(dev, irq, NULL,
				       smp2p_sleepstate_handler,
				       IRQF_ONESHOT | IRQF_TRIGGER_RISING,
				       "smp2p_sleepstate", sleepstate);
	if (ret)
		return ret;

	sleepstate->pm_nb.notifier_call = sleepstate_pm_notifier;
	sleepstate->pm_nb.priority = INT_MAX;
	ret = register_pm_notifier(&sleepstate->pm_nb);
	if (ret)
		return ret;
	return devm_add_action_or_reset(dev, smp2p_sleepstate_pm_unregister,
				       sleepstate);
}

static const struct of_device_id smp2p_slst_match_table[] = {
	{ .compatible = "qcom,smp2p-sleepstate" },
	{ }
};
MODULE_DEVICE_TABLE(of, smp2p_slst_match_table);

static struct platform_driver smp2p_sleepstate_driver = {
	.probe = smp2p_sleepstate_probe,
	.driver = {
		.name = "smp2p_sleepstate",
		.of_match_table = smp2p_slst_match_table,
	},
};
module_platform_driver(smp2p_sleepstate_driver);

MODULE_DESCRIPTION("Shima SMP2P sleep state");
MODULE_LICENSE("GPL v2");
