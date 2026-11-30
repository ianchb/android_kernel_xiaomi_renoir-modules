// SPDX-License-Identifier: GPL-2.0
/*
 * DMABUF CMA heap exporter
 *
 * Copyright (C) 2012, 2019, 2020 Linaro Ltd.
 * Author: <benjamin.gaignard@linaro.org> for ST-Ericsson.
 *
 * Also utilizing parts of Andrew Davis' SRAM heap:
 * Copyright (C) 2019 Texas Instruments Incorporated - http://www.ti.com/
 *	Andrew F. Davis <afd@ti.com>
 */
#include <linux/platform_device.h>
#include <linux/of_platform.h>
#include <linux/of_reserved_mem.h>
#include <linux/miscdevice.h>
#include <linux/log2.h>
#include <linux/file.h>
#include <linux/compat.h>
#include <linux/uaccess.h>
#include <linux/qtee_shmbridge.h>
#include <linux/renoir_secure_heap.h>
#include "ion-uapi.h"
#include <linux/dma-buf.h>
#include <linux/dma-heap.h>
#include <linux/dma-map-ops.h>
#include <linux/err.h>
#include <linux/highmem.h>
#include <linux/io.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/scatterlist.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>


static bool heaps_ready;

struct cma_heap {
	struct dma_heap *heap;
        struct device *dev;
        phys_addr_t base;
        size_t size;
        bool uncached;
        unsigned int id;
        const char *name;
	bool ready;
};

struct cma_heap_buffer {
	struct cma_heap *heap;
	struct list_head attachments;
	struct mutex lock;
	unsigned long len;
	struct page *cma_pages;
	struct page **pages;
	pgoff_t pagecount;
	int vmap_cnt;
	void *vaddr;
        void *dma_cpu;
        dma_addr_t dma_addr;
};

struct dma_heap_attachment {
	struct device *dev;
	struct sg_table table;
	struct list_head list;
	bool mapped;
};

static int cma_heap_attach(struct dma_buf *dmabuf,
			   struct dma_buf_attachment *attachment)
{
	struct cma_heap_buffer *buffer = dmabuf->priv;
	struct dma_heap_attachment *a;
	int ret;

	a = kzalloc(sizeof(*a), GFP_KERNEL);
	if (!a)
		return -ENOMEM;

	ret = sg_alloc_table_from_pages(&a->table, buffer->pages,
					buffer->pagecount, 0,
					buffer->pagecount << PAGE_SHIFT,
					GFP_KERNEL);
	if (ret) {
		kfree(a);
		return ret;
	}

	a->dev = attachment->dev;
	INIT_LIST_HEAD(&a->list);
	a->mapped = false;

	attachment->priv = a;

	mutex_lock(&buffer->lock);
	list_add(&a->list, &buffer->attachments);
	mutex_unlock(&buffer->lock);

	return 0;
}

static void cma_heap_detach(struct dma_buf *dmabuf,
			    struct dma_buf_attachment *attachment)
{
	struct cma_heap_buffer *buffer = dmabuf->priv;
	struct dma_heap_attachment *a = attachment->priv;

	mutex_lock(&buffer->lock);
	list_del(&a->list);
	mutex_unlock(&buffer->lock);

	sg_free_table(&a->table);
	kfree(a);
}

static struct sg_table *cma_heap_map_dma_buf(struct dma_buf_attachment *attachment,
					     enum dma_data_direction direction)
{
	struct dma_heap_attachment *a = attachment->priv;
	struct sg_table *table = &a->table;
	int attrs = attachment->dma_map_attrs;
	int ret;

	ret = dma_map_sgtable(attachment->dev, table, direction, attrs);
	if (ret)
		return ERR_PTR(-ENOMEM);
	a->mapped = true;
	return table;
}

static void cma_heap_unmap_dma_buf(struct dma_buf_attachment *attachment,
				   struct sg_table *table,
				   enum dma_data_direction direction)
{
	struct dma_heap_attachment *a = attachment->priv;
	int attrs = attachment->dma_map_attrs;

	a->mapped = false;
	dma_unmap_sgtable(attachment->dev, table, direction, attrs);
}

static int cma_heap_dma_buf_begin_cpu_access(struct dma_buf *dmabuf,
					     enum dma_data_direction direction)
{
	struct cma_heap_buffer *buffer = dmabuf->priv;
	struct dma_heap_attachment *a;

	mutex_lock(&buffer->lock);

	if (buffer->vmap_cnt && !buffer->heap->uncached)
		invalidate_kernel_vmap_range(buffer->vaddr, buffer->len);

	list_for_each_entry(a, &buffer->attachments, list) {
		if (!a->mapped)
			continue;
		dma_sync_sgtable_for_cpu(a->dev, &a->table, direction);
	}
	mutex_unlock(&buffer->lock);

	return 0;
}

static int cma_heap_dma_buf_end_cpu_access(struct dma_buf *dmabuf,
					   enum dma_data_direction direction)
{
	struct cma_heap_buffer *buffer = dmabuf->priv;
	struct dma_heap_attachment *a;

	mutex_lock(&buffer->lock);

	if (buffer->vmap_cnt && !buffer->heap->uncached)
		flush_kernel_vmap_range(buffer->vaddr, buffer->len);

	list_for_each_entry(a, &buffer->attachments, list) {
		if (!a->mapped)
			continue;
		dma_sync_sgtable_for_device(a->dev, &a->table, direction);
	}
	mutex_unlock(&buffer->lock);

	return 0;
}

static vm_fault_t cma_heap_vm_fault(struct vm_fault *vmf)
{
	struct vm_area_struct *vma = vmf->vma;
	struct cma_heap_buffer *buffer = vma->vm_private_data;

	if (vmf->pgoff >= buffer->pagecount)
		return VM_FAULT_SIGBUS;

	vmf->page = buffer->pages[vmf->pgoff];
	get_page(vmf->page);

	return 0;
}

static const struct vm_operations_struct dma_heap_vm_ops = {
	.fault = cma_heap_vm_fault,
};

static int cma_heap_mmap(struct dma_buf *dmabuf, struct vm_area_struct *vma)
{
	struct cma_heap_buffer *buffer = dmabuf->priv;

	if ((vma->vm_flags & (VM_SHARED | VM_MAYSHARE)) == 0)
		return -EINVAL;

        if (buffer->heap->uncached)
                return dma_mmap_attrs(buffer->heap->dev, vma, buffer->dma_cpu,
                                      buffer->dma_addr, buffer->len,
                                      DMA_ATTR_FORCE_CONTIGUOUS | DMA_ATTR_WRITE_COMBINE);
	vma->vm_ops = &dma_heap_vm_ops;
	vma->vm_private_data = buffer;

	return 0;
}

static void *cma_heap_do_vmap(struct cma_heap_buffer *buffer)
{
	void *vaddr;

        if (buffer->heap->uncached)
                return buffer->dma_cpu;
	vaddr = vmap(buffer->pages, buffer->pagecount, VM_MAP, PAGE_KERNEL);
	if (!vaddr)
		return ERR_PTR(-ENOMEM);

	return vaddr;
}

static int cma_heap_vmap(struct dma_buf *dmabuf, struct dma_buf_map *map)
{
	struct cma_heap_buffer *buffer = dmabuf->priv;
	void *vaddr;
	int ret = 0;

	mutex_lock(&buffer->lock);
	if (buffer->vmap_cnt) {
		buffer->vmap_cnt++;
		dma_buf_map_set_vaddr(map, buffer->vaddr);
		goto out;
	}

	vaddr = cma_heap_do_vmap(buffer);
	if (IS_ERR(vaddr)) {
		ret = PTR_ERR(vaddr);
		goto out;
	}
	buffer->vaddr = vaddr;
	buffer->vmap_cnt++;
	dma_buf_map_set_vaddr(map, buffer->vaddr);
out:
	mutex_unlock(&buffer->lock);

	return ret;
}

static void cma_heap_vunmap(struct dma_buf *dmabuf, struct dma_buf_map *map)
{
	struct cma_heap_buffer *buffer = dmabuf->priv;

	mutex_lock(&buffer->lock);
	if (!--buffer->vmap_cnt) {
                if (!buffer->heap->uncached)
		        vunmap(buffer->vaddr);
		buffer->vaddr = NULL;
	}
	mutex_unlock(&buffer->lock);
	dma_buf_map_clear(map);
}

static void cma_heap_dma_buf_release(struct dma_buf *dmabuf)
{
	struct cma_heap_buffer *buffer = dmabuf->priv;
	struct cma_heap *cma_heap = buffer->heap;

	if (buffer->vmap_cnt > 0) {
		WARN(1, "%s: buffer still mapped in the kernel\n", __func__);
                if (!buffer->heap->uncached)
		        vunmap(buffer->vaddr);
		buffer->vaddr = NULL;
	}

	/* free page list */
	kfree(buffer->pages);
	/* release memory */
        if (cma_heap->uncached)
                dma_free_attrs(cma_heap->dev, buffer->len, buffer->dma_cpu,
                               buffer->dma_addr, DMA_ATTR_FORCE_CONTIGUOUS | DMA_ATTR_WRITE_COMBINE);
        else
                dma_free_pages(cma_heap->dev, buffer->len, buffer->cma_pages,
                               buffer->dma_addr, DMA_BIDIRECTIONAL);
	kfree(buffer);
}

static const struct dma_buf_ops cma_heap_buf_ops = {
	.attach = cma_heap_attach,
	.detach = cma_heap_detach,
	.map_dma_buf = cma_heap_map_dma_buf,
	.unmap_dma_buf = cma_heap_unmap_dma_buf,
	.begin_cpu_access = cma_heap_dma_buf_begin_cpu_access,
	.end_cpu_access = cma_heap_dma_buf_end_cpu_access,
	.mmap = cma_heap_mmap,
	.vmap = cma_heap_vmap,
	.vunmap = cma_heap_vunmap,
	.release = cma_heap_dma_buf_release,
};

static struct dma_buf *cma_heap_allocate(struct dma_heap *heap,
					 unsigned long len,
					 unsigned long fd_flags,
					 unsigned long heap_flags)
{
	struct cma_heap *cma_heap = dma_heap_get_drvdata(heap);
	struct cma_heap_buffer *buffer;
	DEFINE_DMA_BUF_EXPORT_INFO(exp_info);
	size_t size = PAGE_ALIGN(len);
	pgoff_t pagecount = size >> PAGE_SHIFT;
        struct sg_table table;
	struct page *cma_pages;
	struct dma_buf *dmabuf;
	int ret = -ENOMEM;
	pgoff_t pg;

	if (!smp_load_acquire(&heaps_ready) || !cma_heap->ready)
		return ERR_PTR(-EAGAIN);

	buffer = kzalloc(sizeof(*buffer), GFP_KERNEL);
	if (!buffer)
		return ERR_PTR(-ENOMEM);

	INIT_LIST_HEAD(&buffer->attachments);
	mutex_init(&buffer->lock);
	buffer->len = size;

        if (!len || heap_flags || size < len || size > cma_heap->size) {
                ret = -EINVAL;
                goto free_buffer;
        }
        if (cma_heap->uncached) {
                buffer->dma_cpu = dma_alloc_attrs(cma_heap->dev, size, &buffer->dma_addr,
                                                  GFP_KERNEL, DMA_ATTR_FORCE_CONTIGUOUS | DMA_ATTR_WRITE_COMBINE);
                if (!buffer->dma_cpu)
                        goto free_buffer;
                ret = dma_get_sgtable_attrs(cma_heap->dev, &table, buffer->dma_cpu,
                                           buffer->dma_addr, size,
                                           DMA_ATTR_FORCE_CONTIGUOUS | DMA_ATTR_WRITE_COMBINE);
                if (ret) {
                        dma_free_attrs(cma_heap->dev, size, buffer->dma_cpu, buffer->dma_addr,
                                       DMA_ATTR_FORCE_CONTIGUOUS | DMA_ATTR_WRITE_COMBINE);
                        goto free_buffer;
                }
                cma_pages = sg_page(table.sgl);
                ret = table.orig_nents == 1 ? 0 : -EINVAL;
                sg_free_table(&table);
                if (ret)
                        goto free_cma;
                memset(buffer->dma_cpu, 0, size);
        } else {
                cma_pages = dma_alloc_pages(cma_heap->dev, size, &buffer->dma_addr,
                                           DMA_BIDIRECTIONAL, GFP_KERNEL);
                if (!cma_pages)
                        goto free_buffer;
        }
        /* DMA allocation must stay in this legacy heap's registered region. */
        if (page_to_phys(cma_pages) < cma_heap->base ||
            page_to_phys(cma_pages) - cma_heap->base > cma_heap->size - size) {
                ret = -ERANGE;
                goto free_cma;
        }

	if (!cma_heap->uncached) {
		dma_sync_single_for_cpu(cma_heap->dev, buffer->dma_addr, size, DMA_BIDIRECTIONAL);
		for (pg = 0; pg < pagecount; pg++)
			clear_highpage(cma_pages + pg);
		dma_sync_single_for_device(cma_heap->dev, buffer->dma_addr, size, DMA_BIDIRECTIONAL);
	}

	buffer->pages = kmalloc_array(pagecount, sizeof(*buffer->pages), GFP_KERNEL);
	if (!buffer->pages) {
		ret = -ENOMEM;
		goto free_cma;
	}

	for (pg = 0; pg < pagecount; pg++)
		buffer->pages[pg] = &cma_pages[pg];

	buffer->cma_pages = cma_pages;
	buffer->heap = cma_heap;
	buffer->pagecount = pagecount;

	/* create the dmabuf */
	exp_info.exp_name = dma_heap_get_name(heap);
	exp_info.ops = &cma_heap_buf_ops;
	exp_info.size = buffer->len;
	exp_info.flags = fd_flags;
	exp_info.priv = buffer;
	dmabuf = dma_buf_export(&exp_info);
	if (IS_ERR(dmabuf)) {
		ret = PTR_ERR(dmabuf);
		goto free_pages;
	}
	return dmabuf;

free_pages:
	kfree(buffer->pages);
free_cma:
        if (cma_heap->uncached)
                dma_free_attrs(cma_heap->dev, size, buffer->dma_cpu, buffer->dma_addr,
                               DMA_ATTR_FORCE_CONTIGUOUS | DMA_ATTR_WRITE_COMBINE);
        else
                dma_free_pages(cma_heap->dev, size, cma_pages, buffer->dma_addr, DMA_BIDIRECTIONAL);
free_buffer:
	kfree(buffer);

	return ERR_PTR(ret);
}

static const struct dma_heap_ops cma_heap_ops = {
	.allocate = cma_heap_allocate,
};


/* Only HLOS-accessible contiguous heaps needed by Recovery are exposed here.
 * Protected heaps require a separate ownership/permission implementation. */
static const struct { unsigned int id; const char *legacy_name; const char *name; const char *uncached_name; } heap_names[] = {
        {1, "qsecom_ta", "qseecom-ta", "qseecom-ta-uncached"},
        {6, "user_contig", "user-contig", "user-contig-uncached"},
        {7, "qsecom", "qseecom", "qseecom-uncached"},
        {5, "audio_ml", "audio-ml", "audio-ml-uncached"},
};
static struct cma_heap heaps[ARRAY_SIZE(heap_names) * 2];
static struct platform_device *heap_devices[ARRAY_SIZE(heap_names)];

static bool ion_cma_ready(unsigned int index)
{
	return heaps[index * 2].ready && heaps[index * 2 + 1].ready;
}

static int ion_query_heap_data(struct ion_heap_data *info)
{
	unsigned int id, i, count = 0;

	/* The 5.4 priority list exposes higher heap IDs first. */
	for (id = 26; id-- > 0;) {
		if (id == 25 || id == 0) {
			strscpy(info[count].name, id ? "system" : "ion_system_heap",
				sizeof(info[count].name));
			info[count].heap_id = id;
			info[count++].type = id ? ION_HEAP_TYPE_MSM_SYSTEM : ION_HEAP_TYPE_SYSTEM;
			continue;
		}
		if ((id == 10 || id == 11 || id == 15) && renoir_secure_heap_ready(id)) {
			strscpy(info[count].name, id == 10 ? "system_secure" :
				id == 11 ? "secure_display" : "secure_carveout",
				sizeof(info[count].name));
			info[count].heap_id = id;
			info[count++].type = id == 10 ? ION_HEAP_TYPE_SYSTEM_SECURE :
				id == 11 ? ION_HEAP_TYPE_HYP_CMA : ION_HEAP_TYPE_SECURE_CARVEOUT;
			continue;
		}
		for (i = 0; i < ARRAY_SIZE(heap_names); i++) {
			if (id != heap_names[i].id || !ion_cma_ready(i))
				continue;
			strscpy(info[count].name, heap_names[i].legacy_name,
				 sizeof(info[count].name));
			info[count].heap_id = id;
			info[count++].type = ION_HEAP_TYPE_DMA;
		}
	}
	return count;
}

static struct dma_buf *ion_alloc_legacy(struct ion_allocation_data *data)
{
	struct dma_heap *heap;
	struct dma_buf *dmabuf = ERR_PTR(-ENODEV);
	unsigned int id, i;
	const char *name;
	char cached_name[64];

	for (id = 32; id-- > 0;) {
		if (!(data->heap_id_mask & BIT(id)))
			continue;
		if (id == 10 || id == 11 || id == 15) {
			dmabuf = renoir_secure_alloc(id, data->len, data->flags);
			if (!IS_ERR(dmabuf))
				return dmabuf;
			continue;
		}
		/* A protected request must never fall back to an HLOS exporter. */
		if (data->flags & (ION_FLAGS_CP_MASK | ION_FLAG_SECURE))
			continue;
		name = NULL;
		if (id == 0 || id == 25)
			name = data->flags & ION_FLAG_CACHED ? "system" : "system-uncached";
		for (i = 0; i < ARRAY_SIZE(heap_names); i++) {
			if (id != heap_names[i].id || !ion_cma_ready(i))
				continue;
			snprintf(cached_name, sizeof(cached_name), "%s%s", heap_names[i].name,
				 data->flags & ION_FLAG_CACHED ? "" : "-uncached");
			name = cached_name;
		}
		if (!name)
			continue;
		heap = dma_heap_find(name);
		if (!heap && (id == 0 || id == 25) && (data->flags & ION_FLAG_CACHED))
			heap = dma_heap_find("qcom,system");
		if (!heap) {
			dmabuf = ERR_PTR(-ENODEV);
			continue;
		}
		dmabuf = dma_heap_buffer_alloc(heap, data->len, O_RDWR | O_CLOEXEC,
			(id == 0 || id == 25) ? data->flags & ION_FLAG_POOL_FORCE_ALLOC : 0);
		dma_heap_put(heap);
		if (!IS_ERR(dmabuf))
			return dmabuf;
	}
	return dmabuf;
}

int renoir_ion_ensure_bridge(struct dma_buf *dmabuf)
{
        struct cma_heap_buffer *buffer;
        int ret;

        if (!qtee_shmbridge_is_enabled())
                return 0;
        if (dmabuf->ops != &cma_heap_buf_ops)
                return -EOPNOTSUPP;
        buffer = dmabuf->priv;
        ret = qtee_shmbridge_query(buffer->heap->base);
        return ret == -EEXIST ? 0 : ret ?: -ENODEV;
}
EXPORT_SYMBOL_GPL(renoir_ion_ensure_bridge);

static long ion_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
        void __user *ptr = (void __user *)arg;
        struct ion_allocation_data data;
        struct ion_heap_query query;
        struct ion_heap_data info[ARRAY_SIZE(heap_names) + 5] = {};
        struct dma_buf *dmabuf;
        int fd, count;

        if (cmd == ION_IOC_ABI_VERSION) {
                __u32 version = 2;

                return copy_to_user(ptr, &version, sizeof(version)) ? -EFAULT : 0;
        }
        if (cmd == ION_IOC_HEAP_QUERY) {
                if (copy_from_user(&query, ptr, sizeof(query)))
                        return -EFAULT;
                if (query.reserved0 || query.reserved1 || query.reserved2)
                        return -EINVAL;
                count = ion_query_heap_data(info);
                if (query.heaps) {
                        if (!query.cnt)
                                return -EINVAL;
                        count = min_t(size_t, query.cnt, count);
                        if (copy_to_user(u64_to_user_ptr(query.heaps), info,
                                         count * sizeof(info[0])))
                                return -EFAULT;
                }
                query.cnt = count;
                return copy_to_user(ptr, &query, sizeof(query)) ? -EFAULT : 0;
        }
        if (cmd != ION_IOC_ALLOC)
                return -ENOTTY;
        if (copy_from_user(&data, ptr, sizeof(data)))
                return -EFAULT;
        if (!data.len || data.len > ULONG_MAX - PAGE_SIZE || data.unused ||
            (data.flags & ~(ION_FLAG_CACHED | ION_FLAGS_CP_MASK | ION_FLAG_SECURE |
                           ION_FLAG_POOL_FORCE_ALLOC | ION_FLAG_ALLOW_NON_CONTIG)))
                return -EINVAL;
        fd = get_unused_fd_flags(O_CLOEXEC);
        if (fd < 0)
                return fd;
        dmabuf = ion_alloc_legacy(&data);
        if (IS_ERR(dmabuf)) {
                put_unused_fd(fd);
                return PTR_ERR(dmabuf);
        }
        data.fd = fd;
        if (copy_to_user(ptr, &data, sizeof(data))) {
                dma_buf_put(dmabuf);
                put_unused_fd(fd);
                return -EFAULT;
        }
        fd_install(fd, dmabuf->file);
        return 0;
}
static const struct file_operations ion_fops = {
        .owner = THIS_MODULE, .unlocked_ioctl = ion_ioctl, .compat_ioctl = compat_ptr_ioctl,
};
static struct miscdevice ion_device = {
        .minor = MISC_DYNAMIC_MINOR, .name = "ion", .fops = &ion_fops,
};

static int ion_prepare_cma(struct platform_device *pdev, struct device_node *child,
			   unsigned int i)
{
	struct device_node *mem;
	struct reserved_mem *region;
	struct platform_device *device;
	unsigned int variant;
	int ret;

	if (heap_devices[i])
		return 0;
	mem = of_parse_phandle(child, "memory-region", 0);
	region = mem ? of_reserved_mem_lookup(mem) : NULL;
	of_node_put(mem);
	if (!region || !region->size)
		return -EINVAL;
	device = of_platform_device_create(child, NULL, &pdev->dev);
	if (!device)
		return -ENOMEM;
	ret = dma_set_mask_and_coherent(&device->dev, DMA_BIT_MASK(32));
	if (!ret)
		ret = of_reserved_mem_device_init_by_idx(&device->dev, child, 0);
	if (ret) {
		platform_device_unregister(device);
		return ret;
	}
	heap_devices[i] = device;
	for (variant = 0; variant < 2; variant++) {
		struct cma_heap *heap = &heaps[i * 2 + variant];

		heap->dev = &device->dev;
		heap->base = region->base;
		heap->size = region->size;
		heap->id = heap_names[i].id;
		heap->uncached = variant;
		heap->name = variant ? heap_names[i].uncached_name : heap_names[i].name;
	}
	return 0;
}

static int renoir_ion_probe(struct platform_device *pdev)
{
	struct device_node *child;
	struct dma_heap_export_info info = {};
	u32 id;
	unsigned int found = 0, i;
	bool published = false;
	int ret;

	/* This provider is resident: heap FDs cannot pin/unregister an ACK heap.
	 * Retain published heaps on failure and finish them on a deferred retry.
	 * Allocations stay gated until the whole set and legacy node are ready.
	 */
	for (i = 0; i < ARRAY_SIZE(heaps); i++)
		published |= !!heaps[i].heap;
	for_each_available_child_of_node(pdev->dev.of_node, child) {
		if (of_property_read_u32(child, "reg", &id))
			continue;
		/* Shima DT stores a heap mask; ION UAPI queries return its bit index. */
		if (!is_power_of_2(id)) {
			ret = -EINVAL;
			goto put_node;
		}
		id = __ffs(id);
		for (i = 0; i < ARRAY_SIZE(heap_names); i++)
			if (id == heap_names[i].id)
				break;
		if (i == ARRAY_SIZE(heap_names))
			continue;
		if (found & BIT(i)) {
			ret = -EINVAL;
			goto put_node;
		}
		found |= BIT(i);
		ret = ion_prepare_cma(pdev, child, i);
		if (ret) {
			if (heap_names[i].id != 5)
				goto put_node;
			dev_warn(&pdev->dev, "optional audio heap unavailable: %d\n", ret);
		}
	}
	/* QSEECom's three existing CMA providers remain the mandatory set. */
	if ((found & 7) != 7) {
		ret = -ENODEV;
		goto fail;
	}
	for (i = 0; i < ARRAY_SIZE(heaps); i++) {
		struct dma_heap *heap;

		if (!heaps[i].dev || heaps[i].heap)
			continue;
		info.name = heaps[i].name;
		info.ops = &cma_heap_ops;
		info.priv = &heaps[i];
		heap = dma_heap_add(&info);
		if (IS_ERR(heap)) {
			ret = PTR_ERR(heap);
			dev_err(&pdev->dev, "heap %s unavailable: %d\n", info.name, ret);
			if (heaps[i].id == 5)
				continue;
			goto fail;
		}
		heaps[i].heap = heap;
		published = true;
	}
	for (i = 0; i < ARRAY_SIZE(heap_names); i++) {
		bool ready = heaps[i * 2].heap && heaps[i * 2 + 1].heap;

		heaps[i * 2].ready = ready;
		heaps[i * 2 + 1].ready = ready;
	}
	ret = misc_register(&ion_device);
	if (ret)
		goto fail;
	smp_store_release(&heaps_ready, true);
	dev_info(&pdev->dev, "DMA-BUF CMA heaps and legacy allocation dispatch ready\n");
	return 0;
put_node:
	of_node_put(child);
fail:
	if (published) {
		dev_err(&pdev->dev, "heap set incomplete, allocations disabled: %d\n", ret);
		return -EPROBE_DEFER;
	}
	for (i = 0; i < ARRAY_SIZE(heap_devices); i++) {
		if (heap_devices[i]) {
			of_reserved_mem_device_release(&heap_devices[i]->dev);
			platform_device_unregister(heap_devices[i]);
			heap_devices[i] = NULL;
		}
	}
	memset(heaps, 0, sizeof(heaps));
	return ret;
}
static const struct of_device_id renoir_ion_match[] = {
        { .compatible = "qcom,msm-ion" }, {},
};
static struct platform_driver renoir_ion_driver = {
        .probe = renoir_ion_probe,
        .driver = { .name = "renoir-dma-heaps", .of_match_table = renoir_ion_match,
                    .suppress_bind_attrs = true },
};
static int __init renoir_ion_init(void)
{
        return platform_driver_register(&renoir_ion_driver);
}
module_init(renoir_ion_init);
MODULE_DEVICE_TABLE(of, renoir_ion_match);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Shima DMA-BUF heaps with legacy ION allocation dispatch");
