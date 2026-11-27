/* SPDX-License-Identifier: GPL-2.0 */
#ifndef _RENOIR_DMA_HEAP_PAGE_POOL_H
#define _RENOIR_DMA_HEAP_PAGE_POOL_H
#include <linux/gfp.h>

/* Native certified KMI; pool objects remain opaque and core-owned. */
struct dmabuf_page_pool;
struct dmabuf_page_pool *dmabuf_page_pool_create(gfp_t gfp_mask,
					      unsigned int order);
void dmabuf_page_pool_destroy(struct dmabuf_page_pool *pool);
struct page *dmabuf_page_pool_alloc(struct dmabuf_page_pool *pool);
void dmabuf_page_pool_free(struct dmabuf_page_pool *pool, struct page *page);
#endif
