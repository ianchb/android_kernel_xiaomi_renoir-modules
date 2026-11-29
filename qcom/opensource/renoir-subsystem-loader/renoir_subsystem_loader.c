// SPDX-License-Identifier: GPL-2.0-only
#include <linux/kobject.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/platform_device.h>
#include <linux/remoteproc.h>
#include <linux/slab.h>
#include <linux/sysfs.h>

struct renoir_subsystem {
	struct rproc *rproc;
	struct kobject kobj;
	struct mutex lock;
	bool booted;
};

static int renoir_subsystem_set_boot(struct renoir_subsystem *subsystem, bool boot)
{
	int ret = 0;

	mutex_lock(&subsystem->lock);
	if (boot && !subsystem->booted) {
		ret = rproc_boot(subsystem->rproc);
		if (!ret)
			subsystem->booted = true;
	} else if (!boot && subsystem->booted) {
		rproc_shutdown(subsystem->rproc);
		subsystem->booted = false;
	}
	mutex_unlock(&subsystem->lock);
	return ret;
}

static ssize_t renoir_subsystem_boot_store(struct kobject *kobj,
		struct kobj_attribute *attr, const char *buf, size_t count)
{
	struct renoir_subsystem *subsystem =
		container_of(kobj, struct renoir_subsystem, kobj);
	unsigned int command;
	int ret;

	ret = kstrtouint(buf, 10, &command);
	if (ret)
		return ret;
	if (command > 2)
		return -EINVAL;
	ret = renoir_subsystem_set_boot(subsystem, command != 0);
	if (ret)
		return ret;
	return count;
}

static struct kobj_attribute boot_attribute =
	__ATTR(boot, 0220, NULL, renoir_subsystem_boot_store);
static struct attribute *boot_attrs[] = {
	&boot_attribute.attr,
	NULL,
};
ATTRIBUTE_GROUPS(boot);

static void renoir_subsystem_release(struct kobject *kobj)
{
	struct renoir_subsystem *subsystem =
		container_of(kobj, struct renoir_subsystem, kobj);

	rproc_put(subsystem->rproc);
	kfree(subsystem);
}

static struct kobj_type renoir_subsystem_ktype = {
	.release = renoir_subsystem_release,
	.sysfs_ops = &kobj_sysfs_ops,
};

static int renoir_subsystem_probe(struct platform_device *pdev)
{
	const char *name = of_device_get_match_data(&pdev->dev);
	struct renoir_subsystem *subsystem;
	u32 phandle;
	int ret;

	if (!name)
		return -EINVAL;
	ret = of_property_read_u32(pdev->dev.of_node, "qcom,rproc", &phandle);
	if (ret)
		return ret;
	subsystem = kzalloc(sizeof(*subsystem), GFP_KERNEL);
	if (!subsystem)
		return -ENOMEM;
	subsystem->rproc = rproc_get_by_phandle(phandle);
	if (!subsystem->rproc) {
		kfree(subsystem);
		return -EPROBE_DEFER;
	}
	mutex_init(&subsystem->lock);
	ret = kobject_init_and_add(&subsystem->kobj, &renoir_subsystem_ktype,
				   kernel_kobj, "boot_%s", name);
	if (ret)
		goto put;
	ret = renoir_subsystem_set_boot(subsystem, true);
	if (ret) {
		dev_err(&pdev->dev, "%s firmware boot failed: %d\n", name, ret);
		goto del;
	}
	ret = sysfs_create_groups(&subsystem->kobj, boot_groups);
	if (ret) {
		renoir_subsystem_set_boot(subsystem, false);
		goto del;
	}
	platform_set_drvdata(pdev, subsystem);
	dev_info(&pdev->dev, "%s firmware started after vendor mount\n", name);
	return 0;
del:
	kobject_del(&subsystem->kobj);
put:
	kobject_put(&subsystem->kobj);
	return ret;
}

static int renoir_subsystem_remove(struct platform_device *pdev)
{
	struct renoir_subsystem *subsystem = platform_get_drvdata(pdev);

	sysfs_remove_groups(&subsystem->kobj, boot_groups);
	renoir_subsystem_set_boot(subsystem, false);
	kobject_put(&subsystem->kobj);
	return 0;
}

static const struct of_device_id renoir_subsystem_match[] = {
	{ .compatible = "xiaomi,renoir-modem-loader", .data = "modem" },
	{ .compatible = "xiaomi,renoir-cdsp-loader", .data = "cdsp" },
	{ }
};
MODULE_DEVICE_TABLE(of, renoir_subsystem_match);

static struct platform_driver renoir_subsystem_driver = {
	.probe = renoir_subsystem_probe,
	.remove = renoir_subsystem_remove,
	.driver = {
		.name = "renoir-subsystem-loader",
		.of_match_table = renoir_subsystem_match,
		.suppress_bind_attrs = true,
	},
};
module_platform_driver(renoir_subsystem_driver);
MODULE_DESCRIPTION("Renoir modem and CDSP firmware-mount boot consumers");
MODULE_LICENSE("GPL v2");
