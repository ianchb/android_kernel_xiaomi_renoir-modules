/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef SHIMA_HWKM_V1_H
#define SHIMA_HWKM_V1_H

#include <linux/blk-crypto.h>
#include <linux/mutex.h>
#include "hwkm-cmd.h"

/* Slots 10..139 are allocated in pairs. Slot 140 is the scratch slot. */
#define SHIMA_HWKM_ICE_SLOTS 65

struct shima_hwkm {
	void __iomem *km_base;
	void __iomem *ice_base;
	void __iomem *ice_regs;
	struct clk *clk;
	struct mutex lock;
	bool initialized;
};

struct platform_device;
int shima_hwkm_map(struct platform_device *pdev, struct shima_hwkm *hwkm,
		   void __iomem *ice_regs);
int shima_hwkm_command(struct shima_hwkm *hwkm, struct hwkm_cmd *cmd,
		       struct hwkm_rsp *rsp);
int shima_hwkm_start(struct shima_hwkm *hwkm);
void shima_hwkm_stop(struct shima_hwkm *hwkm);
void shima_hwkm_reset(struct shima_hwkm *hwkm);
int shima_hwkm_program(struct shima_hwkm *hwkm, const struct blk_crypto_key *key,
		       unsigned int slot, u8 data_unit, u8 cap);
int shima_hwkm_evict(struct shima_hwkm *hwkm, unsigned int slot);
int shima_hwkm_derive(struct shima_hwkm *hwkm, const u8 *blob, size_t size,
		      u8 *secret, size_t secret_size);
#endif
