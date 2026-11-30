// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2012-2020, The Linux Foundation. All rights reserved.
 * Copyright (c) 2022, Qualcomm Innovation Center, Inc. All rights reserved.
 */

#include <linux/iio/iio.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/regmap.h>
#include "adc-tm.h"

static int adc_tm7_get_temp(void *data, int *temp)
{
	return adc_tm_get_temp_vadc(data, temp);
}

static const struct thermal_zone_of_device_ops adc_tm7_zone_ops = {
	.get_temp = adc_tm7_get_temp,
	.set_trips = adc_tm7_set_trip_temp,
};

static int adc_tm7_parse_sensor(struct device_node *np, struct adc_tm_sensor *s,
				struct iio_channel *channels, u32 *id)
{
	static const u32 settle_us[] = { 15, 100, 200, 300, 400, 500, 600, 700,
		1000, 2000, 4000, 8000, 16000, 32000, 64000, 128000 };
	static const u32 decimation[] = { 85, 340, 1360 };
	struct iio_channel *chan;
	u32 value;

	if (of_property_read_u32(np, "reg", id) || *id > 0xfff ||
	    of_property_read_bool(np, "qcom,kernel-client"))
		return -EINVAL;
	s->sid = *id >> 8;
	s->adc_ch = *id & 0xff;
	for (chan = channels; chan->indio_dev; chan++) {
		if (chan->channel->channel == s->adc_ch && chan->channel->channel2 == s->sid) {
			s->adc = chan;
			break;
		}
	}
	if (!s->adc)
		return -EINVAL;

	s->cal_sel = of_property_read_bool(np, "qcom,ratiometric") ? 1 : 2;
	s->meas_time = 2; /* 1 second */
	s->decimation = 2;
	if (!of_property_read_u32(np, "qcom,hw-settle-time", &value)) {
		for (s->hw_settle_time = 0; s->hw_settle_time < ARRAY_SIZE(settle_us); s->hw_settle_time++)
			if (settle_us[s->hw_settle_time] == value)
				break;
		if (s->hw_settle_time == ARRAY_SIZE(settle_us))
			return -EINVAL;
	}
	if (!of_property_read_u32(np, "qcom,decimation", &value)) {
		for (s->decimation = 0; s->decimation < ARRAY_SIZE(decimation); s->decimation++)
			if (decimation[s->decimation] == value)
				break;
		if (s->decimation == ARRAY_SIZE(decimation))
			return -EINVAL;
	}
	if (!of_property_read_u32(np, "qcom,avg-samples", &value)) {
		if (!is_power_of_2(value) || value > 16)
			return -EINVAL;
		s->fast_avg_samples = ilog2(value);
	}
	return 0;
}

static int adc_tm7_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *child;
	struct iio_channel *channels;
	struct adc_tm_chip *chip;
	unsigned int n = of_get_available_child_count(dev->of_node), i = 0;
	int ret;
	u32 id;

	if (!n || n > 8)
		return -EINVAL;
	chip = devm_kzalloc(dev, struct_size(chip, sensor, n), GFP_KERNEL);
	if (!chip)
		return -ENOMEM;
	chip->regmap = dev_get_regmap(dev->parent, NULL);
	if (!chip->regmap)
		return -EPROBE_DEFER;
	ret = of_property_read_u32(dev->of_node, "reg", &chip->base);
	if (ret)
		return ret;
	channels = devm_iio_channel_get_all(dev);
	if (IS_ERR(channels))
		return PTR_ERR(channels);
	chip->dt_channels = n;
	chip->dev = dev;
	for_each_available_child_of_node(dev->of_node, child) {
		struct adc_tm_sensor *s = &chip->sensor[i];

		s->chip = chip;
		s->btm_ch = i++;
		ret = adc_tm7_parse_sensor(child, s, channels, &id);
		if (ret) {
			dev_err(dev, "Invalid ADC-TM7 channel %pOF: %d\n", child, ret);
			of_node_put(child);
			return ret;
		}
	}
	ret = adc_tm7_init(chip, n);
	if (ret)
		return ret;
	ret = devm_add_action_or_reset(dev, adc_tm7_shutdown, chip);
	if (ret)
		return ret;
	for (i = 0; i < n; i++) {
		struct adc_tm_sensor *s = &chip->sensor[i];

		id = (s->sid << 8) | s->adc_ch;
		s->tzd = devm_thermal_zone_of_sensor_register(dev, id, s, &adc_tm7_zone_ops);
		if (IS_ERR(s->tzd))
			return dev_err_probe(dev, PTR_ERR(s->tzd), "thermal channel %#x\n", id);
	}
	return adc_tm7_register_interrupts(chip);
}

static const struct of_device_id adc_tm7_match[] = {
	{ .compatible = "qcom,adc-tm7" },
	{}
};
MODULE_DEVICE_TABLE(of, adc_tm7_match);

static struct platform_driver adc_tm7_driver = {
	.probe = adc_tm7_probe,
	.driver = { .name = "qti-adc-tm7", .of_match_table = adc_tm7_match },
};
module_platform_driver(adc_tm7_driver);
MODULE_DESCRIPTION("Qualcomm PMIC7 thermal threshold monitor");
MODULE_LICENSE("GPL v2");
