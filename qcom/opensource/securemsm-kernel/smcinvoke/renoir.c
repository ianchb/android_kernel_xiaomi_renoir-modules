// SPDX-License-Identifier: GPL-2.0-only
#include <linux/dma-mapping.h>
#include <linux/qcom_scm.h>
#include <linux/qtee_shmbridge.h>
#include <linux/renoir_ion.h>
#include <linux/renoir_secure_heap.h>
#include <soc/qcom/qseecom_scm.h>
#include "../../renoir-ion/ion-uapi.h"
#include "renoir.h"

static int renoir_legacy_ion_vmperm(unsigned long flags, u32 *owners,
				    u32 *perms, unsigned int capacity,
				    int *count)
{
	static const struct {
		unsigned long flag;
		u32 vmid;
	} ion_vmid_map[] = {
		{ BIT(17), 0x8 },	/* CP_TOUCH */
		{ BIT(18), 0x9 },	/* CP_BITSTREAM */
		{ BIT(19), 0xa },	/* CP_PIXEL */
		{ BIT(20), 0xb },	/* CP_NON_PIXEL */
		{ BIT(21), 0xd },	/* CP_CAMERA */
		{ BIT(22), QCOM_SCM_VMID_HLOS },	/* HLOS */
		{ BIT(23), 0x1a },	/* CP_SPSS_SP */
		{ BIT(24), 0x22 },	/* CP_SPSS_SP_SHARED */
		{ BIT(25), 0x11 },	/* CP_SEC_DISPLAY */
		{ BIT(26), 0x12 },	/* CP_APP */
		{ BIT(27), 0x1d },	/* CP_CAMERA_PREVIEW */
		{ BIT(29), 0x2a },	/* CP_CDSP */
		{ BIT(30), 0x24 },	/* CP_SPSS_HLOS_SHARED */
	};
	unsigned long remaining = flags & ION_FLAGS_CP_MASK;
	unsigned int i;

	*count = 0;
	if (!remaining)
		return -EINVAL;

	for (i = 0; i < ARRAY_SIZE(ion_vmid_map); i++) {
		const u32 vmid = ion_vmid_map[i].vmid;
		u32 perm = QCOM_SCM_PERM_READ | QCOM_SCM_PERM_WRITE;

		if (!(remaining & ion_vmid_map[i].flag))
			continue;
		if (*count >= capacity)
			return -E2BIG;
		if (vmid == 0x11)
			perm = QCOM_SCM_PERM_READ;
		else if (vmid == 0x2a)
			perm |= QCOM_SCM_PERM_EXEC;
		owners[*count] = vmid;
		perms[*count] = perm;
		(*count)++;
		remaining &= ~ion_vmid_map[i].flag;
	}

	return remaining ? -EINVAL : 0;
}

static int renoir_smcinvoke_legacy_vmperm(struct dma_buf *buffer,
					  unsigned long bridge_status,
					  u32 *owners, u32 *perms,
					  unsigned int capacity, int *count)
{
	unsigned long flags = 0;
	int ret;

	ret = dma_buf_get_flags(buffer, &flags);
	if (ret)
		return ret;

	if (flags & ION_FLAG_SECURE)
		return renoir_legacy_ion_vmperm(flags, owners, perms,
						capacity, count);
	if (bridge_status != -ENODEV && flags & ~BIT(0))
		return -EOPNOTSUPP;

	if (!capacity)
		return -E2BIG;
	owners[0] = QCOM_SCM_VMID_HLOS;
	perms[0] = QCOM_SCM_PERM_READ | QCOM_SCM_PERM_WRITE;
	*count = 1;
	return 0;
}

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
	u32 owners[16], perms[16];
	const u32 rw = QCOM_SCM_PERM_READ | QCOM_SCM_PERM_WRITE;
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
		ret = renoir_smcinvoke_legacy_vmperm(buffer, ret, owners,
				perms, ARRAY_SIZE(owners), &count);
		if (ret)
			return ret;
	} else if (count < 0) {
		return count;
	} else {
		for (i = 0; i < count; i++)
			perms[i] = rw;
	}
	return qtee_shmbridge_register(address, size, owners, perms, count, rw, handle);
}
