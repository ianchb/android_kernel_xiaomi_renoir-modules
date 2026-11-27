/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __RENOIR_AUDIO_SERVICE_H
#define __RENOIR_AUDIO_SERVICE_H

#include <linux/errno.h>
#include <linux/kernel.h>

struct renoir_audio_services {
	void (*stop[32])(void);
	unsigned int count;
};

static inline int renoir_audio_service_start(struct renoir_audio_services *group,
		int (*start)(void), void (*stop)(void))
{
	int ret;

	if (group->count == ARRAY_SIZE(group->stop))
		return -EOVERFLOW;
	ret = start();
	if (ret)
		return ret;
	group->stop[group->count++] = stop;
	return 0;
}

static inline void renoir_audio_services_stop(struct renoir_audio_services *group)
{
	while (group->count)
		group->stop[--group->count]();
}

#endif
