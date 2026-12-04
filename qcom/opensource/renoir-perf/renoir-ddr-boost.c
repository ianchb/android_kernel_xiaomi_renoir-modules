// SPDX-License-Identifier: GPL-2.0-only
#include <dt-bindings/interconnect/qcom,icc.h>
#include <linux/devfreq.h>
#include <linux/interconnect.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/pm_opp.h>

struct ddr_boost {
	struct devfreq_dev_profile profile;
	struct icc_path *path;
	unsigned long floor;
	unsigned long current_vote;
};

static int ddr_target(struct device *dev, unsigned long *freq, u32 flags)
{
	struct ddr_boost *boost = dev_get_drvdata(dev);
	struct dev_pm_opp *opp;
	u32 peak;
	int ret;

	/* The legacy OPP table stores MiB/s, whereas ICC takes kB/s. */
	*freq = max(*freq, boost->floor);
	opp = devfreq_recommended_opp(dev, freq, flags);
	if (IS_ERR(opp))
		return PTR_ERR(opp);
	dev_pm_opp_put(opp);

	peak = DIV_ROUND_UP_ULL((u64)*freq * SZ_1M, 1000);
	ret = icc_set_bw(boost->path, 0, peak);
	if (!ret)
		boost->current_vote = *freq;
	return ret;
}

static int ddr_get_cur_freq(struct device *dev, unsigned long *freq)
{
	struct ddr_boost *boost = dev_get_drvdata(dev);

	*freq = boost->current_vote;
	return 0;
}

static ssize_t boost_floor_show(struct device *dev,
				struct device_attribute *attr, char *buf)
{
	struct devfreq *df = container_of(dev, struct devfreq, dev);
	struct ddr_boost *boost = dev_get_drvdata(dev->parent);
	unsigned long floor;

	mutex_lock(&df->lock);
	floor = boost->floor;
	mutex_unlock(&df->lock);
	return sysfs_emit(buf, "%lu\n", floor);
}

static ssize_t boost_floor_store(struct device *dev, struct device_attribute *attr,
				 const char *buf, size_t count)
{
	struct devfreq *df = container_of(dev, struct devfreq, dev);
	struct ddr_boost *boost = dev_get_drvdata(dev->parent);
	unsigned long value, previous;
	int ret;

	ret = kstrtoul(buf, 10, &value);
	if (ret)
		return ret;

	mutex_lock(&df->lock);
	previous = boost->floor;
	/* Match the legacy endpoint: zero releases the floor. */
	boost->floor = value ?: df->profile->freq_table[0];
	ret = update_devfreq(df);
	if (ret)
		boost->floor = previous;
	mutex_unlock(&df->lock);
	return ret ? ret : count;
}

static struct device_attribute legacy_min_freq =
	__ATTR(min_freq, 0644, boost_floor_show, boost_floor_store);

static int ddr_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *memory;
	struct ddr_boost *boost;
	struct dev_pm_opp *opp;
	struct devfreq *df;
	unsigned long floor = 0;
	u32 ddr_type, mask;
	int ret;

	if (strcmp(dev_name(dev), "soc:qcom,cpu-llcc-ddr-bw"))
		return -ENODEV;

	memory = of_find_node_by_path("/memory");
	if (!memory)
		return -ENODEV;
	ret = of_property_read_u32(memory, "ddr_device_type", &ddr_type);
	of_node_put(memory);
	if (ret || ddr_type >= 32)
		return -EINVAL;
	mask = BIT(ddr_type);
	ret = devm_pm_opp_set_supported_hw(dev, &mask, 1);
	if (ret)
		return ret;
	ret = devm_pm_opp_of_add_table(dev);
	if (ret)
		return ret;

	boost = devm_kzalloc(dev, sizeof(*boost), GFP_KERNEL);
	if (!boost)
		return -ENOMEM;
	boost->path = devm_of_icc_get(dev, NULL);
	if (IS_ERR(boost->path))
		return PTR_ERR(boost->path);
	if (of_property_read_bool(dev->of_node, "qcom,active-only"))
		icc_set_tag(boost->path, QCOM_ICC_TAG_ACTIVE_ONLY);

	opp = dev_pm_opp_find_freq_ceil(dev, &floor);
	if (IS_ERR(opp))
		return PTR_ERR(opp);
	dev_pm_opp_put(opp);
	boost->floor = floor;
	boost->profile.initial_freq = floor;
	boost->profile.target = ddr_target;
	boost->profile.get_cur_freq = ddr_get_cur_freq;
	platform_set_drvdata(pdev, boost);

	df = devm_devfreq_add_device(dev, &boost->profile, "powersave", NULL);
	if (IS_ERR(df))
		return PTR_ERR(df);

	/* Generic min_freq rounds writes to kHz; the HAL sends MiB/s. */
	device_remove_file(&df->dev, &legacy_min_freq);
	return device_create_file(&df->dev, &legacy_min_freq);
}

static const struct of_device_id ddr_match[] = {
	{ .compatible = "qcom,devfreq-icc-ddr" },
	{}
};
MODULE_DEVICE_TABLE(of, ddr_match);

static struct platform_driver ddr_driver = {
	.probe = ddr_probe,
	.driver = {
		.name = "renoir-ddr-boost",
		.of_match_table = ddr_match,
	},
};
module_platform_driver(ddr_driver);
MODULE_DESCRIPTION("Renoir Perf HAL LLCC-to-DDR bandwidth floor");
MODULE_LICENSE("GPL");
