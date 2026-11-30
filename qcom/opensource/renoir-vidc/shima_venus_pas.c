// SPDX-License-Identifier: GPL-2.0-only
#include <linux/firmware.h>
#include <linux/interconnect.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of_address.h>
#include <linux/platform_device.h>
#include <linux/qcom_scm.h>
#include <linux/remoteproc.h>
#include <linux/remoteproc/qcom_shima_pas_resources.h>
#include <linux/remoteproc/qcom_shima_pas_scm.h>
#include <linux/soc/qcom/mdt_loader.h>

#define VENUS_PAS_ID 9

struct shima_venus {
	struct device *dev;
	struct qcom_shima_pas_resources *resources;
	struct qcom_shima_pas_scm *scm;
	struct icc_path *path;
	struct delayed_work handover;
	u32 timeout_ms;
	void __iomem *memory;
	struct resource region;
};

static void venus_unvote(struct shima_venus *v)
{
	qcom_shima_pas_proxy_unvote(v->resources);
	icc_set_bw(v->path, 0, 0);
}

static void venus_handover(struct work_struct *work)
{
	struct shima_venus *v = container_of(to_delayed_work(work),
					     struct shima_venus, handover);
	venus_unvote(v);
}

static int venus_vote(struct shima_venus *v)
{
	int ret;

	cancel_delayed_work_sync(&v->handover);
	ret = icc_set_bw(v->path, 0, U32_MAX);
	if (ret)
		return ret;
	ret = qcom_shima_pas_proxy_vote(v->resources);
	if (ret)
		icc_set_bw(v->path, 0, 0);
	return ret;
}

static int venus_prepare(struct rproc *rproc)
{
	return venus_vote(rproc->priv);
}

static int venus_unprepare(struct rproc *rproc)
{
	struct shima_venus *v = rproc->priv;

	cancel_delayed_work_sync(&v->handover);
	venus_unvote(v);
	return 0;
}

static int venus_load(struct rproc *rproc, const struct firmware *fw)
{
	struct shima_venus *v = rproc->priv;
	ssize_t size = qcom_mdt_get_size(fw);
	int ret;

	if (size < 0)
		return size;
	if (size > resource_size(&v->region))
		return -EFBIG;
	ret = qcom_shima_pas_scm_vote(v->scm);
	if (ret)
		return ret;
	ret = qcom_mdt_load(v->dev, fw, rproc->firmware, VENUS_PAS_ID,
			    (void __force *)v->memory, v->region.start,
			    resource_size(&v->region), NULL);
	qcom_shima_pas_scm_unvote(v->scm);
	return ret;
}

static int venus_start(struct rproc *rproc)
{
	struct shima_venus *v = rproc->priv;
	int ret;

	ret = qcom_shima_pas_scm_vote(v->scm);
	if (ret)
		return ret;
	ret = qcom_scm_pas_auth_and_reset(VENUS_PAS_ID);
	qcom_shima_pas_scm_unvote(v->scm);
	if (!ret)
		schedule_delayed_work(&v->handover, msecs_to_jiffies(v->timeout_ms));
	return ret;
}

static int venus_stop(struct rproc *rproc)
{
	struct shima_venus *v = rproc->priv;
	int ret;

	ret = venus_vote(v);
	if (ret)
		return ret;
	ret = qcom_scm_pas_shutdown(VENUS_PAS_ID);
	venus_unvote(v);
	return ret;
}

static const struct rproc_ops venus_ops = {
	.prepare = venus_prepare, .unprepare = venus_unprepare,
	.load = venus_load, .start = venus_start, .stop = venus_stop,
};

static int venus_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct device_node *np;
	struct shima_venus *v;
	struct rproc *rproc;
	const char *firmware;
	u32 id;
	int ret;

	ret = of_property_read_u32(dev->of_node, "qcom,pas-id", &id);
	if (ret || id != VENUS_PAS_ID)
		return -EINVAL;
	ret = of_property_read_string(dev->of_node, "firmware-name", &firmware);
	if (ret)
		return ret;
	rproc = rproc_alloc(dev, "venus", &venus_ops, firmware, sizeof(*v));
	if (!rproc)
		return -ENOMEM;
	v = rproc->priv;
	v->dev = dev;
	rproc->auto_boot = false;
	INIT_DELAYED_WORK(&v->handover, venus_handover);
	ret = of_property_read_u32(dev->of_node, "qcom,proxy-timeout-ms", &v->timeout_ms);
	if (ret)
		goto free;
	np = of_parse_phandle(dev->of_node, "memory-region", 0);
	ret = np ? of_address_to_resource(np, 0, &v->region) : -EINVAL;
	of_node_put(np);
	if (ret)
		goto free;
	v->memory = devm_ioremap_wc(dev, v->region.start, resource_size(&v->region));
	if (!v->memory) {
		ret = -ENOMEM;
		goto free;
	}
	ret = qcom_shima_pas_resources_get(dev, &v->resources);
	if (ret)
		goto free;
	ret = qcom_shima_pas_scm_get(dev, &v->scm);
	if (ret)
		goto free;
	v->path = of_icc_get(dev, "pil-venus");
	if (IS_ERR(v->path)) {
		ret = PTR_ERR(v->path);
		goto free;
	}
	ret = rproc_add(rproc);
	if (ret) {
		icc_put(v->path);
		goto free;
	}
	platform_set_drvdata(pdev, rproc);
	return 0;
free:
	rproc_free(rproc);
	return dev_err_probe(dev, ret, "Venus PAS registration failed\n");
}

static int venus_remove(struct platform_device *pdev)
{
	struct rproc *rproc = platform_get_drvdata(pdev);
	struct shima_venus *v = rproc->priv;

	rproc_del(rproc);
	cancel_delayed_work_sync(&v->handover);
	icc_put(v->path);
	rproc_free(rproc);
	return 0;
}

static const struct of_device_id venus_match[] = {
	{ .compatible = "qcom,shima-venus-pas" }, {}
};
MODULE_DEVICE_TABLE(of, venus_match);

static struct platform_driver venus_driver = {
	.probe = venus_probe,
	.remove = venus_remove,
	.driver = { .name = "shima-venus-pas", .of_match_table = venus_match },
};
module_platform_driver(venus_driver);
MODULE_DESCRIPTION("Qualcomm Shima Venus PAS firmware loader");
MODULE_LICENSE("GPL");
