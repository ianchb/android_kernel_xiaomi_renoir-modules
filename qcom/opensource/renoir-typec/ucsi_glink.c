// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (c) 2019-2021, The Linux Foundation. All rights reserved. */

#include <linux/bitmap.h>
#include <linux/completion.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/notifier.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/spinlock.h>
#include <linux/workqueue.h>
#include <linux/soc/qcom/pmic_glink.h>
#include <linux/usb/ucsi_glink.h>
#include <asm/unaligned.h>
#include "ucsi.h"

#define MSG_OWNER_UC                    32779
#define MSG_TYPE_REQ_RESP               1
#define UCSI_BUF_SIZE                   48
#define UC_UCSI_READ_BUF_REQ            0x11
#define UC_UCSI_WRITE_BUF_REQ           0x12
#define UC_UCSI_USBC_NOTIFY_IND          0x13
#define UCSI_WAIT_TIME_MS               5000
#define UCSI_MAX_CONNECTORS             127

struct ucsi_read_buf_req_msg {
	struct pmic_glink_hdr hdr;
};
struct ucsi_read_buf_resp_msg {
	struct pmic_glink_hdr hdr;
	u8 buf[UCSI_BUF_SIZE];
	u32 ret_code;
};
struct ucsi_write_buf_req_msg {
	struct pmic_glink_hdr hdr;
	u8 buf[UCSI_BUF_SIZE];
	u32 reserved;
};
struct ucsi_write_buf_resp_msg {
	struct pmic_glink_hdr hdr;
	u32 ret_code;
};
struct ucsi_notify_ind_msg {
	struct pmic_glink_hdr hdr;
	u32 notification;
	u32 receiver;
	u32 reserved;
};

struct ucsi_dev {
	struct device *dev;
	struct pmic_glink_client *client;
	/* Only the ordered lifecycle/CCI workers access this opaque handle. */
	struct ucsi *ucsi;
	struct workqueue_struct *wq;
	struct delayed_work state_work;
	struct work_struct cci_work;
	struct work_struct notify_work;
	struct mutex read_lock;
	struct mutex write_lock;
	spinlock_t io_lock;
	struct completion read_ack;
	struct completion write_ack;
	struct completion command_ack;
	bool read_pending;
	bool write_pending;
	bool command_pending;
	int read_result;
	int write_result;
	int command_result;
	u32 command_completion;
	u8 read_buf[UCSI_BUF_SIZE];
	u8 last_command;
	u8 num_connectors;
	DECLARE_BITMAP(connectors_pending, UCSI_MAX_CONNECTORS + 1);
	atomic_t state;
	atomic_t generation;
	atomic_t reset_pending;
	bool ready;
	bool stopping;
	bool io_online;
};

static BLOCKING_NOTIFIER_HEAD(ucsi_glink_notifier);
static DEFINE_MUTEX(ucsi_event_lock);
static struct ucsi_glink_constat_info ucsi_last_event;
static bool ucsi_event_valid;

int register_ucsi_glink_notifier(struct notifier_block *nb)
{
	int ret;

	mutex_lock(&ucsi_event_lock);
	ret = blocking_notifier_chain_register(&ucsi_glink_notifier, nb);
	/* Replay only an actual firmware status, never a fabricated default. */
	if (!ret && ucsi_event_valid)
		nb->notifier_call(nb, 0, &ucsi_last_event);
	mutex_unlock(&ucsi_event_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(register_ucsi_glink_notifier);

int unregister_ucsi_glink_notifier(struct notifier_block *nb)
{
	int ret;

	mutex_lock(&ucsi_event_lock);
	ret = blocking_notifier_chain_unregister(&ucsi_glink_notifier, nb);
	mutex_unlock(&ucsi_event_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(unregister_ucsi_glink_notifier);

static bool validate_ucsi_msg(unsigned int offset, size_t len)
{
	return offset < UCSI_BUF_SIZE && len && len <= UCSI_BUF_SIZE - offset;
}

static void ucsi_decode_accessory(const struct ucsi_connector_status *status,
				 struct ucsi_glink_constat_info *info)
{
	u8 type = UCSI_CONSTAT_PARTNER_TYPE(status->flags);
	u8 flags = UCSI_CONSTAT_PARTNER_FLAGS(status->flags);

	memset(info, 0, sizeof(*info));
	info->connect = !!(status->flags & UCSI_CONSTAT_CONNECTED);
	info->partner_change = !!(status->change & UCSI_CONSTAT_PARTNER_CHANGE);
	info->acc = TYPEC_ACCESSORY_NONE;
	if (!info->connect)
		return;
	switch (type) {
	case UCSI_CONSTAT_PARTNER_TYPE_AUDIO:
		info->acc = TYPEC_ACCESSORY_AUDIO;
		break;
	case UCSI_CONSTAT_PARTNER_TYPE_DEBUG:
		info->acc = TYPEC_ACCESSORY_DEBUG;
		break;
	case UCSI_CONSTAT_PARTNER_TYPE_UFP:
	case UCSI_CONSTAT_PARTNER_TYPE_CABLE:
	case UCSI_CONSTAT_PARTNER_TYPE_CABLE_AND_UFP:
	case UCSI_CONSTAT_PARTNER_TYPE_DFP:
		info->partner_usb = true;
		break;
	}
	info->partner_usb |= !!(flags & UCSI_CONSTAT_PARTNER_FLAG_USB);
	info->partner_alternate_mode = !!(flags & UCSI_CONSTAT_PARTNER_FLAG_ALT_MODE);
}

static void ucsi_abort_io(struct ucsi_dev *udev)
{
	unsigned long flags;

	spin_lock_irqsave(&udev->io_lock, flags);
	udev->read_pending = false;
	udev->write_pending = false;
	udev->command_pending = false;
	udev->read_result = -ENOTCONN;
	udev->write_result = -ENOTCONN;
	udev->command_result = -ENOTCONN;
	bitmap_zero(udev->connectors_pending, UCSI_MAX_CONNECTORS + 1);
	complete_all(&udev->read_ack);
	complete_all(&udev->write_ack);
	complete_all(&udev->command_ack);
	spin_unlock_irqrestore(&udev->io_lock, flags);
}

static void ucsi_cci_work(struct work_struct *work)
{
	struct ucsi_dev *udev = container_of(work, struct ucsi_dev, cci_work);
	DECLARE_BITMAP(pending, UCSI_MAX_CONNECTORS + 1);
	unsigned long flags, connector;

	spin_lock_irqsave(&udev->io_lock, flags);
	bitmap_copy(pending, udev->connectors_pending, UCSI_MAX_CONNECTORS + 1);
	bitmap_zero(udev->connectors_pending, UCSI_MAX_CONNECTORS + 1);
	spin_unlock_irqrestore(&udev->io_lock, flags);
	if (!udev->ucsi || !READ_ONCE(udev->io_online))
		return;
	for_each_set_bit(connector, pending, UCSI_MAX_CONNECTORS + 1)
		if (connector && connector <= READ_ONCE(udev->num_connectors))
			ucsi_connector_change(udev->ucsi, connector);
}

static void ucsi_notify_work(struct work_struct *work)
{
	struct ucsi_dev *udev = container_of(work, struct ucsi_dev, notify_work);

	mutex_lock(&ucsi_event_lock);
	if (ucsi_event_valid && READ_ONCE(udev->io_online))
		blocking_notifier_call_chain(&ucsi_glink_notifier, 0, &ucsi_last_event);
	mutex_unlock(&ucsi_event_lock);
}

static int ucsi_callback(void *priv, void *data, size_t len)
{
	struct ucsi_dev *udev = priv;
	struct pmic_glink_hdr *hdr = data;
	unsigned long flags;
	bool read_done = false, write_done = false, command_done = false;
	bool connector_changed = false;
	u32 cci;
	u8 connector;
	int ret = 0;

	if (len < sizeof(*hdr) || hdr->owner != MSG_OWNER_UC)
		return -EINVAL;
	if (READ_ONCE(udev->stopping))
		return -ESHUTDOWN;
	spin_lock_irqsave(&udev->io_lock, flags);
	switch (hdr->opcode) {
	case UC_UCSI_READ_BUF_REQ:
		if (!udev->read_pending)
			break;
		ret = -EPROTO;
		if (len == sizeof(struct ucsi_read_buf_resp_msg)) {
			struct ucsi_read_buf_resp_msg *msg = data;

			ret = msg->ret_code ? -EIO : 0;
			if (!ret)
				memcpy(udev->read_buf, msg->buf, UCSI_BUF_SIZE);
		}
		udev->read_pending = false;
		udev->read_result = ret;
		read_done = true;
		break;
	case UC_UCSI_WRITE_BUF_REQ:
		if (!udev->write_pending)
			break;
		ret = -EPROTO;
		if (len == sizeof(struct ucsi_write_buf_resp_msg))
			ret = ((struct ucsi_write_buf_resp_msg *)data)->ret_code ? -EIO : 0;
		udev->write_pending = false;
		udev->write_result = ret;
		write_done = true;
		break;
	case UC_UCSI_USBC_NOTIFY_IND:
		if (len != sizeof(struct ucsi_notify_ind_msg)) {
			ret = -EPROTO;
			break;
		}
		if (!READ_ONCE(udev->io_online))
			break;
		if (((struct ucsi_notify_ind_msg *)data)->receiver)
			break;
		cci = ((struct ucsi_notify_ind_msg *)data)->notification;
		if (udev->command_pending &&
		    (cci & udev->command_completion)) {
			udev->command_pending = false;
			udev->command_result = 0;
			command_done = true;
		}
		connector = UCSI_CCI_CONNECTOR(cci);
		if (connector && connector <= READ_ONCE(udev->num_connectors)) {
			__set_bit(connector, udev->connectors_pending);
			connector_changed = true;
		}
		break;
	default:
		ret = -EINVAL;
	}
	if (read_done)
		complete(&udev->read_ack);
	if (write_done)
		complete(&udev->write_ack);
	if (command_done)
		complete(&udev->command_ack);
	spin_unlock_irqrestore(&udev->io_lock, flags);
	if (connector_changed)
		queue_work(udev->wq, &udev->cci_work);
	return ret;
}

static int ucsi_qti_read(struct ucsi *ucsi, unsigned int offset, void *val, size_t len)
{
	struct ucsi_dev *udev = ucsi_get_drvdata(ucsi);
	struct ucsi_read_buf_req_msg msg = {
		.hdr = { MSG_OWNER_UC, MSG_TYPE_REQ_RESP, UC_UCSI_READ_BUF_REQ },
	};
	unsigned long flags;
	int ret;

	if (!validate_ucsi_msg(offset, len))
		return -EINVAL;
	mutex_lock(&udev->read_lock);
	spin_lock_irqsave(&udev->io_lock, flags);
	if (!udev->io_online || READ_ONCE(udev->stopping) ||
	    atomic_read(&udev->state) != PMIC_GLINK_STATE_UP) {
		ret = -ENOTCONN;
		spin_unlock_irqrestore(&udev->io_lock, flags);
		goto out;
	}
	reinit_completion(&udev->read_ack);
	udev->read_result = -ETIMEDOUT;
	udev->read_pending = true;
	spin_unlock_irqrestore(&udev->io_lock, flags);
	ret = pmic_glink_write(udev->client, &msg, sizeof(msg));
	if (ret)
		goto finish;
	if (!wait_for_completion_timeout(&udev->read_ack, msecs_to_jiffies(UCSI_WAIT_TIME_MS))) {
		ret = -ETIMEDOUT;
		goto finish;
	}
	spin_lock_irqsave(&udev->io_lock, flags);
	ret = udev->read_result;
	if (!ret)
		memcpy(val, udev->read_buf + offset, len);
	spin_unlock_irqrestore(&udev->io_lock, flags);
	if (!ret && offset == UCSI_MESSAGE_IN) {
		u8 command = READ_ONCE(udev->last_command);

		if (command == UCSI_GET_CAPABILITY && len == sizeof(struct ucsi_capability)) {
			struct ucsi_capability *cap = val;

			WRITE_ONCE(udev->num_connectors, cap->num_connectors & 0x7f);
		} else if (command == UCSI_GET_CONNECTOR_STATUS &&
			   len == sizeof(struct ucsi_connector_status)) {
			mutex_lock(&ucsi_event_lock);
			ucsi_decode_accessory(val, &ucsi_last_event);
			ucsi_event_valid = true;
			mutex_unlock(&ucsi_event_lock);
			queue_work(udev->wq, &udev->notify_work);
		}
	}
finish:
	spin_lock_irqsave(&udev->io_lock, flags);
	udev->read_pending = false;
	spin_unlock_irqrestore(&udev->io_lock, flags);
out:
	mutex_unlock(&udev->read_lock);
	return ret;
}

static int ucsi_qti_write(struct ucsi *ucsi, unsigned int offset,
			  const void *val, size_t len, bool sync)
{
	struct ucsi_dev *udev = ucsi_get_drvdata(ucsi);
	struct ucsi_write_buf_req_msg msg = {
		.hdr = { MSG_OWNER_UC, MSG_TYPE_REQ_RESP, UC_UCSI_WRITE_BUF_REQ },
	};
	unsigned long flags;
	int ret;

	if (!validate_ucsi_msg(offset, len))
		return -EINVAL;
	memcpy(msg.buf + offset, val, len);
	mutex_lock(&udev->write_lock);
	spin_lock_irqsave(&udev->io_lock, flags);
	if (!udev->io_online || READ_ONCE(udev->stopping) ||
	    atomic_read(&udev->state) != PMIC_GLINK_STATE_UP) {
		ret = -ENOTCONN;
		spin_unlock_irqrestore(&udev->io_lock, flags);
		goto out;
	}
	reinit_completion(&udev->write_ack);
	reinit_completion(&udev->command_ack);
	udev->write_pending = true;
	udev->command_pending = sync;
	udev->write_result = -ETIMEDOUT;
	udev->command_result = -ETIMEDOUT;
	if (offset == UCSI_CONTROL && len >= sizeof(u64))
		WRITE_ONCE(udev->last_command, UCSI_COMMAND(get_unaligned_le64(val)));
	udev->command_completion = udev->last_command == UCSI_ACK_CC_CI ?
		UCSI_CCI_ACK_COMPLETE : UCSI_CCI_COMMAND_COMPLETE;
	spin_unlock_irqrestore(&udev->io_lock, flags);
	ret = pmic_glink_write(udev->client, &msg, sizeof(msg));
	if (ret)
		goto finish;
	if (!wait_for_completion_timeout(&udev->write_ack, msecs_to_jiffies(UCSI_WAIT_TIME_MS))) {
		ret = -ETIMEDOUT;
		goto finish;
	}
	ret = READ_ONCE(udev->write_result);
	if (!ret && sync) {
		if (!wait_for_completion_timeout(&udev->command_ack, msecs_to_jiffies(UCSI_WAIT_TIME_MS)))
			ret = -ETIMEDOUT;
		else
			ret = READ_ONCE(udev->command_result);
	}
finish:
	spin_lock_irqsave(&udev->io_lock, flags);
	udev->write_pending = false;
	udev->command_pending = false;
	spin_unlock_irqrestore(&udev->io_lock, flags);
out:
	mutex_unlock(&udev->write_lock);
	return ret;
}

static int ucsi_qti_sync_write(struct ucsi *ucsi, unsigned int offset,
			       const void *val, size_t len)
{
	return ucsi_qti_write(ucsi, offset, val, len, true);
}

static int ucsi_qti_async_write(struct ucsi *ucsi, unsigned int offset,
				const void *val, size_t len)
{
	return ucsi_qti_write(ucsi, offset, val, len, false);
}

static const struct ucsi_operations ucsi_qti_ops = {
	.read = ucsi_qti_read,
	.sync_write = ucsi_qti_sync_write,
	.async_write = ucsi_qti_async_write,
};

static void ucsi_state_work(struct work_struct *work)
{
	struct ucsi_dev *udev = container_of(to_delayed_work(work), struct ucsi_dev, state_work);
	unsigned long flags;
	int generation, ret = 0;

	do {
		generation = atomic_read(&udev->generation);
		if (atomic_xchg(&udev->reset_pending, 0) ||
		    atomic_read(&udev->state) == PMIC_GLINK_STATE_DOWN ||
		    READ_ONCE(udev->stopping)) {
			WRITE_ONCE(udev->io_online, false);
			ucsi_abort_io(udev);
			if (udev->ucsi) {
				ucsi_unregister(udev->ucsi);
				ucsi_destroy(udev->ucsi);
				udev->ucsi = NULL;
			}
			WRITE_ONCE(udev->num_connectors, 0);
			mutex_lock(&ucsi_event_lock);
			ucsi_event_valid = false;
			mutex_unlock(&ucsi_event_lock);
		}
		if (!READ_ONCE(udev->stopping) &&
		    atomic_read(&udev->state) == PMIC_GLINK_STATE_UP && !udev->ucsi) {
			spin_lock_irqsave(&udev->io_lock, flags);
			udev->io_online = !READ_ONCE(udev->stopping) &&
				atomic_read(&udev->state) == PMIC_GLINK_STATE_UP &&
				!atomic_read(&udev->reset_pending);
			spin_unlock_irqrestore(&udev->io_lock, flags);
			if (!READ_ONCE(udev->io_online))
				continue;
			udev->ucsi = ucsi_create(udev->dev, &ucsi_qti_ops);
			if (IS_ERR(udev->ucsi)) {
				ret = PTR_ERR(udev->ucsi);
				udev->ucsi = NULL;
			} else {
				ucsi_set_drvdata(udev->ucsi, udev);
				ret = ucsi_register(udev->ucsi);
				if (ret) {
					ucsi_destroy(udev->ucsi);
					udev->ucsi = NULL;
				}
			}
			if (ret) {
				WRITE_ONCE(udev->io_online, false);
				dev_err_ratelimited(udev->dev, "UCSI setup failed: %d\n", ret);
			}
		}
	} while (generation != atomic_read(&udev->generation));
	if (ret && !READ_ONCE(udev->stopping) &&
	    atomic_read(&udev->state) == PMIC_GLINK_STATE_UP)
		mod_delayed_work(udev->wq, &udev->state_work, msecs_to_jiffies(1000));
}

static void ucsi_state_cb(void *priv, enum pmic_glink_state state)
{
	struct ucsi_dev *udev = priv;

	atomic_set(&udev->state, state);
	atomic_inc(&udev->generation);
	if (state == PMIC_GLINK_STATE_DOWN) {
		WRITE_ONCE(udev->io_online, false);
		atomic_set(&udev->reset_pending, 1);
		ucsi_abort_io(udev);
	}
	/* Never wait for native UCSI workers from the GLINK callback context. */
	if (READ_ONCE(udev->ready) && !READ_ONCE(udev->stopping))
		mod_delayed_work(udev->wq, &udev->state_work, 0);
}

static int ucsi_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct pmic_glink_client_data data = {};
	struct ucsi_dev *udev;
	int ret;

	udev = devm_kzalloc(dev, sizeof(*udev), GFP_KERNEL);
	if (!udev)
		return -ENOMEM;
	udev->dev = dev;
	udev->wq = alloc_ordered_workqueue("renoir-ucsi", WQ_MEM_RECLAIM);
	if (!udev->wq)
		return -ENOMEM;
	INIT_DELAYED_WORK(&udev->state_work, ucsi_state_work);
	INIT_WORK(&udev->cci_work, ucsi_cci_work);
	INIT_WORK(&udev->notify_work, ucsi_notify_work);
	mutex_init(&udev->read_lock);
	mutex_init(&udev->write_lock);
	spin_lock_init(&udev->io_lock);
	init_completion(&udev->read_ack);
	init_completion(&udev->write_ack);
	init_completion(&udev->command_ack);
	atomic_set(&udev->state, PMIC_GLINK_STATE_UP);
	atomic_set(&udev->generation, 0);
	atomic_set(&udev->reset_pending, 0);
	data.id = MSG_OWNER_UC;
	data.name = "ucsi";
	data.priv = udev;
	data.msg_cb = ucsi_callback;
	data.state_cb = ucsi_state_cb;
	udev->client = pmic_glink_register_client(dev, &data);
	if (IS_ERR(udev->client)) {
		ret = PTR_ERR(udev->client);
		destroy_workqueue(udev->wq);
		return ret;
	}
	platform_set_drvdata(pdev, udev);
	WRITE_ONCE(udev->ready, true);
	mod_delayed_work(udev->wq, &udev->state_work, 0);
	return 0;
}

static int ucsi_remove(struct platform_device *pdev)
{
	struct ucsi_dev *udev = platform_get_drvdata(pdev);
	int ret;

	WRITE_ONCE(udev->stopping, true);
	WRITE_ONCE(udev->io_online, false);
	ucsi_abort_io(udev);
	cancel_delayed_work_sync(&udev->state_work);
	mod_delayed_work(udev->wq, &udev->state_work, 0);
	flush_workqueue(udev->wq);
	/* Native operations drain before their GLINK client is freed. */
	ret = pmic_glink_unregister_client(udev->client);
	destroy_workqueue(udev->wq);
	return ret;
}

static const struct of_device_id ucsi_match_table[] = {
	{ .compatible = "qcom,ucsi-glink" },
	{},
};
MODULE_DEVICE_TABLE(of, ucsi_match_table);

static struct platform_driver ucsi_driver = {
	.driver = {
		.name = "renoir-ucsi-glink",
		.of_match_table = ucsi_match_table,
	},
	.probe = ucsi_probe,
	.remove = ucsi_remove,
};
module_platform_driver(ucsi_driver);
MODULE_DESCRIPTION("Renoir PMIC GLINK transport for the certified UCSI core");
MODULE_LICENSE("GPL v2");
