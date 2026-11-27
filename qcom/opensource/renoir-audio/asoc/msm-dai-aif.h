/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __RENOIR_DAI_AIF_H__
#define __RENOIR_DAI_AIF_H__
#include <linux/kernel.h>
#include <linux/string.h>

struct msm_dai_aif {
	const char *stream;
	const char *widget;
};

static inline const char *msm_dai_aif_lookup(const struct msm_dai_aif *map,
					   size_t count, const char *stream)
{
	size_t i;

	if (!stream)
		return NULL;
	for (i = 0; i < count; i++)
		if (!strcmp(map[i].stream, stream))
			return map[i].widget;
	return NULL;
}
#endif
