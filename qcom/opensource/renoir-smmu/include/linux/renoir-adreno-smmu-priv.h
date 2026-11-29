/* SPDX-License-Identifier: GPL-2.0-only */
/* Vendor-only GPU/SMMU interface; the ACK interface is left unchanged. */
#ifndef __RENOIR_ADRENO_SMMU_PRIV_H
#define __RENOIR_ADRENO_SMMU_PRIV_H

#include <linux/adreno-smmu-priv.h>
#include <linux/qcom-io-pgtable.h>

struct renoir_adreno_smmu_priv {
	const void *cookie;
	const struct io_pgtable_cfg *(*get_ttbr1_cfg)(const void *cookie);
	int (*set_ttbr0_cfg)(const void *cookie, const struct io_pgtable_cfg *cfg);
	void (*get_fault_info)(const void *cookie, struct adreno_smmu_fault_info *info);
	void (*set_stall)(const void *cookie, bool enabled);
	void (*resume_translation)(const void *cookie, bool terminate);
	struct qcom_io_pgtable_info pgtbl_info;
};

#endif
