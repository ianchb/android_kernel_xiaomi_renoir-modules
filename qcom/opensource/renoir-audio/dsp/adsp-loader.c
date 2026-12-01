// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2012-2014, 2017-2021, The Linux Foundation. All rights reserved.
 */
#include <linux/delay.h>
#include <linux/module.h>
#include <linux/nvmem-consumer.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/remoteproc.h>
#include <linux/slab.h>
#include <linux/sysfs.h>
#include <linux/workqueue.h>

#define MAX_FW_IMAGES 4
#define ADSP_BOOT_ATTEMPTS 3
#define ADSP_BOOT_RETRY_MS 200

struct adsp_loader_private {
	struct device *dev;
	struct rproc *rproc;
	struct kobject kobj;
	struct mutex command_lock;
	struct mutex lock;
	struct work_struct work;
	bool booted;
};

static int adsp_loader_boot(struct adsp_loader_private *priv)
{
	int ret = 0;

	mutex_lock(&priv->lock);
	if (!priv->booted) {
		ret = rproc_boot(priv->rproc);
		if (!ret)
			priv->booted = true;
	}
	mutex_unlock(&priv->lock);
	return ret;
}

static void adsp_load_fw(struct work_struct *work)
{
	struct adsp_loader_private *priv =
		container_of(work, struct adsp_loader_private, work);
	int attempt, ret;

	/* Vendor init submits one request. Retry deferred suppliers and firmware
	 * lookup without taking a second power reference after success.
	 */
	for (attempt = 1; ; attempt++) {
		ret = adsp_loader_boot(priv);
		if (!ret)
			return;
		if (attempt == ADSP_BOOT_ATTEMPTS ||
		    (ret != -EPROBE_DEFER && ret != -EAGAIN && ret != -ENOENT))
			break;

		dev_warn(priv->dev, "ADSP boot attempt %d deferred: %d\n",
			 attempt, ret);
		msleep(ADSP_BOOT_RETRY_MS);
	}
	dev_err(priv->dev, "ADSP boot failed after %d attempt(s): %d\n",
		attempt, ret);
}

static void adsp_loader_unload(struct adsp_loader_private *priv)
{
	mutex_lock(&priv->lock);
	if (priv->booted) {
		rproc_shutdown(priv->rproc);
		priv->booted = false;
	}
	mutex_unlock(&priv->lock);
}

static ssize_t adsp_boot_store(struct kobject *kobj,
		struct kobj_attribute *attr, const char *buf, size_t count)
{
	struct adsp_loader_private *priv =
		container_of(kobj, struct adsp_loader_private, kobj);
	unsigned int command;
	int ret;

	ret = kstrtouint(buf, 10, &command);
	if (ret)
		return ret;
	mutex_lock(&priv->command_lock);
	switch (command) {
	case 0:
		cancel_work_sync(&priv->work);
		adsp_loader_unload(priv);
		break;
	case 1:
		schedule_work(&priv->work);
		break;
	case 2:
		cancel_work_sync(&priv->work);
		ret = adsp_loader_boot(priv);
		break;
	default:
		ret = -EINVAL;
	}
	mutex_unlock(&priv->command_lock);
	if (ret)
		return ret;
	return count;
}

static ssize_t adsp_ssr_store(struct kobject *kobj,
		struct kobj_attribute *attr, const char *buf, size_t count)
{
	struct adsp_loader_private *priv =
		container_of(kobj, struct adsp_loader_private, kobj);
	unsigned int command;
	int ret;

	ret = kstrtouint(buf, 10, &command);
	if (ret)
		return ret;
	if (command != 1)
		return -EINVAL;
	mutex_lock(&priv->lock);
	if (!priv->booted)
		ret = -ENODEV;
	else
		rproc_report_crash(priv->rproc, RPROC_FATAL_ERROR);
	mutex_unlock(&priv->lock);
	if (ret)
		return ret;
	return count;
}

static struct kobj_attribute adsp_boot_attribute =
	__ATTR(boot, 0220, NULL, adsp_boot_store);
static struct kobj_attribute adsp_ssr_attribute =
	__ATTR(ssr, 0220, NULL, adsp_ssr_store);
static struct attribute *adsp_attrs[] = {
	&adsp_boot_attribute.attr,
	&adsp_ssr_attribute.attr,
	NULL,
};
ATTRIBUTE_GROUPS(adsp);

static void adsp_loader_release(struct kobject *kobj)
{
	struct adsp_loader_private *priv =
		container_of(kobj, struct adsp_loader_private, kobj);

	kfree(priv);
}

static struct kobj_type adsp_loader_ktype = {
	.release = adsp_loader_release,
	.sysfs_ops = &kobj_sysfs_ops,
};

/* Keep the 5.4 firmware-base selection; remoteproc consumes the .mdt name. */
static int adsp_loader_select_firmware(struct device *dev, struct rproc *rproc)
{
	struct device_node *np = dev->of_node;
	struct nvmem_cell *cell;
	const char *name = NULL;
	u32 bits[MAX_FW_IMAGES], variant = 0, no_fuse = 0;
	size_t len;
	void *data;
	char *firmware;
	int i, count, ret;

	cell = nvmem_cell_get(dev, "adsp_variant");
	if (IS_ERR(cell)) {
		ret = PTR_ERR(cell);
		if (ret != -ENOENT && ret != -ENODEV)
			return ret;
		of_property_read_u32(np, "adsp-fuse-not-supported", &no_fuse);
		if (no_fuse) {
			ret = of_property_read_string(np, "adsp-fw-name", &name);
			if (ret)
				return ret;
		}
	} else {
		data = nvmem_cell_read(cell, &len);
		nvmem_cell_put(cell);
		if (IS_ERR(data))
			return PTR_ERR(data);
		if (!len || len > sizeof(variant)) {
			kfree(data);
			return -EINVAL;
		}
		memcpy(&variant, data, len);
		kfree(data);
		count = of_property_count_strings(np, "adsp-fw-names");
		if (count < 1 || count > MAX_FW_IMAGES)
			return -EINVAL;
		ret = of_property_read_u32_array(np, "adsp-fw-bit-values", bits,
					       count);
		if (ret)
			return ret;
		for (i = 0; i < count; i++) {
			if (bits[i] != variant)
				continue;
			ret = of_property_read_string_index(np, "adsp-fw-names", i,
							    &name);
			if (ret)
				return ret;
			break;
		}
	}
	if (!name)
		return 0;
	if (!*name || strchr(name, '/') || strchr(name, '\n'))
		return -EINVAL;
	firmware = kasprintf(GFP_KERNEL, "%s.mdt", name);
	if (!firmware)
		return -ENOMEM;
	ret = rproc_set_firmware(rproc, firmware);
	kfree(firmware);
	return ret;
}

static int adsp_loader_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct adsp_loader_private *priv;
	u32 phandle;
	int ret;

	ret = of_property_read_u32(dev->of_node, "qcom,adsp", &phandle);
	if (ret)
		return ret;
	priv = kzalloc(sizeof(*priv), GFP_KERNEL);
	if (!priv)
		return -ENOMEM;
	priv->rproc = rproc_get_by_phandle(phandle);
	if (!priv->rproc) {
		kfree(priv);
		return -EPROBE_DEFER;
	}
	ret = adsp_loader_select_firmware(dev, priv->rproc);
	if (ret) {
		rproc_put(priv->rproc);
		kfree(priv);
		return dev_err_probe(dev, ret, "ADSP firmware selection failed\n");
	}
	priv->dev = dev;
	mutex_init(&priv->command_lock);
	mutex_init(&priv->lock);
	INIT_WORK(&priv->work, adsp_load_fw);
	ret = kobject_init_and_add(&priv->kobj, &adsp_loader_ktype, kernel_kobj,
				  "boot_adsp");
	if (ret)
		goto put;
	ret = sysfs_create_groups(&priv->kobj, adsp_groups);
	if (ret) {
		kobject_del(&priv->kobj);
		goto put;
	}
	platform_set_drvdata(pdev, priv);
	dev_info(dev, "ADSP boot interface ready\n");
	return 0;
put:
	rproc_put(priv->rproc);
	kobject_put(&priv->kobj);
	return ret;
}

static int adsp_loader_remove(struct platform_device *pdev)
{
	struct adsp_loader_private *priv = platform_get_drvdata(pdev);

	sysfs_remove_groups(&priv->kobj, adsp_groups);
	cancel_work_sync(&priv->work);
	adsp_loader_unload(priv);
	rproc_put(priv->rproc);
	kobject_put(&priv->kobj);
	return 0;
}

static const struct of_device_id adsp_loader_dt_match[] = {
	{ .compatible = "qcom,adsp-loader" },
	{ }
};
MODULE_DEVICE_TABLE(of, adsp_loader_dt_match);

static struct platform_driver adsp_loader_driver = {
	.driver = {
		.name = "adsp-loader",
		.of_match_table = adsp_loader_dt_match,
		.suppress_bind_attrs = true,
	},
	.probe = adsp_loader_probe,
	.remove = adsp_loader_remove,
};
module_platform_driver(adsp_loader_driver);
MODULE_DESCRIPTION("ADSP Loader module");
MODULE_LICENSE("GPL v2");
