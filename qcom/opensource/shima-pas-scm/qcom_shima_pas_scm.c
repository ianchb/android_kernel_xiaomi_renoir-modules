// SPDX-License-Identifier: GPL-2.0-only
#include <linux/device.h>
#include <linux/err.h>
#include <linux/interconnect.h>
#include <linux/limits.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/slab.h>

#include <linux/remoteproc/qcom_shima_pas_scm.h>

struct qcom_shima_pas_scm {
	struct device *dev;
	struct icc_path *path;
	struct mutex lock;
	unsigned int users;
};

int qcom_shima_pas_scm_get(struct device *dev,
			 struct qcom_shima_pas_scm **result)
{
	struct qcom_shima_pas_scm *scm;
	struct platform_device *supplier;
	struct device_node *node;
	struct device_link *link;
	int ret = 0;

	node = of_parse_phandle(dev->of_node, "qcom,scm-pas", 0);
	if (!node)
		return -EINVAL;

	supplier = of_find_device_by_node(node);
	of_node_put(node);
	if (!supplier)
		return -EPROBE_DEFER;

	device_lock(&supplier->dev);
	scm = platform_get_drvdata(supplier);
	if (!scm) {
		ret = -EPROBE_DEFER;
		goto out;
	}

	link = device_link_add(dev, &supplier->dev,
			       DL_FLAG_AUTOREMOVE_CONSUMER);
	if (!link) {
		ret = -ENOMEM;
		goto out;
	}

	*result = scm;
out:
	device_unlock(&supplier->dev);
	put_device(&supplier->dev);
	return ret;
}
EXPORT_SYMBOL_GPL(qcom_shima_pas_scm_get);

int qcom_shima_pas_scm_vote(struct qcom_shima_pas_scm *scm)
{
	int ret = 0;

	mutex_lock(&scm->lock);
	if (scm->users == UINT_MAX) {
		ret = -EOVERFLOW;
		goto out;
	}

	if (!scm->users) {
		ret = icc_set_bw(scm->path, 0, UINT_MAX);
		if (ret)
			goto out;
	}
	scm->users++;
out:
	mutex_unlock(&scm->lock);
	return ret;
}
EXPORT_SYMBOL_GPL(qcom_shima_pas_scm_vote);

int qcom_shima_pas_scm_unvote(struct qcom_shima_pas_scm *scm)
{
	int ret = 0;

	mutex_lock(&scm->lock);
	if (!scm->users) {
		ret = -EINVAL;
		goto out;
	}

	if (!--scm->users)
		ret = icc_set_bw(scm->path, 0, 0);
out:
	mutex_unlock(&scm->lock);
	return ret;
}
EXPORT_SYMBOL_GPL(qcom_shima_pas_scm_unvote);

static void shima_pas_scm_put(void *data)
{
	icc_put(data);
}

static int shima_pas_scm_probe(struct platform_device *pdev)
{
	struct qcom_shima_pas_scm *scm;
	int ret;

	scm = devm_kzalloc(&pdev->dev, sizeof(*scm), GFP_KERNEL);
	if (!scm)
		return -ENOMEM;

	scm->dev = &pdev->dev;
	mutex_init(&scm->lock);
	scm->path = of_icc_get(&pdev->dev, NULL);
	if (IS_ERR(scm->path))
		return dev_err_probe(&pdev->dev, PTR_ERR(scm->path),
				     "failed to get SCM interconnect path\n");
	if (!scm->path)
		return dev_err_probe(&pdev->dev, -ENODEV,
				     "missing SCM interconnect path\n");

	ret = devm_add_action_or_reset(&pdev->dev, shima_pas_scm_put,
				      scm->path);
	if (ret)
		return ret;

	platform_set_drvdata(pdev, scm);
	return 0;
}

static int shima_pas_scm_remove(struct platform_device *pdev)
{
	struct qcom_shima_pas_scm *scm = platform_get_drvdata(pdev);
	int ret;

	platform_set_drvdata(pdev, NULL);
	mutex_lock(&scm->lock);
	ret = icc_set_bw(scm->path, 0, 0);
	if (ret)
		dev_err(&pdev->dev, "failed to release SCM bandwidth: %d\n", ret);
	scm->users = 0;
	mutex_unlock(&scm->lock);
	return 0;
}

static const struct of_device_id shima_pas_scm_of_match[] = {
	{ .compatible = "qcom,pil-tz-scm-pas" },
	{ }
};
MODULE_DEVICE_TABLE(of, shima_pas_scm_of_match);

static struct platform_driver shima_pas_scm_driver = {
	.probe = shima_pas_scm_probe,
	.remove = shima_pas_scm_remove,
	.driver = {
		.name = "qcom-shima-pas-scm",
		.of_match_table = shima_pas_scm_of_match,
	},
};
module_platform_driver(shima_pas_scm_driver);

MODULE_DESCRIPTION("Shima shared PAS authentication interconnect vote");
MODULE_LICENSE("GPL");
