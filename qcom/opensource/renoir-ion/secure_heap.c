// SPDX-License-Identifier: GPL-2.0-only
/* Legacy Shima secure ownership with a DMA-BUF exporter and vendor SCM API. */
#include <linux/dma-buf.h>
#include <linux/dma-mapping.h>
#include <linux/genalloc.h>
#include <linux/file.h>
#include <linux/io.h>
#include <linux/of_address.h>
#include <linux/vmalloc.h>
#include <linux/highmem.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/qtee_shmbridge.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/of_reserved_mem.h>
#include <linux/platform_device.h>
#include <linux/qcom_scm_renoir.h>
#include <linux/renoir_secure_heap.h>
#include <linux/scatterlist.h>
#include <linux/slab.h>

#define SECURE_FLAG BIT(31)
#define CP_MASK 0x6ffe8000U
#define ALLOW_NONCONTIG BIT(28)
#define FORCE_ALLOC BIT(16)
#define MAX_OWNERS 16
#define HLOS 3
#define CP_PIXEL 10
#define CP_SEC_DISPLAY 17
#define CP_CAMERA_PREVIEW 29
#define CP_CDSP 42
#define SECURE_PERM_READ BIT(0)
#define SECURE_PERM_WRITE BIT(1)
#define SECURE_PERM_EXEC BIT(2)

struct secure_provider {
	unsigned int id;
	struct device *dev;
	struct gen_pool *pool;
	phys_addr_t base;
	size_t size;
	bool ready;
};
static struct secure_provider providers[] = {{.id = 10}, {.id = 11}, {.id = 15}};

static DEFINE_MUTEX(secure_bridge_lock);

struct secure_buffer {
	u64 bridge_handle;
	bool bridge_registered;
	struct sg_table table;
	struct page **pages;
	unsigned int npages;
	size_t size;
	struct secure_provider *provider;
	dma_addr_t cma_dma;
	unsigned long carveout;
	u32 owners[MAX_OWNERS];
	u32 perms[MAX_OWNERS];
	unsigned int owner_count;
};

static bool camera_preview_ro;

struct secure_attachment {
	struct sg_table table;
	bool mapped;
};

/* Explicit VMIDs are required: several Shima owners exceed a 32-bit mask. */
static int secure_owners(u32 flags, u32 *owners, unsigned int *count)
{
	static const struct { u32 flag, vmid; } map[] = {
		{BIT(17), 8}, {BIT(18), 9}, {BIT(19), 10}, {BIT(20), 11},
		{BIT(21), 13}, {BIT(22), HLOS}, {BIT(23), 26}, {BIT(24), 34},
		{BIT(25), 17}, {BIT(26), 18}, {BIT(27), 29}, {BIT(29), 42},
		{BIT(30), 36},
	};
	unsigned int i;

	*count = 0;
	if (flags & ~(SECURE_FLAG | CP_MASK | ALLOW_NONCONTIG | FORCE_ALLOC))
		return -EINVAL;
	/* Trusted VM buffers need a Gunyah/MEM_BUF provider. */
	if (flags & BIT(15))
		return -EOPNOTSUPP;
	for (i = 0; i < ARRAY_SIZE(map); i++)
		if (flags & map[i].flag)
			owners[(*count)++] = map[i].vmid;
	return *count ? 0 : -EINVAL;
}

static int secure_assign(phys_addr_t address, size_t size, const u32 *source,
		unsigned int source_count, const u32 *dest, unsigned int dest_count)
{
	struct qcom_scm_vmperm perms[MAX_OWNERS];
	unsigned int i;

	if (!dest_count || dest_count > ARRAY_SIZE(perms))
		return -EINVAL;
	for (i = 0; i < dest_count; i++) {
		perms[i].vmid = dest[i];
		/* Match 5.4: HLOS needs execute; protected clients get read/write. */
		perms[i].perm = dest[i] == HLOS ? QCOM_SCM_PERM_RWX :
			QCOM_SCM_PERM_READ | QCOM_SCM_PERM_WRITE;
	}
	return qcom_scm_assign_mem_vmids(address, size, source, source_count,
					perms, dest_count);
}

static u32 secure_owner_perms(u32 vmid)
{
	if (vmid == CP_SEC_DISPLAY || (vmid == CP_CAMERA_PREVIEW && camera_preview_ro))
		return SECURE_PERM_READ;
	if (vmid == CP_CDSP)
		return SECURE_PERM_READ | SECURE_PERM_WRITE | SECURE_PERM_EXEC;
	return SECURE_PERM_READ | SECURE_PERM_WRITE;
}

static int secure_assign_buffer(phys_addr_t address, size_t size,
		const u32 *source, unsigned int source_count,
		const struct secure_buffer *buffer)
{
	struct qcom_scm_vmperm perms[MAX_OWNERS];
	unsigned int i;

	if (!buffer->owner_count || buffer->owner_count > ARRAY_SIZE(perms))
		return -EINVAL;
	for (i = 0; i < buffer->owner_count; i++) {
		perms[i].vmid = buffer->owners[i];
		perms[i].perm = buffer->perms[i];
	}
	return qcom_scm_assign_mem_vmids(address, size, source, source_count,
					perms, buffer->owner_count);
}

static bool secure_has_owner(const struct secure_buffer *buffer, u32 vmid)
{
	unsigned int i;

	for (i = 0; i < buffer->owner_count; i++)
		if (buffer->owners[i] == vmid)
			return true;
	return false;
}

static const struct dma_buf_ops secure_ops;

int renoir_buffer_secure_access(struct dma_buf *dmabuf, bool secure, u32 vmid)
{
	struct secure_buffer *buffer;

	if (dmabuf->ops != &secure_ops)
		return secure ? -EPERM : 0;
	buffer = dmabuf->priv;
	if (!secure)
		return secure_has_owner(buffer, HLOS) ? 0 : -EPERM;
	return secure_has_owner(buffer, vmid) && !secure_has_owner(buffer, HLOS) ?
		0 : -EPERM;
}
EXPORT_SYMBOL_GPL(renoir_buffer_secure_access);

/* Shared-memory bridges must use the same owners as the SCM assignment. */
int renoir_secure_buffer_vmperms(struct dma_buf *dmabuf, u32 *owners,
				u32 *perms, unsigned int capacity)
{
	struct secure_buffer *buffer;

	if (dmabuf->ops != &secure_ops)
		return -EOPNOTSUPP;
	buffer = dmabuf->priv;
	if (buffer->owner_count > capacity)
		return -E2BIG;
	memcpy(owners, buffer->owners, buffer->owner_count * sizeof(*owners));
	memcpy(perms, buffer->perms, buffer->owner_count * sizeof(*perms));
	return buffer->owner_count;
}
EXPORT_SYMBOL_GPL(renoir_secure_buffer_vmperms);

int renoir_secure_buffer_bridge(struct dma_buf *dmabuf, struct sg_table *sgt)
{
	struct secure_buffer *buffer;
	phys_addr_t phys;
	int ret = 0;

	if (dmabuf->ops != &secure_ops)
		return -EOPNOTSUPP;

	buffer = dmabuf->priv;
	/* Only bridge a complete, physically contiguous protected allocation. */
	if (buffer->table.orig_nents != 1 || sgt->orig_nents != 1 ||
	    (buffer->owner_count == 1 && buffer->owners[0] == HLOS))
		return 0;

	phys = sg_phys(buffer->table.sgl);
	mutex_lock(&secure_bridge_lock);
	if (!buffer->bridge_registered && !qtee_shmbridge_query(phys)) {
		ret = qtee_shmbridge_register(phys, buffer->table.sgl->length,
					      buffer->owners, buffer->perms,
					      buffer->owner_count, QCOM_SCM_PERM_RW,
					      &buffer->bridge_handle);
		if (!ret)
			buffer->bridge_registered = true;
		else if (ret == -EEXIST)
			ret = 0;
	}
	mutex_unlock(&secure_bridge_lock);
	return ret;
}
EXPORT_SYMBOL_GPL(renoir_secure_buffer_bridge);

/* Route using exporter-owned metadata, never private DMA-BUF layouts. */
int renoir_buffer_display_domain(struct dma_buf *dmabuf)
{
	struct secure_buffer *buffer;

	if (dmabuf->ops != &secure_ops)
		return RENOIR_BUFFER_UNPROTECTED;
	buffer = dmabuf->priv;
	if (secure_has_owner(buffer, HLOS))
		return -EPERM;
	if (secure_has_owner(buffer, 17) || secure_has_owner(buffer, 29))
		return RENOIR_BUFFER_SECURE_PHYS;
	if (secure_has_owner(buffer, CP_PIXEL))
		return RENOIR_BUFFER_SECURE_PIXEL;
	return -EPERM;
}
EXPORT_SYMBOL_GPL(renoir_buffer_display_domain);

static int secure_attach(struct dma_buf *dmabuf, struct dma_buf_attachment *attach)
{
	struct secure_buffer *buffer = dmabuf->priv;
	struct secure_attachment *a;
	struct scatterlist *src, *dst;
	unsigned int i;
	int ret;

	a = kzalloc(sizeof(*a), GFP_KERNEL);
	if (!a)
		return -ENOMEM;
	ret = sg_alloc_table(&a->table, buffer->table.orig_nents, GFP_KERNEL);
	if (ret) {
		kfree(a);
		return ret;
	}
	dst = a->table.sgl;
	for_each_sgtable_sg(&buffer->table, src, i) {
		sg_set_page(dst, sg_page(src), src->length, src->offset);
		dst = sg_next(dst);
	}
	attach->priv = a;
	return 0;
}

static struct sg_table *secure_map(struct dma_buf_attachment *attach,
				 enum dma_data_direction direction)
{
	struct secure_attachment *a = attach->priv;
	int ret;

	if (a->mapped)
		return ERR_PTR(-EBUSY);
	ret = dma_map_sgtable(attach->dev, &a->table, direction,
			     attach->dma_map_attrs | DMA_ATTR_SKIP_CPU_SYNC);
	if (ret)
		return ERR_PTR(ret);
	a->mapped = true;
	return &a->table;
}

static void secure_unmap(struct dma_buf_attachment *attach, struct sg_table *table,
			 enum dma_data_direction direction)
{
	struct secure_attachment *a = attach->priv;

	dma_unmap_sgtable(attach->dev, table, direction,
			 attach->dma_map_attrs | DMA_ATTR_SKIP_CPU_SYNC);
	a->mapped = false;
}

static void secure_detach(struct dma_buf *dmabuf, struct dma_buf_attachment *attach)
{
	struct secure_attachment *a = attach->priv;

	/* DMA-BUF importers must unmap before detaching. */
	if (WARN_ON(a->mapped))
		return;
	sg_free_table(&a->table);
	kfree(a);
}

static int secure_cpu_access(struct dma_buf *buffer, enum dma_data_direction direction)
{
	/* Never create CPU aliases for this protected exporter. */
	return -EPERM;
}

static int secure_mmap(struct dma_buf *buffer, struct vm_area_struct *vma)
{
	return -EPERM;
}

static int secure_vmap(struct dma_buf *buffer, struct dma_buf_map *map)
{
	return -EPERM;
}

static void secure_free_storage(struct secure_buffer *buffer)
{
	unsigned int i;

	if (buffer->provider->id == 15) {
		gen_pool_free(buffer->provider->pool, buffer->carveout, buffer->size);
	} else if (buffer->provider->id == 11) {
		dma_free_pages(buffer->provider->dev, buffer->size, buffer->pages[0],
			       buffer->cma_dma, DMA_BIDIRECTIONAL);
	} else {
		for (i = 0; i < buffer->npages; i++)
			__free_page(buffer->pages[i]);
	}
	sg_free_table(&buffer->table);
	kvfree(buffer->pages);
	kfree(buffer);
}

static int secure_reclaim(struct secure_buffer *buffer, unsigned int count)
{
	u32 hlos = HLOS;
	struct scatterlist *sg;
	unsigned int i;
	int ret = 0;

	/* Static CDSP carveout ownership remains with firmware across frees. */
	if (buffer->provider->id == 15)
		return 0;
	for_each_sgtable_sg(&buffer->table, sg, i) {
		if (i >= count)
			break;
		if (secure_assign(sg_phys(sg), sg->length, buffer->owners,
				  buffer->owner_count, &hlos, 1))
			ret = -EIO;
	}
	return ret;
}

static void secure_release(struct dma_buf *dmabuf)
{
	struct secure_buffer *buffer = dmabuf->priv;

	if (buffer->bridge_registered &&
	    qtee_shmbridge_deregister(buffer->bridge_handle)) {
		pr_err("renoir secure heap: quarantined %zu bytes after bridge removal failure\n",
		       buffer->size);
		return;
	}

	if (secure_reclaim(buffer, buffer->table.orig_nents)) {
		/* Keep all backing pages allocated if firmware ownership is uncertain. */
		pr_err("renoir secure heap: quarantined %zu bytes after reclaim failure\n",
		       buffer->size);
		return;
	}
	secure_free_storage(buffer);
}

static const struct dma_buf_ops secure_ops = {
	.cache_sgt_mapping = true,
	.attach = secure_attach, .detach = secure_detach,
	.map_dma_buf = secure_map, .unmap_dma_buf = secure_unmap,
	.begin_cpu_access = secure_cpu_access, .end_cpu_access = secure_cpu_access,
	.mmap = secure_mmap, .vmap = secure_vmap, .release = secure_release,
};

bool renoir_secure_heap_ready(unsigned int id)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(providers); i++)
		if (providers[i].id == id)
			return smp_load_acquire(&providers[i].ready);
	return false;
}
EXPORT_SYMBOL_GPL(renoir_secure_heap_ready);

struct dma_buf *renoir_secure_alloc(unsigned int id, size_t size, u32 flags)
{
	struct secure_buffer *buffer;
	struct secure_provider *provider = NULL;
	struct dma_buf *dmabuf;
	struct scatterlist *sg;
	DEFINE_DMA_BUF_EXPORT_INFO(info);
	u32 hlos = HLOS;
	unsigned int i, assigned = 0;
	int ret;

	if (!size || size > SIZE_MAX - PAGE_SIZE ||
	    (PAGE_ALIGN(size) >> PAGE_SHIFT) > UINT_MAX)
		return ERR_PTR(-EINVAL);
	size = PAGE_ALIGN(size);
	for (i = 0; i < ARRAY_SIZE(providers); i++)
		if (providers[i].id == id && smp_load_acquire(&providers[i].ready))
			provider = &providers[i];
	if (!provider)
		return ERR_PTR(-ENODEV);
	buffer = kzalloc(sizeof(*buffer), GFP_KERNEL);
	if (!buffer)
		return ERR_PTR(-ENOMEM);
	buffer->provider = provider;
	buffer->size = size;
	buffer->npages = size >> PAGE_SHIFT;
	if (id == 15) {
		if ((flags & CP_MASK) != BIT(29) ||
		    (flags & ~(SECURE_FLAG | BIT(29) | ALLOW_NONCONTIG | FORCE_ALLOC | BIT(0)))) {
			ret = -EINVAL;
			goto free_buffer;
		}
		buffer->owners[0] = 42;
		buffer->owner_count = 1;
	} else {
		if (id == 10 && (hweight32(flags & CP_MASK) != 1 ||
		    !(flags & GENMASK(21, 17)))) {
			ret = -EINVAL;
			goto free_buffer;
		}
		/* 5.4 clears CACHED on protected CMA/carveout allocations. */
		flags &= ~BIT(0);
		ret = secure_owners(flags, buffer->owners, &buffer->owner_count);
		if (ret)
			goto free_buffer;
		for (i = 0; i < buffer->owner_count; i++)
			buffer->perms[i] = secure_owner_perms(buffer->owners[i]);
	}
	buffer->pages = kvmalloc_array(buffer->npages, sizeof(*buffer->pages), GFP_KERNEL);
	if (!buffer->pages) {
		ret = -ENOMEM;
		goto free_buffer;
	}
	if (id == 15) {
		buffer->carveout = gen_pool_alloc(provider->pool, size);
		if (!buffer->carveout) {
			ret = -ENOMEM;
			goto free_array;
		}
		for (i = 0; i < buffer->npages; i++)
			buffer->pages[i] = pfn_to_page((buffer->carveout >> PAGE_SHIFT) + i);
	} else if (id == 11) {
		struct page *page;

		if (size > provider->size) {
			ret = -ENOMEM;
			goto free_array;
		}
		page = dma_alloc_pages(provider->dev, size, &buffer->cma_dma,
						  DMA_BIDIRECTIONAL, GFP_KERNEL);

		if (!page) {
			ret = -ENOMEM;
			goto free_array;
		}
		if (page_to_phys(page) < provider->base ||
		    page_to_phys(page) - provider->base > provider->size - size) {
			dma_free_pages(provider->dev, size, page, buffer->cma_dma,
				       DMA_BIDIRECTIONAL);
			ret = -ERANGE;
			goto free_array;
		}
		for (i = 0; i < buffer->npages; i++)
			buffer->pages[i] = page + i;
	} else {
		for (i = 0; i < buffer->npages; i++) {
			buffer->pages[i] = alloc_page(GFP_HIGHUSER | __GFP_ZERO);
			if (!buffer->pages[i]) {
				while (i--)
					__free_page(buffer->pages[i]);
				ret = -ENOMEM;
				goto free_array;
			}
		}
	}
	ret = sg_alloc_table_from_pages(&buffer->table, buffer->pages,
					buffer->npages, 0, size, GFP_KERNEL);
	if (ret)
		goto free_storage;
	if (id != 15) {
		/* Clear and flush before transferring ownership out of HLOS. */
		if (id == 11)
			dma_sync_single_for_cpu(provider->dev, buffer->cma_dma,
						size, DMA_BIDIRECTIONAL);
		for (i = 0; i < buffer->npages; i++)
			clear_highpage(buffer->pages[i]);
		ret = dma_map_sgtable(provider->dev, &buffer->table, DMA_BIDIRECTIONAL, 0);
		if (ret)
			goto free_storage;
		dma_unmap_sgtable(provider->dev, &buffer->table, DMA_BIDIRECTIONAL, 0);
		for_each_sgtable_sg(&buffer->table, sg, i) {
			ret = secure_assign_buffer(sg_phys(sg), sg->length, &hlos, 1,
					   buffer);
			if (ret) {
				/* The failing SCM range may already have changed owner. */
				secure_reclaim(buffer, assigned);
				pr_err("renoir secure heap: quarantined allocation after assign failure: %d\n", ret);
				return ERR_PTR(ret);
			}
			assigned++;
		}
	}
	info.exp_name = id == 10 ? "secure-system" : id == 11 ? "secure-display" : "secure-cdsp";
	info.ops = &secure_ops;
	info.size = size;
	info.flags = O_RDWR | O_CLOEXEC;
	info.priv = buffer;
	dmabuf = dma_buf_export(&info);
	if (!IS_ERR(dmabuf))
		return dmabuf;
	ret = PTR_ERR(dmabuf);
	if (secure_reclaim(buffer, assigned)) {
		pr_err("renoir secure heap: quarantined failed allocation of %zu bytes\n", size);
		return ERR_PTR(ret);
	}
free_storage:
	secure_free_storage(buffer);
	return ERR_PTR(ret);
free_array:
	kvfree(buffer->pages);
free_buffer:
	kfree(buffer);
	return ERR_PTR(ret);
}
EXPORT_SYMBOL_GPL(renoir_secure_alloc);

static int secure_zero_carveout(phys_addr_t base, size_t size)
{
	struct page *pages[32];
	unsigned int count, i;
	void *mapping;

	if (!IS_ALIGNED(base, PAGE_SIZE) || !IS_ALIGNED(size, PAGE_SIZE))
		return -EINVAL;
	while (size) {
		count = min_t(size_t, size >> PAGE_SHIFT, ARRAY_SIZE(pages));
		for (i = 0; i < count; i++)
			pages[i] = pfn_to_page((base >> PAGE_SHIFT) + i);
		mapping = vmap(pages, count, VM_MAP, pgprot_writecombine(PAGE_KERNEL));
		if (!mapping)
			return -ENOMEM;
		memset(mapping, 0, count << PAGE_SHIFT);
		wmb();
		vunmap(mapping);
		base += count << PAGE_SHIFT;
		size -= count << PAGE_SHIFT;
	}
	return 0;
}

static int __init renoir_secure_init(void)
{
	struct device_node *secure_buffer_node;
	struct device_node *ion, *child, *mem;
	struct reserved_mem *rmem;
	struct resource region;
	struct platform_device *pdev;
	unsigned int i;
	u32 mask, hlos = HLOS, cdsp = 42;
	int ret;

	secure_buffer_node = of_find_compatible_node(NULL, NULL,
						     "qcom,secure-buffer");
	if (secure_buffer_node) {
		camera_preview_ro = of_property_read_bool(secure_buffer_node,
							  "qcom,vmid-cp-camera-preview-ro");
		of_node_put(secure_buffer_node);
	}

	ion = of_find_compatible_node(NULL, NULL, "qcom,msm-ion");
	if (!ion)
		return -ENODEV;
	for_each_available_child_of_node(ion, child) {
		if (of_property_read_u32(child, "reg", &mask) || !is_power_of_2(mask))
			continue;
		for (i = 0; i < ARRAY_SIZE(providers); i++)
			if (mask == BIT(providers[i].id))
				break;
		if (i == ARRAY_SIZE(providers))
			continue;
		if (providers[i].ready)
			continue;
		if (providers[i].id == 15) {
			struct device_node *part;
			u32 token;

			part = of_get_child_by_name(child, "cdsp");
			if (!part || of_property_read_u32(part, "token", &token) || token != BIT(29)) {
				of_node_put(part);
				continue;
			}
			mem = of_parse_phandle(part, "memory-region", 0);
			of_node_put(part);
		} else {
			mem = of_parse_phandle(child, "memory-region", 0);
		}
		rmem = mem ? of_reserved_mem_lookup(mem) : NULL;
		memset(&region, 0, sizeof(region));
		if (rmem && rmem->size) {
			region.start = rmem->base;
			region.end = rmem->base + rmem->size - 1;
		} else if (providers[i].id == 15 && mem) {
			ret = of_address_to_resource(mem, 0, &region);
			if (ret) {
				of_node_put(mem);
				continue;
			}
		}
		of_node_put(mem);
		if (providers[i].id != 10 && !region.end)
			continue;
		providers[i].base = region.start;
		providers[i].size = region.end ? resource_size(&region) : 0;
		pdev = of_platform_device_create(child, NULL, NULL);
		if (!pdev)
			continue;
		ret = dma_set_mask_and_coherent(&pdev->dev,
			DMA_BIT_MASK(providers[i].id == 10 ? 64 : 32));
		if (!ret && providers[i].id == 11)
			ret = of_reserved_mem_device_init_by_idx(&pdev->dev, child, 0);
		if (ret)
			goto drop_device;
		providers[i].dev = &pdev->dev;
		if (providers[i].id == 15) {
			providers[i].pool = gen_pool_create(PAGE_SHIFT, -1);
			if (!providers[i].pool) {
				ret = -ENOMEM;
				goto drop_device;
			}
			ret = gen_pool_add(providers[i].pool, region.start,
					   resource_size(&region), -1);
			if (!ret) {
				/* Match 5.4: clear the no-map carveout before assignment. */
				ret = secure_zero_carveout(region.start, resource_size(&region));
				if (!ret)
					ret = secure_assign(region.start, resource_size(&region),
							    &hlos, 1, &cdsp, 1);
			}
			if (ret) {
				gen_pool_destroy(providers[i].pool);
				providers[i].pool = NULL;
				goto drop_device;
			}
		}
		smp_store_release(&providers[i].ready, true);
		pr_info("renoir secure heap: ID %u ready\n", providers[i].id);
		continue;
drop_device:
		pr_warn("renoir secure heap: ID %u unavailable: %d\n", providers[i].id, ret);
		providers[i].dev = NULL;
		platform_device_unregister(pdev);
	}
	of_node_put(ion);
	return 0;
}
module_init(renoir_secure_init);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Renoir protected DMA-BUF heaps with explicit firmware ownership");
