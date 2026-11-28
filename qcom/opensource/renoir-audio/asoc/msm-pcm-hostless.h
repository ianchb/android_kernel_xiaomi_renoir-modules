/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __MSM_PCM_HOSTLESS_H
#define __MSM_PCM_HOSTLESS_H

#include <linux/string.h>
#include <sound/core.h>
#include <sound/soc.h>
#include <sound/pcm.h>
#include <sound/memalloc.h>

static inline bool renoir_no_host_stream(const char *name)
{
	static const char * const names[] = {
		"VoiceMMode1", "AUXPCM Hostless", "Listen 1 Audio Service",
		"HDMI_RX_HOSTLESS", "VoiceMMode2", "Listen 2 Audio Service",
		"Listen 3 Audio Service", "Listen 4 Audio Service",
		"Listen 5 Audio Service", "Listen 6 Audio Service",
		"Listen 7 Audio Service", "Listen 8 Audio Service",
		"CDC_DMA Hostless", "TX3_CDC_DMA Hostless",
		"Tertiary MI2S_TX Hostless Capture", "WSA CDC DMA0 Capture",
		"MultiMedia6", "USB Audio Hostless", "SLIMBUS_7 Hostless",
		"SLIMBUS_8 Hostless", "TX CDC DMA5 Capture",
		"Secondary MI2S_TX Hostless Capture", "DISPLAY_PORT_RX_HOSTLESS",
		"CDC_DMA Hostless_USRX", "CDC_DMA Hostless_USTX",
	};
	unsigned int i;

	if (!name)
		return false;
	for (i = 0; i < ARRAY_SIZE(names); i++) {
		if (!strcmp(name, names[i]))
			return true;
	}
	return false;
}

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
	struct snd_soc_pcm_runtime *rtd;

	if (!substream || !substream->runtime)
		return -EINVAL;
	rtd = asoc_substream_to_rtd(substream);
	if (!rtd || !rtd->dai_link ||
	    !renoir_no_host_stream(rtd->dai_link->stream_name))
		return 0;
	return snd_soc_set_runtime_hwparams(substream, &renoir_hostless_hardware);
}

static inline int renoir_hostless_construct(struct snd_soc_component *component,
				      struct snd_soc_pcm_runtime *rtd)
{
	if (!rtd || !rtd->pcm || !rtd->dai_link ||
	    !renoir_no_host_stream(rtd->dai_link->stream_name))
		return 0;
	/* This is an ALSA bookkeeping/mmap buffer, never an ADSP DMA payload. */
	return snd_pcm_set_managed_buffer_all(rtd->pcm, SNDRV_DMA_TYPE_CONTINUOUS,
			snd_dma_continuous_data(GFP_KERNEL), 0,
			renoir_hostless_hardware.buffer_bytes_max);
}

#endif
