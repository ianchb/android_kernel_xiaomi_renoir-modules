/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _QCOM_SCM_RENOIR_H
#define _QCOM_SCM_RENOIR_H

#include <linux/qcom_scm.h>

int qcom_scm_mem_protect_sd_ctrl(u32 devid, phys_addr_t mem_addr,
			       u64 mem_size, u32 vmid);

#endif
