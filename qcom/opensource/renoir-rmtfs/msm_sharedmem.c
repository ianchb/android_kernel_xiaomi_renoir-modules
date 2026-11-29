// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2015-2020, The Linux Foundation. All rights reserved.
 * Shima RMTFS userspace ABI from sm8350 drivers/uio/msm_sharedmem.
 */
#include <linux/dma-mapping.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/overflow.h>
#include <linux/platform_device.h>
#include <linux/qcom_scm_renoir.h>
#include <linux/sizes.h>
#include <linux/uio_driver.h>

#define RMTFS_HLOS 0x3
#define RMTFS_MODEM 0xf
#define RMTFS_NAV 0x2b

struct rmtfs_memory {
	struct uio_info info;
	struct device *dev;
	void *cpu;
	dma_addr_t dma;
	size_t allocated;
	bool shared, nav;
};

static int sharedmem_mmap(struct uio_info *info, struct vm_area_struct *vma)
{
	struct uio_mem *mem = &info->mem[0];

	if (vma->vm_pgoff || !mem->size ||
	    vma->vm_end <= vma->vm_start ||
	    vma->vm_end - vma->vm_start > mem->size)
		return -EINVAL;

	vma->vm_page_prot = pgprot_writecombine(vma->vm_page_prot);
	return remap_pfn_range(vma, vma->vm_start, mem->addr >> PAGE_SHIFT,
			       vma->vm_end - vma->vm_start, vma->vm_page_prot);
}

static int sharedmem_assign(struct rmtfs_memory *mem, bool share)
{
	const u32 owners[] = { RMTFS_HLOS, RMTFS_MODEM, RMTFS_NAV };
	const struct qcom_scm_vmperm dest[] = {
		{ RMTFS_HLOS, QCOM_SCM_PERM_RW },
		{ RMTFS_MODEM, QCOM_SCM_PERM_RW },
		{ RMTFS_NAV, QCOM_SCM_PERM_RW },
	};
	unsigned int count = mem->nav ? 3 : 2;

	return qcom_scm_assign_mem_vmids(mem->info.mem[0].addr,
					mem->info.mem[0].size,
					owners, share ? 1 : count,
					dest, share ? count : 1);
}

static void sharedmem_release(void *data)
{
	struct rmtfs_memory *mem = data;
	int ret;

	if (mem->shared) {
		ret = sharedmem_assign(mem, false);
		if (ret) {
			/* Do not recycle pages still writable by a remote VM. */
			dev_err(mem->dev, "RMTFS reclaim failed (%d); retaining DMA allocation\n", ret);
			return;
		}
		mem->shared = false;
	}
	if (mem->cpu)
		dma_free_coherent(mem->dev, mem->allocated, mem->cpu, mem->dma);
}

static void sharedmem_unregister(void *data)
{
	uio_unregister_device(data);
}

static int msm_sharedmem_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct rmtfs_memory *mem;
	struct resource *res;
	u32 client;
	size_t size, guard;
	int ret;

	if (!qcom_scm_is_available())
		return -EPROBE_DEFER;
	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res || !resource_size(res) ||
	    resource_size(res) > SIZE_MAX ||
	    !IS_ALIGNED(res->start, PAGE_SIZE) ||
	    !IS_ALIGNED(resource_size(res), PAGE_SIZE))
		return -EINVAL;
	ret = of_property_read_u32(dev->of_node, "qcom,client-id", &client);
	if (ret || client != 1)
		return -EINVAL;
	mem = devm_kzalloc(dev, sizeof(*mem), GFP_KERNEL);
	if (!mem)
		return -ENOMEM;
	mem->dev = dev;
	mem->nav = of_property_read_bool(dev->of_node, "qcom,vm-nav-path");
	mem->info.name = res->name;
	mem->info.version = "1.0";
	mem->info.irq = UIO_IRQ_NONE;
	mem->info.mmap = sharedmem_mmap;
	mem->info.mem[0].addr = res->start;
	mem->info.mem[0].size = size = resource_size(res);
	mem->info.mem[0].memtype = UIO_MEM_PHYS;

	if (!res->start) {
		guard = of_property_read_bool(dev->of_node, "qcom,guard-memory") ? SZ_4K : 0;
		if (check_add_overflow(size, 2 * guard, &mem->allocated))
			return -EOVERFLOW;
		ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
		if (ret)
			return ret;
		mem->cpu = dma_alloc_coherent(dev, mem->allocated, &mem->dma, GFP_KERNEL);
		if (!mem->cpu)
			return -ENOMEM;
		mem->info.mem[0].addr = mem->dma + guard;
	}
	ret = devm_add_action_or_reset(dev, sharedmem_release, mem);
	if (ret)
		return ret;
	ret = sharedmem_assign(mem, true);
	if (ret)
		return dev_err_probe(dev, ret, "cannot share RMTFS with modem/NAV\n");
	mem->shared = true;
	ret = uio_register_device(dev, &mem->info);
	if (ret)
		return dev_err_probe(dev, ret, "cannot register RMTFS UIO\n");
	ret = devm_add_action_or_reset(dev, sharedmem_unregister, &mem->info);
	if (ret)
		return ret;
	platform_set_drvdata(pdev, mem);
	dev_info(dev, "%s: %pa bytes shared with modem%s\n", mem->info.name,
		 &mem->info.mem[0].size, mem->nav ? " and NAV" : "");
	return 0;
}

static const struct of_device_id msm_sharedmem_of_match[] = {
	{ .compatible = "qcom,sharedmem-uio" },
	{ }
};
MODULE_DEVICE_TABLE(of, msm_sharedmem_of_match);

static struct platform_driver msm_sharedmem_driver = {
	.probe = msm_sharedmem_probe,
	.driver = {
		.name = "msm_sharedmem",
		.of_match_table = msm_sharedmem_of_match,
		/* Firmware retains this allocation for the rest of the boot. */
		.suppress_bind_attrs = true,
	},
};

static int __init msm_sharedmem_init(void)
{
	return platform_driver_register(&msm_sharedmem_driver);
}
module_init(msm_sharedmem_init);
/* No module_exit: the boot-lifetime modem buffer must not be hot-unplugged. */
MODULE_DESCRIPTION("Shima legacy RMTFS shared-memory UIO adapter");
MODULE_LICENSE("GPL v2");
