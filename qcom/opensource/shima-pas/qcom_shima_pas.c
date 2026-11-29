// SPDX-License-Identifier: GPL-2.0-only
#include <linux/elf.h>
#include <linux/firmware.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_address.h>
#include <linux/of_device.h>
#include <linux/platform_device.h>
#include <linux/qcom_scm.h>
#include <linux/remoteproc.h>
#include <linux/slab.h>
#include <linux/soc/qcom/mdt_loader.h>
#include <linux/remoteproc/qcom_pil_info_renoir.h>
#include <linux/remoteproc/qcom_q6v5_renoir.h>
#include <linux/remoteproc/qcom_rproc_vendor.h>
#include <linux/remoteproc/qcom_shima_pas_aop.h>
#include <linux/remoteproc/qcom_shima_pas_resources.h>
#include <linux/remoteproc/qcom_shima_pas_scm.h>

struct shima_pas_data {
	const char *name;
	const char *ssr_name;
	u32 pas_id;
	u32 smem_id;
	u32 minidump_id;
	u32 ssctl_id;
};

static const struct shima_pas_data shima_adsp = {
	.name = "adsp", .ssr_name = "lpass",
	.pas_id = 1, .smem_id = 423, .minidump_id = 5, .ssctl_id = 20,
};

static const struct shima_pas_data shima_modem = {
	.name = "modem", .ssr_name = "modem",
	.pas_id = 4, .smem_id = 421, .minidump_id = 3, .ssctl_id = 18,
};

static const struct shima_pas_data shima_cdsp = {
	.name = "cdsp", .ssr_name = "cdsp",
	.pas_id = 18, .smem_id = 601, .minidump_id = 7, .ssctl_id = 23,
};

struct shima_pas {
	struct device *dev;
	struct rproc *rproc;
	struct qcom_q6v5 q6v5;
	struct qcom_rproc_glink glink;
	struct qcom_rproc_ssr ssr;
	struct qcom_sysmon *sysmon;
	struct qcom_shima_pas_resources *resources;
	struct qcom_shima_pas_aop *aop;
	struct qcom_shima_pas_scm *scm;
	void __iomem *memory;
	phys_addr_t mem_phys;
	phys_addr_t mem_reloc;
	size_t mem_size;
	u32 pas_id;
	u32 minidump_id;
	bool aop_on;
};

static int shima_pas_release_resources(struct shima_pas *pas)
{
	int ret;

	qcom_shima_pas_proxy_unvote(pas->resources);
	if (!pas->aop_on)
		return 0;
	ret = qcom_shima_pas_aop_set(pas->aop, false);
	if (!ret)
		pas->aop_on = false;
	return ret;
}

static int shima_pas_unprepare(struct rproc *rproc)
{
	return shima_pas_release_resources(rproc->priv);
}

static int shima_pas_load(struct rproc *rproc, const struct firmware *fw)
{
	struct shima_pas *pas = rproc->priv;
	int ret, err;

	ret = qcom_shima_pas_aop_set(pas->aop, true);
	if (ret)
		return ret;
	pas->aop_on = true;
	ret = qcom_shima_pas_proxy_vote(pas->resources);
	if (ret)
		goto release_resources;
	ret = qcom_shima_pas_scm_vote(pas->scm);
	if (ret)
		goto release_resources;
	ret = qcom_mdt_load(pas->dev, fw, rproc->firmware, pas->pas_id,
			   (void __force *)pas->memory, pas->mem_phys,
			   pas->mem_size, &pas->mem_reloc);
	err = qcom_shima_pas_scm_unvote(pas->scm);
	if (err) {
		dev_warn(pas->dev, "SCM bandwidth release after load: %d\n", err);
		if (!ret)
			ret = err;
	}
	if (ret)
		goto release_resources;
	qcom_pil_info_store(rproc->name, pas->mem_phys, pas->mem_size);
	return 0;

release_resources:
	err = shima_pas_release_resources(pas);
	if (err)
		dev_warn(pas->dev, "AOP cleanup after load failure: %d\n", err);
	return ret;
}

static void shima_pas_handover(struct qcom_q6v5 *q6v5)
{
	struct shima_pas *pas = container_of(q6v5, struct shima_pas, q6v5);

	qcom_shima_pas_proxy_unvote(pas->resources);
}

static int shima_pas_start(struct rproc *rproc)
{
	struct shima_pas *pas = rproc->priv;
	int ret, err;

	qcom_q6v5_prepare(&pas->q6v5);
	ret = qcom_shima_pas_scm_vote(pas->scm);
	if (ret)
		goto unprepare_q6;
	ret = qcom_scm_pas_auth_and_reset(pas->pas_id);
	err = qcom_shima_pas_scm_unvote(pas->scm);
	if (err)
		dev_warn(pas->dev, "SCM bandwidth release after auth: %d\n", err);
	if (ret)
		goto unprepare_q6;
	if (err) {
		ret = err;
		goto shutdown_pas;
	}
	ret = qcom_q6v5_wait_for_start(&pas->q6v5, msecs_to_jiffies(5000));
	if (!ret)
		return 0;
	dev_err(pas->dev, "%s start timed out: %d\n", rproc->name, ret);

shutdown_pas:
	err = qcom_scm_pas_shutdown(pas->pas_id);
	if (err)
		dev_warn(pas->dev, "PAS shutdown after start failure: %d\n", err);
unprepare_q6:
	qcom_q6v5_unprepare(&pas->q6v5);
	err = shima_pas_release_resources(pas);
	if (err)
		dev_warn(pas->dev, "AOP cleanup after start failure: %d\n", err);
	return ret;
}

static int shima_pas_stop(struct rproc *rproc)
{
	struct shima_pas *pas = rproc->priv;
	int ret, err;

	ret = qcom_q6v5_request_stop(&pas->q6v5, pas->sysmon);
	if (ret)
		dev_warn(pas->dev, "%s stop acknowledgement: %d\n", rproc->name, ret);
	ret = qcom_scm_pas_shutdown(pas->pas_id);
	qcom_q6v5_unprepare(&pas->q6v5);
	err = shima_pas_release_resources(pas);
	if (err)
		dev_warn(pas->dev, "AOP cleanup after shutdown: %d\n", err);
	return ret ? ret : err;
}

static void *shima_pas_da_to_va(struct rproc *rproc, u64 da, size_t len,
			       bool *is_iomem)
{
	struct shima_pas *pas = rproc->priv;
	u64 offset;

	if (da < pas->mem_reloc)
		return NULL;
	offset = da - pas->mem_reloc;
	if (offset > pas->mem_size || len > pas->mem_size - offset)
		return NULL;
	if (is_iomem)
		*is_iomem = true;
	return (void __force *)(pas->memory + offset);
}

static void shima_pas_coredump(struct rproc *rproc)
{
	struct shima_pas *pas = rproc->priv;

	qcom_minidump(rproc, pas->minidump_id);
}

static unsigned long shima_pas_panic(struct rproc *rproc)
{
	struct shima_pas *pas = rproc->priv;

	return qcom_q6v5_panic(&pas->q6v5);
}

static const struct rproc_ops shima_pas_ops = {
	.unprepare = shima_pas_unprepare,
	.load = shima_pas_load,
	.start = shima_pas_start,
	.stop = shima_pas_stop,
	.da_to_va = shima_pas_da_to_va,
	.coredump = shima_pas_coredump,
	.panic = shima_pas_panic,
};

static void shima_pas_free(void *data)
{
	rproc_free(data);
}

static int shima_pas_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	const struct shima_pas_data *data = of_device_get_match_data(dev);
	struct device_node *memory;
	struct shima_pas *pas;
	struct resource res;
	struct rproc *rproc;
	const char *name;
	char *firmware;
	u32 pas_id, smem_id, minidump_id, ssctl_id;
	int ret;

	if (!data)
		return -EINVAL;
	if (!qcom_scm_is_available())
		return -EPROBE_DEFER;
	ret = of_property_read_string(dev->of_node, "qcom,firmware-name", &name);
	if (ret)
		return ret;
	if (strcmp(name, data->name))
		return -EINVAL;
	ret = of_property_read_u32(dev->of_node, "qcom,pas-id", &pas_id);
	if (ret)
		return ret;
	ret = of_property_read_u32(dev->of_node, "qcom,smem-id", &smem_id);
	if (ret)
		return ret;
	ret = of_property_read_u32(dev->of_node, "qcom,minidump-id", &minidump_id);
	if (ret)
		return ret;
	ret = of_property_read_u32(dev->of_node, "qcom,ssctl-instance-id", &ssctl_id);
	if (ret)
		return ret;
	if (pas_id != data->pas_id || smem_id != data->smem_id ||
	    minidump_id != data->minidump_id || ssctl_id != data->ssctl_id)
		return -EINVAL;

	firmware = devm_kasprintf(dev, GFP_KERNEL, "%s.mdt", name);
	if (!firmware)
		return -ENOMEM;
	rproc = rproc_alloc(dev, name, &shima_pas_ops, firmware, sizeof(*pas));
	if (!rproc)
		return -ENOMEM;
	ret = devm_add_action_or_reset(dev, shima_pas_free, rproc);
	if (ret)
		return ret;
	/* Consumers boot only after firmware mounts; ADSP also selects its fuse variant. */
	rproc->auto_boot = false;
	rproc_coredump_set_elf_info(rproc,
		of_property_read_bool(dev->of_node, "qcom,minidump-as-elf32") ?
		ELFCLASS32 : ELFCLASS64, EM_NONE);
	pas = rproc->priv;
	pas->dev = dev;
	pas->rproc = rproc;
	pas->pas_id = pas_id;
	pas->minidump_id = minidump_id;
	platform_set_drvdata(pdev, pas);
	memory = of_parse_phandle(dev->of_node, "memory-region", 0);
	if (!memory)
		return -EINVAL;
	ret = of_address_to_resource(memory, 0, &res);
	of_node_put(memory);
	if (ret)
		return ret;
	pas->mem_phys = pas->mem_reloc = res.start;
	pas->mem_size = resource_size(&res);
	pas->memory = devm_ioremap_wc(dev, pas->mem_phys, pas->mem_size);
	if (!pas->memory)
		return -ENOMEM;
	ret = qcom_shima_pas_resources_get(dev, &pas->resources);
	if (ret)
		return ret;
	ret = qcom_shima_pas_aop_get(dev, name, &pas->aop);
	if (ret)
		return ret;
	ret = qcom_shima_pas_scm_get(dev, &pas->scm);
	if (ret)
		return dev_err_probe(dev, ret, "failed to get SCM PAS path\n");
	ret = qcom_q6v5_init(&pas->q6v5, pdev, rproc, smem_id,
			     shima_pas_handover);
	if (ret)
		return ret;
	ret = qcom_add_glink_subdev(rproc, &pas->glink, data->ssr_name);
	if (ret)
		return ret;
	ret = qcom_add_ssr_subdev(rproc, &pas->ssr, data->ssr_name);
	if (ret)
		goto remove_glink;
	pas->sysmon = qcom_add_sysmon_subdev(rproc, name, ssctl_id);
	if (IS_ERR(pas->sysmon)) {
		ret = PTR_ERR(pas->sysmon);
		goto remove_ssr;
	}
	ret = rproc_add(rproc);
	if (!ret)
		return 0;
	qcom_remove_sysmon_subdev(pas->sysmon);
remove_ssr:
	qcom_remove_ssr_subdev(rproc, &pas->ssr);
remove_glink:
	qcom_remove_glink_subdev(rproc, &pas->glink);
	return ret;
}

static int shima_pas_remove(struct platform_device *pdev)
{
	struct shima_pas *pas = platform_get_drvdata(pdev);

	rproc_del(pas->rproc);
	qcom_remove_sysmon_subdev(pas->sysmon);
	qcom_remove_ssr_subdev(pas->rproc, &pas->ssr);
	qcom_remove_glink_subdev(pas->rproc, &pas->glink);
	return 0;
}

static const struct of_device_id shima_pas_match[] = {
	{ .compatible = "xiaomi,renoir-adsp-pas", .data = &shima_adsp },
	{ .compatible = "xiaomi,renoir-modem-pas", .data = &shima_modem },
	{ .compatible = "xiaomi,renoir-cdsp-pas", .data = &shima_cdsp },
	{ }
};
MODULE_DEVICE_TABLE(of, shima_pas_match);

static struct platform_driver shima_pas_driver = {
	.probe = shima_pas_probe,
	.remove = shima_pas_remove,
	.driver = {
		.name = "renoir-adsp-pas",
		.of_match_table = shima_pas_match,
	},
};
module_platform_driver(shima_pas_driver);
MODULE_DESCRIPTION("Xiaomi Renoir Shima DSP and modem PAS adapter");
MODULE_LICENSE("GPL v2");
