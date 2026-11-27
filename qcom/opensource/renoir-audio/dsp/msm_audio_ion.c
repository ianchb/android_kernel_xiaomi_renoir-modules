// SPDX-License-Identifier: GPL-2.0-only
/* Copyright (c) 2013-2020, The Linux Foundation. All rights reserved. */
#include <linux/dma-buf.h>
#include <linux/dma-heap.h>
#include <linux/dma-mapping.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/overflow.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <dsp/msm_audio_ion.h>
#include <dsp/q6asm-v2.h>

struct audio_dma_mapping {
	struct list_head list;
	struct dma_buf *buf;
	struct device *dev;
	struct dma_buf_attachment *attachment;
	struct sg_table *table;
	struct dma_buf_map map;
	dma_addr_t address;
	unsigned int users;
	bool cma;
	bool cpu_access;
};

static DEFINE_MUTEX(audio_dma_lock);
static LIST_HEAD(audio_dma_mappings);
static DECLARE_WAIT_QUEUE_HEAD(audio_dma_idle);
static struct device *audio_dev, *audio_cma_dev;
static u64 audio_sid;
static unsigned int audio_active, audio_cma_active;
static bool audio_ready, audio_cma_ready;

static struct audio_dma_mapping *audio_dma_find(struct dma_buf *buf, bool cma)
{
	struct audio_dma_mapping *mapping;

	list_for_each_entry(mapping, &audio_dma_mappings, list)
		if (mapping->buf == buf && mapping->cma == cma)
			return mapping;
	return NULL;
}

static int audio_dma_address(struct sg_table *table, size_t size, u64 sid,
			     dma_addr_t *address)
{
	struct scatterlist *sg;
	u64 first = 0, next = 0, total = 0, length;
	unsigned int i;

	if (!size)
		return -EINVAL;
	for_each_sgtable_dma_sg(table, sg, i) {
		length = sg_dma_len(sg);
		if (!length)
			continue;
		if (!total)
			first = next = sg_dma_address(sg);
		if (sg_dma_address(sg) != next)
			return -ERANGE;
		if (check_add_overflow(next, length, &next) ||
		    check_add_overflow(total, length, &total))
			return -EOVERFLOW;
	}
	if (total < size)
		return -EINVAL;
	/* The APR wire address reserves its upper word for the stream ID. */
	if (first > U32_MAX || size - 1 > U32_MAX - first)
		return -ERANGE;
	*address = first | sid;
	return 0;
}

/* The caller owns one dma_buf reference on both success and failure. */
static int audio_dma_map(struct dma_buf *buf, bool cma, dma_addr_t *address,
			 size_t *length, void **vaddr)
{
	struct audio_dma_mapping *mapping;
	struct device *dev;
	int ret = 0;

	mutex_lock(&audio_dma_lock);
	if (!audio_ready || (cma && !audio_cma_ready)) {
		ret = -EPROBE_DEFER;
		goto unlock;
	}
	mapping = audio_dma_find(buf, cma);
	if (mapping) {
		if (mapping->users == U32_MAX) {
			ret = -EOVERFLOW;
			goto unlock;
		}
		mapping->users++;
		goto done;
	}
	dev = cma ? audio_cma_dev : audio_dev;
	mapping = kzalloc(sizeof(*mapping), GFP_KERNEL);
	if (!mapping) {
		ret = -ENOMEM;
		goto unlock;
	}
	mapping->buf = buf;
	mapping->cma = cma;
	mapping->dev = dev;
	mapping->users = 1;
	mapping->attachment = dma_buf_attach(buf, dev);
	if (IS_ERR(mapping->attachment)) {
		ret = PTR_ERR(mapping->attachment);
		goto free_mapping;
	}
	mapping->table = dma_buf_map_attachment(mapping->attachment,
						DMA_BIDIRECTIONAL);
	if (IS_ERR(mapping->table)) {
		ret = PTR_ERR(mapping->table);
		goto detach;
	}
	ret = audio_dma_address(mapping->table, buf->size, cma ? 0 : audio_sid,
				&mapping->address);
	if (ret)
		goto unmap;
	if (!cma) {
		ret = dma_buf_begin_cpu_access(buf, DMA_BIDIRECTIONAL);
		if (ret)
			goto unmap;
		mapping->cpu_access = true;
		ret = dma_buf_vmap(buf, &mapping->map);
		if (ret)
			goto end_cpu;
		if (mapping->map.is_iomem || dma_buf_map_is_null(&mapping->map)) {
			ret = -EOPNOTSUPP;
			dma_buf_vunmap(buf, &mapping->map);
			goto end_cpu;
		}
	}
	list_add_tail(&mapping->list, &audio_dma_mappings);
	if (cma)
		audio_cma_active++;
	else
		audio_active++;
done:
	*address = mapping->address;
	*length = buf->size;
	*vaddr = cma ? NULL : mapping->map.vaddr;
	goto unlock;
end_cpu:
	dma_buf_end_cpu_access(buf, DMA_BIDIRECTIONAL);
unmap:
	dma_buf_unmap_attachment(mapping->attachment, mapping->table,
				 DMA_BIDIRECTIONAL);
detach:
	dma_buf_detach(buf, mapping->attachment);
free_mapping:
	kfree(mapping);
unlock:
	mutex_unlock(&audio_dma_lock);
	return ret;
}

static int audio_dma_free(struct dma_buf *buf, bool cma)
{
	struct audio_dma_mapping *mapping;
	int ret = 0;

	if (!buf || IS_ERR(buf))
		return -EINVAL;
	mutex_lock(&audio_dma_lock);
	mapping = audio_dma_find(buf, cma);
	if (!mapping) {
		mutex_unlock(&audio_dma_lock);
		return -EINVAL;
	}
	if (!--mapping->users) {
		list_del(&mapping->list);
		if (mapping->cpu_access) {
			dma_buf_vunmap(buf, &mapping->map);
			ret = dma_buf_end_cpu_access(buf, DMA_BIDIRECTIONAL);
		}
		dma_buf_unmap_attachment(mapping->attachment, mapping->table,
					 DMA_BIDIRECTIONAL);
		dma_buf_detach(buf, mapping->attachment);
		if (cma)
			audio_cma_active--;
		else
			audio_active--;
		kfree(mapping);
	}
	mutex_unlock(&audio_dma_lock);
	dma_buf_put(buf);
	wake_up_all(&audio_dma_idle);
	return ret;
}

int msm_audio_ion_alloc(struct dma_buf **buf, size_t size, dma_addr_t *address,
			size_t *length, void **vaddr)
{
	struct dma_heap *heap;
	struct dma_buf *allocation;
	int ret;

	if (!buf || !address || !length || !vaddr || !size)
		return -EINVAL;
	*buf = NULL;
	*vaddr = NULL;
	*address = 0;
	*length = 0;
	if (size > SIZE_MAX - PAGE_SIZE + 1)
		return -EOVERFLOW;
	heap = dma_heap_find("system-uncached");
	if (!heap)
		return -EPROBE_DEFER;
	allocation = dma_heap_buffer_alloc(heap, size, O_RDWR | O_CLOEXEC, 0);
	dma_heap_put(heap);
	if (IS_ERR(allocation))
		return PTR_ERR(allocation);
	ret = audio_dma_map(allocation, false, address, length, vaddr);
	if (ret) {
		dma_buf_put(allocation);
		return ret;
	}
	*buf = allocation;
	return 0;
}
EXPORT_SYMBOL(msm_audio_ion_alloc);

static int audio_dma_import(struct dma_buf **buf, int fd, size_t size,
			    dma_addr_t *address, size_t *length, void **vaddr,
			    bool cma)
{
	struct dma_buf *imported;
	int ret;

	if (!buf || !address || !length || !vaddr)
		return -EINVAL;
	*buf = NULL;
	*vaddr = NULL;
	*address = 0;
	*length = 0;
	imported = dma_buf_get(fd);
	if (IS_ERR(imported))
		return PTR_ERR(imported);
	if (size > imported->size) {
		ret = -EINVAL;
		goto put;
	}
	ret = audio_dma_map(imported, cma, address, length, vaddr);
	if (ret)
		goto put;
	*buf = imported;
	return 0;
put:
	dma_buf_put(imported);
	return ret;
}

int msm_audio_ion_import(struct dma_buf **buf, int fd, size_t size,
			 dma_addr_t *address, size_t *length, void **vaddr)
{
	return audio_dma_import(buf, fd, size, address, length, vaddr, false);
}
EXPORT_SYMBOL(msm_audio_ion_import);

int msm_audio_ion_import_cma(struct dma_buf **buf, int fd, size_t size,
			     dma_addr_t *address, size_t *length, void **vaddr)
{
	return audio_dma_import(buf, fd, size, address, length, vaddr, true);
}
EXPORT_SYMBOL(msm_audio_ion_import_cma);

int msm_audio_ion_free(struct dma_buf *buf)
{
	return audio_dma_free(buf, false);
}
EXPORT_SYMBOL(msm_audio_ion_free);

int msm_audio_ion_free_cma(struct dma_buf *buf)
{
	return audio_dma_free(buf, true);
}
EXPORT_SYMBOL(msm_audio_ion_free_cma);

int msm_audio_ion_mmap(struct audio_buffer *buffer, struct vm_area_struct *vma)
{
	if (!buffer || !buffer->dma_buf || !vma)
		return -EINVAL;
	return dma_buf_mmap(buffer->dma_buf, vma, vma->vm_pgoff);
}
EXPORT_SYMBOL(msm_audio_ion_mmap);

int msm_audio_ion_cache_operations(struct audio_buffer *buffer, int operation)
{
	int ret;

	if (!buffer || !buffer->dma_buf ||
	    (operation != MSM_AUDIO_ION_INV_CACHES &&
	     operation != MSM_AUDIO_ION_CLEAN_CACHES))
		return -EINVAL;
	/* Let each exporter implement its own real cache policy. */
	ret = dma_buf_begin_cpu_access(buffer->dma_buf, DMA_BIDIRECTIONAL);
	if (ret)
		return ret;
	return dma_buf_end_cpu_access(buffer->dma_buf, DMA_BIDIRECTIONAL);
}
EXPORT_SYMBOL(msm_audio_ion_cache_operations);

int msm_audio_ion_get_smmu_info(struct device **dev, u64 *sid)
{
	int ret = 0;

	if (!dev || !sid)
		return -EINVAL;
	mutex_lock(&audio_dma_lock);
	if (!audio_ready)
		ret = -EPROBE_DEFER;
	else {
		*dev = audio_dev;
		*sid = audio_sid;
	}
	mutex_unlock(&audio_dma_lock);
	return ret;
}
EXPORT_SYMBOL(msm_audio_ion_get_smmu_info);

int msm_audio_ion_dma_map(dma_addr_t *physical, dma_addr_t *address,
			u32 size, enum dma_data_direction direction)
{
	dma_addr_t mapped;
	int ret = 0;

	if (!physical || !address || !size || !valid_dma_direction(direction))
		return -EINVAL;
	mutex_lock(&audio_dma_lock);
	if (!audio_ready) {
		ret = -EPROBE_DEFER;
		goto unlock;
	}
	mapped = dma_map_resource(audio_dev, *physical, size, direction, 0);
	if (dma_mapping_error(audio_dev, mapped)) {
		ret = -EIO;
		goto unlock;
	}
	if (mapped > U32_MAX || size - 1 > U32_MAX - mapped) {
		dma_unmap_resource(audio_dev, mapped, size, direction, 0);
		ret = -ERANGE;
		goto unlock;
	}
	*address = mapped | audio_sid;
unlock:
	mutex_unlock(&audio_dma_lock);
	return ret;
}
EXPORT_SYMBOL(msm_audio_ion_dma_map);

u32 msm_audio_populate_upper_32_bits(dma_addr_t address)
{
	return upper_32_bits(address);
}
EXPORT_SYMBOL(msm_audio_populate_upper_32_bits);

static int msm_audio_ion_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct of_phandle_args spec;
	bool cma = of_device_is_compatible(dev->of_node, "qcom,msm-audio-ion-cma");
	u64 sid = 0, mask = U64_MAX;
	u32 version;
	int ret;

	if (!cma) {
		if (!of_property_read_bool(dev->of_node, "qcom,smmu-enabled"))
			return -EOPNOTSUPP;
		ret = of_property_read_u32(dev->of_node, "qcom,smmu-version", &version);
		if (ret)
			return ret;
		if (version != 2)
			return -EINVAL;
		if (!device_iommu_mapped(dev))
			return -EPROBE_DEFER;
		ret = of_parse_phandle_with_args(dev->of_node, "iommus",
						 "#iommu-cells", 0, &spec);
		if (ret)
			return ret;
		if (!spec.args_count) {
			of_node_put(spec.np);
			return -EINVAL;
		}
		of_property_read_u64(dev->of_node, "qcom,smmu-sid-mask", &mask);
		sid = spec.args[0] & mask;
		of_node_put(spec.np);
	}
	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret)
		return ret;
	mutex_lock(&audio_dma_lock);
	if (cma) {
		if (audio_cma_dev) {
			ret = -EBUSY;
			goto unlock;
		}
		audio_cma_dev = dev;
		audio_cma_ready = true;
	} else {
		if (audio_dev) {
			ret = -EBUSY;
			goto unlock;
		}
		audio_dev = dev;
		audio_sid = sid << 32;
		audio_ready = true;
	}
unlock:
	mutex_unlock(&audio_dma_lock);
	return ret;
}

static int msm_audio_ion_remove(struct platform_device *pdev)
{
	bool cma = of_device_is_compatible(pdev->dev.of_node, "qcom,msm-audio-ion-cma");

	mutex_lock(&audio_dma_lock);
	if (cma)
		audio_cma_ready = false;
	else
		audio_ready = false;
	mutex_unlock(&audio_dma_lock);
	wait_event(audio_dma_idle, cma ? !READ_ONCE(audio_cma_active) :
				       !READ_ONCE(audio_active));
	mutex_lock(&audio_dma_lock);
	if (cma)
		audio_cma_dev = NULL;
	else {
		audio_dev = NULL;
		audio_sid = 0;
	}
	mutex_unlock(&audio_dma_lock);
	return 0;
}

static const struct of_device_id msm_audio_ion_match[] = {
	{ .compatible = "qcom,msm-audio-ion" },
	{ .compatible = "qcom,msm-audio-ion-cma" },
	{ }
};
MODULE_DEVICE_TABLE(of, msm_audio_ion_match);

static struct platform_driver msm_audio_ion_driver = {
	.probe = msm_audio_ion_probe,
	.remove = msm_audio_ion_remove,
	.driver = {
		.name = "msm-audio-ion",
		.of_match_table = msm_audio_ion_match,
		.suppress_bind_attrs = true,
	},
};
module_platform_driver(msm_audio_ion_driver);
MODULE_DESCRIPTION("Renoir native DMA-BUF audio memory bridge");
MODULE_LICENSE("GPL v2");
MODULE_SOFTDEP("pre: renoir_system_heap");
