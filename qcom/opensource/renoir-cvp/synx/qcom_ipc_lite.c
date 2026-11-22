// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2021, The Linux Foundation. All rights reserved.
 * Copyright (c) 2022, Qualcomm Innovation Center, Inc. All rights reserved.
 */

#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/rpmsg.h>
#include <dt-bindings/soc/qcom,ipcc.h>

#include "qcom_ipc_lite.h"

#define IPCLITE_GLINK_GUID      "ipcliteglink-apps-dsp"
#define IPCC_CLIENT_CDSP        6

static struct ipc_lite_channel channel_info;
static struct ipc_lite_client ipc_client;
static DEFINE_SPINLOCK(client_lock);
static DEFINE_MUTEX(channel_lock);

int ipc_lite_register_client(IPCC_Client cb_func_ptr, void *priv)
{
	unsigned long flags;
	int ret = 0;

	spin_lock_irqsave(&client_lock, flags);
	if (cb_func_ptr && ipc_client.callback) {
		ret = -EBUSY;
	} else {
		ipc_client.callback = cb_func_ptr;
		ipc_client.priv_data = priv;
	}
	spin_unlock_irqrestore(&client_lock, flags);
	return ret;
}
EXPORT_SYMBOL(ipc_lite_register_client);

int ipc_lite_msg_send(int32_t client_id, uint64_t data, int allow_wait)
{
	int ret;

	if (client_id != IPCC_CLIENT_CDSP)
		return -EINVAL;
	if (allow_wait)
		mutex_lock(&channel_lock);
	else if (!mutex_trylock(&channel_lock))
		return -EAGAIN;

	if (!channel_info.rpdev)
		ret = -ENODEV;
	else if (allow_wait)
		ret = rpmsg_send(channel_info.rpdev->ept, &data, sizeof(data));
	else
		ret = rpmsg_trysend(channel_info.rpdev->ept, &data, sizeof(data));
	mutex_unlock(&channel_lock);
	return ret;
}
EXPORT_SYMBOL(ipc_lite_msg_send);

static int ipc_lite_rpmsg_callback(struct rpmsg_device *rpdev,
	void *data, int len, void *priv, u32 addr)
{
	unsigned long flags;
	u64 msg;
	int ret = 0;

	if (!data || len != sizeof(msg))
		return -EINVAL;
	memcpy(&msg, data, sizeof(msg));
	spin_lock_irqsave(&client_lock, flags);
	if (ipc_client.callback)
		ret = ipc_client.callback(IPCC_CLIENT_CDSP, msg, ipc_client.priv_data);
	spin_unlock_irqrestore(&client_lock, flags);
	return ret;
}

static int ipc_lite_rpmsg_probe(struct rpmsg_device *rpdev)
{
	int err = 0;

	VERIFY(err, !IS_ERR_OR_NULL(rpdev));
	if (err)
		return -ENODEV;

	mutex_lock(&channel_lock);
	channel_info.rpdev = rpdev;
	mutex_unlock(&channel_lock);
	dev_info(&rpdev->dev, "rpmsg_probe for ipc_lite done\n");

	return err;
}

static void ipc_lite_rpmsg_remove(struct rpmsg_device *rpdev)
{
	int err = 0;

	VERIFY(err, !IS_ERR_OR_NULL(rpdev));
	if (err) {
		err = -ENODEV;
		return;
	}
	mutex_lock(&channel_lock);
	if (channel_info.rpdev == rpdev)
		channel_info.rpdev = NULL;
	mutex_unlock(&channel_lock);
}

static const struct rpmsg_device_id ipc_lite_rpmsg_id_table[] = {
	{ IPCLITE_GLINK_GUID },
	{ },
};

static struct rpmsg_driver ipc_lite_rpmsg_client = {
	.id_table = ipc_lite_rpmsg_id_table,
	.probe = ipc_lite_rpmsg_probe,
	.remove = ipc_lite_rpmsg_remove,
	.callback = ipc_lite_rpmsg_callback,
	.drv = {
		.name = "qcom,msm_ipclite_rpmsg",
	},
};

module_rpmsg_driver(ipc_lite_rpmsg_client);

MODULE_LICENSE("GPL v2");
