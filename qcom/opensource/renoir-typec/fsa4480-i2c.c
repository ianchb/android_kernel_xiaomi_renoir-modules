// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (c) 2018-2020, The Linux Foundation. All rights reserved. */

#include <linux/delay.h>
#include <linux/i2c.h>
#include <linux/iio/consumer.h>
#include <linux/kernel.h>
#include <linux/mmhardware_others.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/power_supply.h>
#include <linux/regmap.h>
#include <linux/soc/qcom/fsa4480-i2c.h>
#include <linux/srcu.h>
#include <linux/usb/typec.h>
#include <linux/usb/ucsi_glink.h>

#define FSA4480_I2C_NAME "fsa4480-driver"
#define FSA4480_SWITCH_SETTINGS 0x04
#define FSA4480_SWITCH_CONTROL  0x05
#define FSA4480_SWITCH_STATUS1  0x07
#define FSA4480_SLOW_L          0x08
#define FSA4480_SLOW_R          0x09
#define FSA4480_SLOW_MIC        0x0A
#define FSA4480_SLOW_SENSE      0x0B
#define FSA4480_SLOW_GND        0x0C
#define FSA4480_DELAY_L_R       0x0D
#define FSA4480_DELAY_L_MIC     0x0E
#define FSA4480_DELAY_L_SENSE   0x0F
#define FSA4480_DELAY_L_AGND    0x10
#define FSA4480_RESET           0x1E

struct fsa4480_priv {
	struct regmap *regmap;
	struct device *dev;
	struct power_supply *usb_psy;
	struct notifier_block nb;
	struct iio_channel *iio_ch;
	atomic_t usbc_mode;
	struct work_struct usbc_analog_work;
	struct blocking_notifier_head fsa4480_notifier;
	struct mutex notification_lock;
	struct mutex switch_lock;
	bool use_powersupply;
	bool ready;
	u32 switch_control;
};

DEFINE_STATIC_SRCU(fsa4480_srcu);

struct fsa4480_reg_val {
	u16 reg;
	u8 val;
};

static const struct regmap_config fsa4480_regmap_config = {
	.reg_bits = 8,
	.val_bits = 8,
	.max_register = FSA4480_RESET,
};

static const struct fsa4480_reg_val fsa_reg_i2c_defaults[] = {
	{FSA4480_SLOW_L, 0x00},
	{FSA4480_SLOW_R, 0x00},
	{FSA4480_SLOW_MIC, 0x00},
	{FSA4480_SLOW_SENSE, 0x00},
	{FSA4480_SLOW_GND, 0x00},
	{FSA4480_DELAY_L_R, 0x00},
	{FSA4480_DELAY_L_MIC, 0x00},
	{FSA4480_DELAY_L_SENSE, 0x00},
	{FSA4480_DELAY_L_AGND, 0x09},
	{FSA4480_SWITCH_SETTINGS, 0x98},
};

/* Caller holds switch_lock, including across the required switch delay. */
static int fsa4480_usbc_update_settings(struct fsa4480_priv *fsa_priv,
				      u32 switch_control, u32 switch_enable)
{
	u32 prev_control, prev_enable;
	int ret;

	ret = regmap_read(fsa_priv->regmap, FSA4480_SWITCH_CONTROL, &prev_control);
	if (ret)
		return ret;
	ret = regmap_read(fsa_priv->regmap, FSA4480_SWITCH_SETTINGS, &prev_enable);
	if (ret)
		return ret;
	if (prev_control == switch_control && prev_enable == switch_enable)
		return 0;

	ret = regmap_write(fsa_priv->regmap, FSA4480_SWITCH_SETTINGS, 0x80);
	if (ret)
		return ret;
	ret = regmap_write(fsa_priv->regmap, FSA4480_SWITCH_CONTROL, switch_control);
	if (ret)
		return ret;
	usleep_range(50, 55);
	return regmap_write(fsa_priv->regmap, FSA4480_SWITCH_SETTINGS, switch_enable);
}

static int fsa4480_usbc_event_changed(struct notifier_block *nb,
				    unsigned long event, void *data)
{
	struct fsa4480_priv *fsa = container_of(nb, struct fsa4480_priv, nb);
	struct ucsi_glink_constat_info *info = data;

	if (!fsa->use_powersupply) {
		if (!info)
			return NOTIFY_DONE;
		if (info->acc != TYPEC_ACCESSORY_AUDIO && info->acc != TYPEC_ACCESSORY_NONE)
			return NOTIFY_DONE;
		if (atomic_xchg(&fsa->usbc_mode, info->acc) == info->acc)
			return NOTIFY_OK;
	}
	pm_stay_awake(fsa->dev);
	queue_work(system_freezable_wq, &fsa->usbc_analog_work);
	return NOTIFY_OK;
}

static int fsa4480_usbc_analog_setup_switches(struct fsa4480_priv *fsa)
{
	int mode, ret = 0;

	mutex_lock(&fsa->notification_lock);
	if (fsa->use_powersupply) {
		ret = iio_read_channel_processed(fsa->iio_ch, &mode);
		if (ret < 0)
			goto out;
		atomic_set(&fsa->usbc_mode, mode);
	} else {
		mode = atomic_read(&fsa->usbc_mode);
	}

	if (mode == TYPEC_ACCESSORY_AUDIO) {
		mutex_lock(&fsa->switch_lock);
		ret = fsa4480_usbc_update_settings(fsa, 0x00, 0x9F);
		mutex_unlock(&fsa->switch_lock);
		if (!ret)
			blocking_notifier_call_chain(&fsa->fsa4480_notifier, mode, NULL);
	} else if (mode == TYPEC_ACCESSORY_NONE) {
		/* The audio consumer disconnects before the physical switch opens. */
		blocking_notifier_call_chain(&fsa->fsa4480_notifier, mode, NULL);
		mutex_lock(&fsa->switch_lock);
		ret = fsa4480_usbc_update_settings(fsa, 0x18, 0x98);
		mutex_unlock(&fsa->switch_lock);
	}
out:
	mutex_unlock(&fsa->notification_lock);
	return ret;
}

/* SRCU permits audio notifier callbacks to call the switch API recursively. */
static struct fsa4480_priv *fsa4480_get(struct device_node *node,
				    struct i2c_client **client, int *index)
{
	struct fsa4480_priv *fsa;

	*client = of_find_i2c_device_by_node(node);
	if (!*client)
		return ERR_PTR(-EPROBE_DEFER);
	*index = srcu_read_lock(&fsa4480_srcu);
	fsa = i2c_get_clientdata(*client);
	if (!fsa || !smp_load_acquire(&fsa->ready)) {
		srcu_read_unlock(&fsa4480_srcu, *index);
		put_device(&(*client)->dev);
		return ERR_PTR(-EPROBE_DEFER);
	}
	return fsa;
}

static void fsa4480_put(struct i2c_client *client, int index)
{
	srcu_read_unlock(&fsa4480_srcu, index);
	put_device(&client->dev);
}

int fsa4480_reg_notifier(struct notifier_block *nb, struct device_node *node)
{
	struct i2c_client *client;
	struct fsa4480_priv *fsa;
	int index, ret;

	fsa = fsa4480_get(node, &client, &index);
	if (IS_ERR(fsa))
		return PTR_ERR(fsa);
	ret = blocking_notifier_chain_register(&fsa->fsa4480_notifier, nb);
	if (ret)
		goto out;
	ret = fsa4480_usbc_analog_setup_switches(fsa);
	if (!ret) {
		mutex_lock(&fsa->switch_lock);
		ret = regmap_update_bits(fsa->regmap, FSA4480_SWITCH_CONTROL, 0x07,
					 fsa->switch_control);
		mutex_unlock(&fsa->switch_lock);
	}
	if (ret)
		blocking_notifier_chain_unregister(&fsa->fsa4480_notifier, nb);
out:
	fsa4480_put(client, index);
	return ret;
}
EXPORT_SYMBOL(fsa4480_reg_notifier);

int fsa4480_unreg_notifier(struct notifier_block *nb, struct device_node *node)
{
	struct i2c_client *client;
	struct fsa4480_priv *fsa;
	int index, ret, switch_ret;

	fsa = fsa4480_get(node, &client, &index);
	if (IS_ERR(fsa))
		return PTR_ERR(fsa);
	mutex_lock(&fsa->notification_lock);
	ret = blocking_notifier_chain_unregister(&fsa->fsa4480_notifier, nb);
	mutex_lock(&fsa->switch_lock);
	switch_ret = fsa4480_usbc_update_settings(fsa, 0x18, 0x98);
	mutex_unlock(&fsa->switch_lock);
	mutex_unlock(&fsa->notification_lock);
	fsa4480_put(client, index);
	return ret ? ret : switch_ret;
}
EXPORT_SYMBOL(fsa4480_unreg_notifier);

static int fsa4480_validate_display_port_settings(struct fsa4480_priv *fsa)
{
	u32 status;
	int ret = regmap_read(fsa->regmap, FSA4480_SWITCH_STATUS1, &status);

	if (ret)
		return ret;
	return status == 0x23 || status == 0x1C ? 0 : -EIO;
}

int fsa4480_switch_event(struct device_node *node, enum fsa_function event)
{
	struct i2c_client *client;
	struct fsa4480_priv *fsa;
	u32 control;
	int index, ret = 0;

	fsa = fsa4480_get(node, &client, &index);
	if (IS_ERR(fsa))
		return PTR_ERR(fsa);
	mutex_lock(&fsa->switch_lock);
	switch (event) {
	case FSA_MIC_GND_SWAP:
		ret = regmap_read(fsa->regmap, FSA4480_SWITCH_CONTROL, &control);
		if (ret)
			break;
		control = (control & 0x07) == 0x07 ? 0x00 : 0x07;
		ret = fsa4480_usbc_update_settings(fsa, control, 0x9F);
		if (!ret)
			fsa->switch_control = control;
		break;
	case FSA_USBC_ORIENTATION_CC1:
	case FSA_USBC_ORIENTATION_CC2:
		control = event == FSA_USBC_ORIENTATION_CC1 ? 0x18 : 0x78;
		ret = fsa4480_usbc_update_settings(fsa, control, 0xF8);
		if (!ret)
			ret = fsa4480_validate_display_port_settings(fsa);
		break;
	case FSA_USBC_DISPLAYPORT_DISCONNECTED:
		ret = fsa4480_usbc_update_settings(fsa, 0x18, 0x98);
		break;
	default:
		ret = -EINVAL;
	}
	mutex_unlock(&fsa->switch_lock);
	fsa4480_put(client, index);
	return ret;
}
EXPORT_SYMBOL(fsa4480_switch_event);

static void fsa4480_usbc_analog_work_fn(struct work_struct *work)
{
	struct fsa4480_priv *fsa = container_of(work, struct fsa4480_priv, usbc_analog_work);
	int ret = fsa4480_usbc_analog_setup_switches(fsa);

	if (ret)
		dev_err_ratelimited(fsa->dev, "Analog switch setup failed: %d\n", ret);
	pm_relax(fsa->dev);
}

static int fsa4480_update_reg_defaults(struct regmap *regmap)
{
	int i, ret;

	for (i = 0; i < ARRAY_SIZE(fsa_reg_i2c_defaults); i++) {
		ret = regmap_write(regmap, fsa_reg_i2c_defaults[i].reg,
				   fsa_reg_i2c_defaults[i].val);
		if (ret)
			return ret;
	}
	return 0;
}

static int fsa4480_probe(struct i2c_client *i2c, const struct i2c_device_id *id)
{
	struct fsa4480_priv *fsa;
	u32 use_powersupply = 0;
	int ret;

	fsa = devm_kzalloc(&i2c->dev, sizeof(*fsa), GFP_KERNEL);
	if (!fsa)
		return -ENOMEM;
	fsa->dev = &i2c->dev;
	mutex_init(&fsa->notification_lock);
	mutex_init(&fsa->switch_lock);
	atomic_set(&fsa->usbc_mode, TYPEC_ACCESSORY_NONE);
	INIT_WORK(&fsa->usbc_analog_work, fsa4480_usbc_analog_work_fn);
	BLOCKING_INIT_NOTIFIER_HEAD(&fsa->fsa4480_notifier);
	fsa->nb.notifier_call = fsa4480_usbc_event_changed;
	fsa->regmap = devm_regmap_init_i2c(i2c, &fsa4480_regmap_config);
	if (IS_ERR(fsa->regmap))
		return PTR_ERR(fsa->regmap);
	ret = fsa4480_update_reg_defaults(fsa->regmap);
	if (ret)
		return ret;
	of_property_read_u32(fsa->dev->of_node, "qcom,use-power-supply", &use_powersupply);
	fsa->use_powersupply = !!use_powersupply;
	if (fsa->use_powersupply) {
		fsa->usb_psy = power_supply_get_by_name("usb");
		if (!fsa->usb_psy)
			return -EPROBE_DEFER;
		fsa->iio_ch = devm_iio_channel_get(fsa->dev, "typec_mode");
		if (IS_ERR(fsa->iio_ch)) {
			ret = PTR_ERR(fsa->iio_ch);
			goto put_supply;
		}
		ret = power_supply_reg_notifier(&fsa->nb);
	} else {
		ret = register_ucsi_glink_notifier(&fsa->nb);
	}
	if (ret)
		goto put_supply;
	i2c_set_clientdata(i2c, fsa);
	smp_store_release(&fsa->ready, true);
	if (fsa->use_powersupply) {
		pm_stay_awake(fsa->dev);
		queue_work(system_freezable_wq, &fsa->usbc_analog_work);
	}
#ifdef CONFIG_MMHARDWARE_OTHER_DETECTION
	ret = register_otherkobj_under_mmsysfs(MM_HW_AS, "audioswitch");
	if (ret)
		dev_warn(fsa->dev, "Audio switch registry returned %d\n", ret);
#endif
	return 0;
put_supply:
	if (fsa->usb_psy)
		power_supply_put(fsa->usb_psy);
	return ret;
}

static int fsa4480_remove(struct i2c_client *i2c)
{
	struct fsa4480_priv *fsa = i2c_get_clientdata(i2c);
	int ret;

	smp_store_release(&fsa->ready, false);
	i2c_set_clientdata(i2c, NULL);
	if (fsa->use_powersupply)
		power_supply_unreg_notifier(&fsa->nb);
	else
		unregister_ucsi_glink_notifier(&fsa->nb);
	synchronize_srcu(&fsa4480_srcu);
	cancel_work_sync(&fsa->usbc_analog_work);
	mutex_lock(&fsa->switch_lock);
	ret = fsa4480_usbc_update_settings(fsa, 0x18, 0x98);
	mutex_unlock(&fsa->switch_lock);
	if (ret)
		dev_err(fsa->dev, "Restore safe switch state failed: %d\n", ret);
	pm_relax(fsa->dev);
	if (fsa->usb_psy)
		power_supply_put(fsa->usb_psy);
	return 0;
}

static const struct of_device_id fsa4480_i2c_dt_match[] = {
	{ .compatible = "qcom,fsa4480-i2c" },
	{},
};
MODULE_DEVICE_TABLE(of, fsa4480_i2c_dt_match);

static struct i2c_driver fsa4480_i2c_driver = {
	.driver = {
		.name = FSA4480_I2C_NAME,
		.of_match_table = fsa4480_i2c_dt_match,
	},
	.probe = fsa4480_probe,
	.remove = fsa4480_remove,
};
module_i2c_driver(fsa4480_i2c_driver);
MODULE_DESCRIPTION("FSA4480 I2C driver");
MODULE_LICENSE("GPL v2");
