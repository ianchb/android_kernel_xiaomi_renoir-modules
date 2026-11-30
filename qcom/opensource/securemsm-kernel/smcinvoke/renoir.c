// SPDX-License-Identifier: GPL-2.0-only
#include <linux/dma-mapping.h>
#include <linux/qcom_scm.h>
#include <linux/qtee_shmbridge.h>
#include <linux/renoir_ion.h>
#include <linux/renoir_secure_heap.h>
#include <soc/qcom/qseecom_scm.h>
#include "renoir.h"

/* SCM returns the response type, the object result and callback data
 * in that order. Supply the DMA address for both initial and callback
 * messages. The registered DMA address also applies to callback replies.
 */
int renoir_smcinvoke_call(u32 cmd, phys_addr_t in, size_t in_size,
			 phys_addr_t out, size_t out_size, s32 *result,
			 u64 *response_type, u32 *data)
{
	struct qseecom_scm_desc desc = {};
	int ret;

	switch (cmd) {
	case SCM_QSEEOS_FNID(6, 0): /* legacy invoke */
	case SCM_QSEEOS_FNID(6, 2): /* invoke */
		desc.arginfo = SCM_ARGS(4, SCM_RW, SCM_VAL, SCM_RW, SCM_VAL);
		desc.args[0] = in;
		desc.args[1] = in_size;
		desc.args[2] = out;
		desc.args[3] = out_size;
		break;
	case SCM_QSEEOS_FNID(6, 1): /* callback response */
		desc.arginfo = SCM_ARGS(2, SCM_RW, SCM_VAL);
		desc.args[0] = out;
		desc.args[1] = out_size;
		break;
	default:
		return -EINVAL;
	}

	dma_wmb();
	ret = qcom_scm_qseecom_call(cmd, &desc, false);
	dma_rmb();
	*response_type = desc.ret[0];
	*result = desc.ret[1];
	*data = desc.ret[2];
	return ret;
}

int renoir_smcinvoke_bridge(struct dma_buf *buffer, phys_addr_t address,
			    size_t size, u64 *handle)
{
	u32 owners[4], perms[4];
	const u32 rw = QCOM_SCM_PERM_READ | QCOM_SCM_PERM_WRITE;
	unsigned long flags = ~0UL;
	int count, ret, i;

	if (!qtee_shmbridge_is_enabled() || *handle)
		return 0;

	/* QSEECom owns whole-heap bridges for its CMA and user-contig pools. */
	ret = renoir_ion_ensure_bridge(buffer);
	if (!ret)
		return 0;
	if (ret != -EOPNOTSUPP && ret != -ENODEV)
		return ret;

	count = renoir_secure_buffer_vmids(buffer, owners, ARRAY_SIZE(owners));
	if (count == -EOPNOTSUPP) {
		if (ret != -ENODEV) {
			/* Only an exporter explicitly reporting normal HLOS memory
			 * may use the nonsecure path. Unknown flags stay rejected.
			 */
			ret = dma_buf_get_flags(buffer, &flags);
			if (ret)
				return ret;
			if (flags & ~BIT(0))
				return -EOPNOTSUPP;
		}
		owners[0] = QCOM_SCM_VMID_HLOS;
		count = 1;
	} else if (count < 0) {
		return count;
	}
	for (i = 0; i < count; i++)
		perms[i] = rw;
	return qtee_shmbridge_register(address, size, owners, perms, count, rw, handle);
}
