/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _RENOIR_SECURE_HEAP_H
#define _RENOIR_SECURE_HEAP_H
#include <linux/dma-buf.h>

#define RENOIR_SECURE_DISPLAY_HEAP 11
#define RENOIR_SECURE_FLAG (1U << 31)
#define RENOIR_SECURE_CP_NON_PIXEL (1U << 20)
#define RENOIR_SECURE_CP_CAMERA (1U << 21)
#define RENOIR_SECURE_CP_CDSP (1U << 29)

enum renoir_buffer_domain {
	RENOIR_BUFFER_UNPROTECTED,
	RENOIR_BUFFER_SECURE_PIXEL,
	RENOIR_BUFFER_SECURE_PHYS,
};
int renoir_secure_buffer_vmperms(struct dma_buf *buffer, u32 *owners,
				u32 *perms, unsigned int capacity);
int renoir_secure_buffer_bridge(struct dma_buf *buffer, struct sg_table *sgt);
int renoir_buffer_display_domain(struct dma_buf *buffer);
struct dma_buf *renoir_secure_alloc(unsigned int id, size_t size, u32 flags);
bool renoir_secure_heap_ready(unsigned int id);
int renoir_buffer_secure_access(struct dma_buf *buffer, bool secure, u32 vmid);
#endif
