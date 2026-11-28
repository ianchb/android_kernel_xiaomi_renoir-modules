/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _RENOIR_QTEE_SHMBRIDGE_H
#define _RENOIR_QTEE_SHMBRIDGE_H

#include <linux/types.h>

struct qtee_shm {
	phys_addr_t paddr;
	void *vaddr;
	size_t size;
};

bool qtee_shmbridge_is_enabled(void);
int qtee_shmbridge_allocate_shm(size_t size, struct qtee_shm *shm);
void qtee_shmbridge_free_shm(struct qtee_shm *shm);

#endif
