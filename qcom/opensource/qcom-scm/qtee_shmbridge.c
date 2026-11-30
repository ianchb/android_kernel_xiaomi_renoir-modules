// SPDX-License-Identifier: GPL-2.0-only
/* Shima default QTEE shared buffer. Firmware registers one contiguous region. */
#include <linux/dma-mapping.h>
#include <linux/err.h>
#include <linux/genalloc.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/sizes.h>
#include <linux/of.h>
#include <linux/overflow.h>
#include <linux/platform_device.h>
#include <linux/qcom_scm.h>
#include <linux/qtee_shmbridge.h>

#include "qcom_scm.h"

struct shima_bridge {
	struct gen_pool *pool;
	struct device *dev;
	dma_addr_t addr;
	void *base;
	size_t size;
	u64 handle;
};

static struct shima_bridge bridge;
static DEFINE_SPINLOCK(bridge_lock);
static DEFINE_MUTEX(bridge_lifecycle_lock);
static DECLARE_WAIT_QUEUE_HEAD(bridge_wait);
static atomic_t bridge_users = ATOMIC_INIT(0);
static bool bridge_online;
static bool bridge_ready;

struct shima_registered_bridge {
        struct list_head list;
        phys_addr_t address;
        u64 handle;
};
static LIST_HEAD(extra_bridges);




bool qtee_shmbridge_is_ready(void)
{
	return smp_load_acquire(&bridge_ready);
}
EXPORT_SYMBOL_GPL(qtee_shmbridge_is_ready);

bool qtee_shmbridge_is_enabled(void)
{
	return smp_load_acquire(&bridge_online);
}
EXPORT_SYMBOL_GPL(qtee_shmbridge_is_enabled);

static void bridge_put(void)
{
	if (atomic_dec_and_test(&bridge_users))
		wake_up(&bridge_wait);
}

int qtee_shmbridge_allocate_shm(size_t size, struct qtee_shm *shm)
{
	unsigned long flags, address;

	if (!shm || !size)
		return -EINVAL;
	spin_lock_irqsave(&bridge_lock, flags);
	if (!bridge_online) {
		spin_unlock_irqrestore(&bridge_lock, flags);
		return -ENODEV;
	}
	if (size > bridge.size) {
		spin_unlock_irqrestore(&bridge_lock, flags);
		return -EINVAL;
	}
	atomic_inc(&bridge_users);
	spin_unlock_irqrestore(&bridge_lock, flags);

	size = PAGE_ALIGN(size);
	address = gen_pool_alloc(bridge.pool, size);
	if (!address) {
		bridge_put();
		return -ENOMEM;
	}
	shm->vaddr = (void *)address;
	shm->paddr = gen_pool_virt_to_phys(bridge.pool, address);
	shm->size = size;
	qtee_shmbridge_inv_shm_buf(shm);
	memset(shm->vaddr, 0, shm->size);
	return 0;
}
EXPORT_SYMBOL_GPL(qtee_shmbridge_allocate_shm);

void qtee_shmbridge_free_shm(struct qtee_shm *shm)
{
	if (IS_ERR_OR_NULL(shm) || !shm->vaddr)
		return;

	qtee_shmbridge_inv_shm_buf(shm);
	memzero_explicit(shm->vaddr, shm->size);
	qtee_shmbridge_flush_shm_buf(shm);
	gen_pool_free(bridge.pool, (unsigned long)shm->vaddr, shm->size);
	memset(shm, 0, sizeof(*shm));
	bridge_put();
}
EXPORT_SYMBOL_GPL(qtee_shmbridge_free_shm);

static int shima_bridge_register(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	u32 units = SZ_4M / SZ_4K;
	unsigned long flags;
	int ret;

	if (!qcom_scm_is_available())
		return -EPROBE_DEFER;
	if (bridge.pool)
		return -EBUSY;
	if (of_property_read_bool(dev->of_node, "qcom,disable-shmbridge-support"))
		return 0;
	if (of_find_property(dev->of_node, "qcom,custom-bridge-size", NULL)) {
		ret = of_property_read_u32(dev->of_node, "qcom,custom-bridge-size", &units);
		if (ret)
			return ret;
	}
	if (!units || check_mul_overflow((size_t)units, (size_t)SZ_4K, &bridge.size) ||
	    !PAGE_ALIGNED(bridge.size))
		return -EINVAL;
	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(64));
	if (ret)
		return ret;
	bridge.pool = gen_pool_create(PAGE_SHIFT, -1);
	if (!bridge.pool)
		return -ENOMEM;
	/* SMCInvoke 0x602 shares the normal cacheable CPU mapping with QTEE.
	 * Non-snooping SCM clients use the DMA sync helpers on their ranges.
	 */
	bridge.base = dma_alloc_noncoherent(dev, bridge.size, &bridge.addr,
					    DMA_BIDIRECTIONAL, GFP_KERNEL);
	if (!bridge.base) {
		ret = -ENOMEM;
		goto destroy_pool;
	}
	dma_sync_single_for_device(dev, bridge.addr, bridge.size, DMA_BIDIRECTIONAL);
	ret = gen_pool_add_virt(bridge.pool, (unsigned long)bridge.base, bridge.addr,
				bridge.size, -1);
	if (ret)
		goto free_dma;
	ret = shima_scm_enable_bridge();
	if (ret) {
		if (ret == 4 || ret == -EOPNOTSUPP) {
			dev_info(dev, "firmware does not implement SHM bridge\n");
			ret = 0;
		}
		goto free_dma;
	}
	ret = shima_scm_register_bridge(bridge.addr, bridge.size,
				of_property_read_bool(dev->of_node, "qcom,support-hypervisor"),
				&bridge.handle);
	if (ret) {
		ret = ret > 0 ? -EIO : ret;
		goto free_dma;
	}
	bridge.dev = get_device(dev);
	platform_set_drvdata(pdev, &bridge);
	spin_lock_irqsave(&bridge_lock, flags);
	smp_store_release(&bridge_online, true);
	spin_unlock_irqrestore(&bridge_lock, flags);
	return 0;

free_dma:
	dma_free_noncoherent(dev, bridge.size, bridge.base, bridge.addr, DMA_BIDIRECTIONAL);
destroy_pool:
	gen_pool_destroy(bridge.pool);
	bridge.pool = NULL;
	return ret > 0 ? -EIO : ret;
}

static int shima_bridge_unregister(struct platform_device *pdev)
{
	unsigned long flags;
	int ret;

	if (!platform_get_drvdata(pdev))
		return 0;
	if (!list_empty(&extra_bridges))
		return -EBUSY;
	spin_lock_irqsave(&bridge_lock, flags);
	smp_store_release(&bridge_online, false);
	spin_unlock_irqrestore(&bridge_lock, flags);
	wait_event(bridge_wait, !atomic_read(&bridge_users));
	ret = shima_scm_unregister_bridge(bridge.handle);
	if (ret) {
		dev_err(&pdev->dev, "firmware still owns the default bridge (%d)\n", ret);
		return ret;
	}
	gen_pool_destroy(bridge.pool);
	dma_free_noncoherent(bridge.dev, bridge.size, bridge.base, bridge.addr,
			     DMA_BIDIRECTIONAL);
	put_device(bridge.dev);
	memset(&bridge, 0, sizeof(bridge));
	return 0;
}

static int shima_bridge_probe(struct platform_device *pdev)
{
	int ret;

	mutex_lock(&bridge_lifecycle_lock);
	ret = shima_bridge_register(pdev);
	if (!ret)
		smp_store_release(&bridge_ready, true);
	mutex_unlock(&bridge_lifecycle_lock);
	return ret;
}

static int shima_bridge_remove(struct platform_device *pdev)
{
	int ret;

	mutex_lock(&bridge_lifecycle_lock);
	ret = shima_bridge_unregister(pdev);
	if (!ret)
		smp_store_release(&bridge_ready, false);
	mutex_unlock(&bridge_lifecycle_lock);
	return ret;
}

static const struct of_device_id shima_bridge_match[] = {
	{ .compatible = "qcom,tee-shared-memory-bridge" }, {}
};
MODULE_DEVICE_TABLE(of, shima_bridge_match);

struct platform_driver shima_bridge_driver = {
	.probe = shima_bridge_probe,
	.remove = shima_bridge_remove,
	.driver = {
		.name = "qtee-shmbridge",
		.of_match_table = shima_bridge_match,
		.suppress_bind_attrs = true,
	},
};

int qtee_shmbridge_query(phys_addr_t address)
{
        struct shima_registered_bridge *entry;
        int ret = 0;

        mutex_lock(&bridge_lifecycle_lock);
        list_for_each_entry(entry, &extra_bridges, list)
                if (entry->address == address) {
                        ret = -EEXIST;
                        break;
                }
        mutex_unlock(&bridge_lifecycle_lock);
        return ret;
}
EXPORT_SYMBOL_GPL(qtee_shmbridge_query);

int qtee_shmbridge_register(phys_addr_t address, size_t size, u32 *vmids,
                          u32 *perms, u32 count, u32 tz_perm, u64 *handle)
{
        struct shima_registered_bridge *entry, *old;
        u64 ns_perms = 0, ns_vmids = 0, size_flags;
        unsigned int i;
        int ret;

        if (!handle || !vmids || !perms || !count || count > 4 ||
            !PAGE_ALIGNED(address) || !size || !PAGE_ALIGNED(size) || tz_perm > 7)
                return -EINVAL;
        for (i = 0; i < count; i++) {
                if (vmids[i] > 0xffff || perms[i] > 7)
                        return -EINVAL;
                ns_vmids = (ns_vmids << 16) | vmids[i];
                ns_perms = (ns_perms << 3) | perms[i];
        }
        entry = kzalloc(sizeof(*entry), GFP_KERNEL);
        if (!entry)
                return -ENOMEM;
        mutex_lock(&bridge_lifecycle_lock);
        if (!bridge_online) {
                ret = -EPROBE_DEFER;
                goto free_entry;
        }
        list_for_each_entry(old, &extra_bridges, list)
                if (old->address == address) {
                        ret = -EEXIST;
                        goto free_entry;
                }
        size_flags = size | (count << 9);
        if (of_property_read_bool(bridge.dev->of_node, "qcom,support-hypervisor"))
                size_flags |= BIT(1) | (QCOM_SCM_PERM_RW << 2);
        ret = shima_scm_create_bridge(address | ns_perms, address | tz_perm,
                                     size_flags, ns_vmids, handle);
        if (ret) {
                ret = ret > 0 ? -EIO : ret;
                goto free_entry;
        }
        entry->address = address;
        entry->handle = *handle;
        list_add_tail(&entry->list, &extra_bridges);
        mutex_unlock(&bridge_lifecycle_lock);
        return 0;
free_entry:
        mutex_unlock(&bridge_lifecycle_lock);
        kfree(entry);
        return ret;
}
EXPORT_SYMBOL_GPL(qtee_shmbridge_register);

int qtee_shmbridge_deregister(u64 handle)
{
        struct shima_registered_bridge *entry;
        int ret = -ENOENT;

        mutex_lock(&bridge_lifecycle_lock);
        list_for_each_entry(entry, &extra_bridges, list) {
                if (entry->handle != handle)
                        continue;
                ret = shima_scm_unregister_bridge(handle);
                if (!ret) {
                        list_del(&entry->list);
                        kfree(entry);
                }
                break;
        }
        mutex_unlock(&bridge_lifecycle_lock);
        return ret > 0 ? -EIO : ret;
}
EXPORT_SYMBOL_GPL(qtee_shmbridge_deregister);

void qtee_shmbridge_flush_shm_buf(struct qtee_shm *shm)
{
	if (shm && shm->vaddr)
		dma_sync_single_for_device(bridge.dev, shm->paddr, shm->size,
					   DMA_BIDIRECTIONAL);
}
EXPORT_SYMBOL_GPL(qtee_shmbridge_flush_shm_buf);

void qtee_shmbridge_inv_shm_buf(struct qtee_shm *shm)
{
	if (shm && shm->vaddr)
		dma_sync_single_for_cpu(bridge.dev, shm->paddr, shm->size,
					DMA_BIDIRECTIONAL);
}
EXPORT_SYMBOL_GPL(qtee_shmbridge_inv_shm_buf);
