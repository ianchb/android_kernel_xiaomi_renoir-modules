/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _RENOIR_SMCINVOKE_H
#define _RENOIR_SMCINVOKE_H
#include <linux/dma-buf.h>

int renoir_smcinvoke_bridge(struct dma_buf *buffer, phys_addr_t address,
			    size_t size, u64 *handle);
int renoir_smcinvoke_call(u32 cmd, phys_addr_t in, size_t in_size,
			 phys_addr_t out, size_t out_size, s32 *result,
			 u64 *response_type, u32 *data);
#endif
