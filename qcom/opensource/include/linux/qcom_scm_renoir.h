/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _QCOM_SCM_RENOIR_H
#define _QCOM_SCM_RENOIR_H

#include <linux/qcom_scm.h>

int qcom_scm_pas_init_metadata(u32 peripheral, const void *metadata, size_t size);

int qcom_scm_kgsl_set_smmu_aperture(unsigned int num_context_bank);
int qcom_scm_kgsl_set_smmu_lpac_aperture(unsigned int num_context_bank);
int qcom_scm_io_reset(void);
bool qcom_scm_dcvs_core_available(void);
bool qcom_scm_dcvs_ca_available(void);
int qcom_scm_dcvs_reset(void);
int qcom_scm_dcvs_init_v2(phys_addr_t addr, size_t size, int *version);
int qcom_scm_dcvs_init_ca_v2(phys_addr_t addr, size_t size);
int qcom_scm_dcvs_update(int level, s64 total_time, s64 busy_time);
int qcom_scm_dcvs_update_v2(int level, s64 total_time, s64 busy_time);
int qcom_scm_dcvs_update_ca_v2(int level, s64 total_time, s64 busy_time,
			    int context_count);

int qcom_scm_mem_protect_sd_ctrl(u32 devid, phys_addr_t mem_addr,
			       u64 mem_size, u32 vmid);

int qcom_scm_assign_mem_vmids(phys_addr_t address, size_t size,
			    const u32 *source, unsigned int source_count,
			    const struct qcom_scm_vmperm *dest,
			    unsigned int dest_count);

struct qcom_scm_ipa_region {
	__le64 input_addr;
	__le64 output_addr;
	__le64 size;
	__le32 attr;
} __packed;

int qcom_scm_ipa_unlock(const struct qcom_scm_ipa_region *regions,
			unsigned int count);
int qcom_scm_get_sec_dump_state(u32 *state);
int qcom_scm_renoir_tsens_reinit(void);
int qcom_scm_renoir_mem_protect_video(u32 cp_start, u32 cp_size,
				       u32 cp_nonpixel_start,
				       u32 cp_nonpixel_size);

int qcom_scm_smmu_notify_secure_lut(u64 dev_id, bool secure);
int qcom_scm_camera_protect_phy_lanes(bool protect, u64 regmask);

#endif
