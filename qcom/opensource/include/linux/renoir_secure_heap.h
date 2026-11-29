/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _RENOIR_SECURE_HEAP_H
#define _RENOIR_SECURE_HEAP_H
#include <linux/dma-buf.h>

enum renoir_buffer_domain {
	RENOIR_BUFFER_UNPROTECTED,
	RENOIR_BUFFER_SECURE_PIXEL,
	RENOIR_BUFFER_SECURE_PHYS,
};
int renoir_buffer_display_domain(struct dma_buf *buffer);
struct dma_buf *renoir_secure_alloc(unsigned int id, size_t size, u32 flags);
bool renoir_secure_heap_ready(unsigned int id);
int renoir_buffer_secure_access(struct dma_buf *buffer, bool secure, u32 vmid);
#endif
