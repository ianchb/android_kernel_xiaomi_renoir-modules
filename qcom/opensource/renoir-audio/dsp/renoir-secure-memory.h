/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __RENOIR_AUDIO_SECURE_MEMORY_H
#define __RENOIR_AUDIO_SECURE_MEMORY_H

#include <linux/qcom_scm_renoir.h>

/* Firmware VMIDs and permission bits from the pinned Renoir 5.4 interface. */
#define AUDIO_VMID_HLOS QCOM_SCM_VMID_HLOS
#define AUDIO_VMID_LPASS 0x16
#define AUDIO_VMID_ADSP_HEAP 0x25

static inline int audio_assign_phys(phys_addr_t address, u64 size,
		const u32 *source, int source_count, const int *dest,
		const int *permissions, int dest_count)
{
	struct qcom_scm_vmperm owners[2];
	int i;

	if (!dest || !permissions || source_count < 1 || source_count > 2 ||
	    dest_count < 1 || dest_count > ARRAY_SIZE(owners))
		return -EINVAL;
	for (i = 0; i < dest_count; i++) {
		owners[i].vmid = dest[i];
		owners[i].perm = permissions[i];
	}
	return qcom_scm_assign_mem_vmids(address, size, source, source_count,
					 owners, dest_count);
}

#endif
