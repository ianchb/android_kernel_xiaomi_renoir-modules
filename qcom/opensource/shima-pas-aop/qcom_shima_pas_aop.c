// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2010-2021, The Linux Foundation. All rights reserved.
 */

#include <linux/device.h>
#include <linux/err.h>
#include <linux/mailbox_client.h>
#include <linux/mailbox/qmp_renoir.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/slab.h>
#include <linux/remoteproc/qcom_shima_pas_aop.h>

#define MAX_LEN 96

/* Shima PAS clients use separate mailbox channels backed by one AOP slot. */
static DEFINE_MUTEX(pas_aop_tx_lock);

struct pil_desc {
	const char *name;
	bool signal_aop;
	struct mbox_chan *mbox;
};

struct qcom_shima_pas_aop {
	struct pil_desc desc;
	struct mbox_client client;
};

static int pil_notify_aop(struct pil_desc *desc, char *status)
{
	struct qmp_pkt pkt;
	char mbox_msg[MAX_LEN] = { 0 };

	if (!desc->signal_aop)
		return 0;

	snprintf(mbox_msg, MAX_LEN,
		"{class: image, res: load_state, name: %s, val: %s}",
		desc->name, status);
	pkt.size = MAX_LEN;
	pkt.data = mbox_msg;

	return mbox_send_message(desc->mbox, &pkt);
}

static void qcom_shima_pas_aop_release(void *data)
{
	struct qcom_shima_pas_aop *aop = data;

	mbox_free_channel(aop->desc.mbox);
}

int qcom_shima_pas_aop_get(struct device *dev, const char *name,
		struct qcom_shima_pas_aop **result)
{
	struct qcom_shima_pas_aop *aop;
	int ret;

	if (!dev->of_node || !name || !result)
		return -EINVAL;
	*result = NULL;
	aop = devm_kzalloc(dev, sizeof(*aop), GFP_KERNEL);
	if (!aop)
		return -ENOMEM;
	aop->desc.name = devm_kstrdup(dev, name, GFP_KERNEL);
	if (!aop->desc.name)
		return -ENOMEM;
	aop->desc.signal_aop = of_property_read_bool(dev->of_node,
						   "qcom,signal-aop");
	if (aop->desc.signal_aop) {
		aop->client.dev = dev;
		aop->client.tx_block = true;
		aop->client.tx_tout = 1000;
		aop->client.knows_txdone = false;
		aop->desc.mbox = mbox_request_channel(&aop->client, 0);
		if (IS_ERR(aop->desc.mbox))
			return PTR_ERR(aop->desc.mbox);
		ret = devm_add_action_or_reset(dev,
				qcom_shima_pas_aop_release, aop);
		if (ret)
			return ret;
	}
	*result = aop;
	return 0;
}
EXPORT_SYMBOL_GPL(qcom_shima_pas_aop_get);

int qcom_shima_pas_aop_set(struct qcom_shima_pas_aop *aop, bool on)
{
	int ret;

	/*
	 * Hold the shared lock until the AOP acknowledges the message.
	 * The mailbox core only advances the channel that completed, so a
	 * request queued on a different PAS channel could otherwise stall.
	 */
	mutex_lock(&pas_aop_tx_lock);
	ret = pil_notify_aop(&aop->desc, on ? "on" : "off");
	mutex_unlock(&pas_aop_tx_lock);
	if (ret < 0)
		dev_err(aop->client.dev, "AOP load-state %s %s failed: %d\n",
			aop->desc.name, on ? "on" : "off", ret);
	return ret < 0 ? ret : 0;
}
EXPORT_SYMBOL_GPL(qcom_shima_pas_aop_set);
MODULE_DESCRIPTION("Qualcomm Shima PAS AOP load-state client");
MODULE_LICENSE("GPL v2");
