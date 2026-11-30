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
bool qtee_shmbridge_is_ready(void);
int qtee_shmbridge_allocate_shm(size_t size, struct qtee_shm *shm);
void qtee_shmbridge_free_shm(struct qtee_shm *shm);

void qtee_shmbridge_flush_shm_buf(struct qtee_shm *shm);
void qtee_shmbridge_inv_shm_buf(struct qtee_shm *shm);
int qtee_shmbridge_query(phys_addr_t address);
int qtee_shmbridge_register(phys_addr_t address, size_t size, u32 *vmids,
                          u32 *perms, u32 count, u32 tz_perm, u64 *handle);
int qtee_shmbridge_deregister(u64 handle);
#endif
