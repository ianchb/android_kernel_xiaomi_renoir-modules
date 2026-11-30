/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _RENOIR_THERMAL_ZONES_H
#define _RENOIR_THERMAL_ZONES_H

#include <linux/device.h>
#include <linux/err.h>
#include <linux/of.h>
#include <linux/slab.h>
#include <linux/thermal.h>

struct renoir_thermal_alias {
	struct device dev;
	struct thermal_zone_device *zone;
};

static void renoir_thermal_alias_release(struct device *dev)
{
	struct renoir_thermal_alias *alias =
		container_of(dev, struct renoir_thermal_alias, dev);

	of_node_put(dev->of_node);
	kfree(alias);
}

static void renoir_thermal_alias_unregister(void *data)
{
	struct renoir_thermal_alias *alias = data;

	thermal_zone_of_sensor_unregister(&alias->dev, alias->zone);
	device_unregister(&alias->dev);
}

static int renoir_thermal_alias_match(struct device *dev, void *node)
{
	return dev->release == renoir_thermal_alias_release &&
		dev->of_node == node;
}

/* DT gives every polled zone its own sensor endpoint and one physical source. */
static int renoir_thermal_add_polled_zones(struct device *dev, int sensor_id,
		void *data, const struct thermal_zone_of_device_ops *ops)
{
	struct device_node *node;
	int ret = 0;

	for_each_node_with_property(node, "xiaomi,thermal-source") {
		struct of_phandle_args source;
		struct renoir_thermal_alias *alias;
		struct device *existing;
		bool matches;

		if (!of_device_is_available(node))
			continue;
		ret = of_parse_phandle_with_args(node, "xiaomi,thermal-source",
				"#thermal-sensor-cells", 0, &source);
		if (ret)
			goto fail;
		matches = source.np == dev->of_node && source.args_count == 1 &&
			source.args[0] == sensor_id;
		of_node_put(source.np);
		if (!matches)
			continue;

		/* QMI may reconnect without destroying its sensor objects. */
		existing = device_find_child(dev, node, renoir_thermal_alias_match);
		if (existing) {
			put_device(existing);
			continue;
		}
		alias = kzalloc(sizeof(*alias), GFP_KERNEL);
		if (!alias) {
			ret = -ENOMEM;
			goto fail;
		}
		device_initialize(&alias->dev);
		alias->dev.parent = dev;
		alias->dev.of_node = of_node_get(node);
		alias->dev.release = renoir_thermal_alias_release;
		ret = dev_set_name(&alias->dev, "%s:%pOFn", dev_name(dev), node);
		if (!ret)
			ret = device_add(&alias->dev);
		if (ret) {
			put_device(&alias->dev);
			goto fail;
		}
		alias->zone = thermal_zone_of_sensor_register(&alias->dev,
							     0, data, ops);
		if (IS_ERR(alias->zone)) {
			ret = PTR_ERR(alias->zone);
			device_unregister(&alias->dev);
			goto fail;
		}
		ret = devm_add_action_or_reset(dev,
				renoir_thermal_alias_unregister, alias);
		if (ret)
			goto fail;
	}
	return 0;
fail:
	of_node_put(node);
	return ret;
}

#endif
