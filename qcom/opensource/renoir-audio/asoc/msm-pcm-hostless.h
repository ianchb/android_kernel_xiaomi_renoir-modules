/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __MSM_PCM_HOSTLESS_H
#define __MSM_PCM_HOSTLESS_H

#include <sound/soc.h>
#include <sound/pcm.h>
#include <sound/memalloc.h>

static const struct snd_pcm_hardware renoir_hostless_hardware = {
	.info = SNDRV_PCM_INFO_MMAP | SNDRV_PCM_INFO_MMAP_VALID |
		SNDRV_PCM_INFO_INTERLEAVED | SNDRV_PCM_INFO_PAUSE |
		SNDRV_PCM_INFO_RESUME,
	.formats = SNDRV_PCM_FMTBIT_S16_LE | SNDRV_PCM_FMTBIT_S24_LE |
		   SNDRV_PCM_FMTBIT_S24_3LE | SNDRV_PCM_FMTBIT_S32_LE,
	.period_bytes_min = PAGE_SIZE >> 2,
	.period_bytes_max = PAGE_SIZE >> 1,
	.periods_min = 2,
	.periods_max = 4,
	.buffer_bytes_max = PAGE_SIZE * 4,
};

static inline int renoir_hostless_open(struct snd_soc_component *component,
				 struct snd_pcm_substream *substream)
{
	if (!substream || !substream->runtime)
		return -EINVAL;
	return snd_soc_set_runtime_hwparams(substream, &renoir_hostless_hardware);
}

static inline int renoir_hostless_construct(struct snd_soc_component *component,
				      struct snd_soc_pcm_runtime *rtd)
{
	/* This is an ALSA bookkeeping/mmap buffer, never an ADSP DMA payload. */
	return snd_pcm_set_managed_buffer_all(rtd->pcm, SNDRV_DMA_TYPE_CONTINUOUS,
			snd_dma_continuous_data(GFP_KERNEL), 0,
			renoir_hostless_hardware.buffer_bytes_max);
}

#endif
