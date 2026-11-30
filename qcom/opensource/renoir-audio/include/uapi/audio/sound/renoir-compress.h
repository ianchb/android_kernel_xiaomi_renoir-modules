/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
/* Qualcomm userspace/DSP additions from Renoir 5.4 compress_params.h. */
#ifndef __RENOIR_COMPRESS_H
#define __RENOIR_COMPRESS_H

#include <sound/compress_params.h>
#include <sound/compress_offload.h>

#define COMPRESSED_TIMESTAMP_FLAG 0x0001
#define SND_AUDIOCODEC_TRUEHD                ((__u32) 0x00001001)
#define SND_AUDIOCODEC_DTS_PASS_THROUGH      ((__u32) 0x00001002)
#define SND_AUDIOCODEC_DTS_LBR               ((__u32) 0x00001003)
#define SND_AUDIOCODEC_DTS_TRANSCODE_LOOPBACK ((__u32) 0x00001004)
#define SND_AUDIOCODEC_PASS_THROUGH          ((__u32) 0x00001005)
#define SND_AUDIOCODEC_MP2                   ((__u32) 0x00001006)
#define SND_AUDIOCODEC_DTS_LBR_PASS_THROUGH  ((__u32) 0x00001007)
#define SND_AUDIOCODEC_AC3                   ((__u32) 0x00001008)
#define SND_AUDIOCODEC_AC3_PASS_THROUGH      ((__u32) 0x00001009)
#define SND_AUDIOCODEC_DTS                   ((__u32) 0x0000100A)
#define SND_AUDIOCODEC_EAC3                  ((__u32) 0x0000100B)

struct renoir_codec_metadata {
	__u32 length;
	__u32 offset;
	__u64 timestamp;
	__u32 reserved[4];
};

/* Renoir vendor HAL metadata values, unchanged from the 5.4 UAPI. */
#define SNDRV_COMPRESS_PATH_DELAY 3
#define SNDRV_COMPRESS_RENDER_MODE 4
#define SNDRV_COMPRESS_CLK_REC_MODE 5
#define SNDRV_COMPRESS_RENDER_WINDOW 6
#define SNDRV_COMPRESS_START_DELAY 7
#define SNDRV_COMPRESS_ENABLE_ADJUST_SESSION_CLOCK 8
#define SNDRV_COMPRESS_ADJUST_SESSION_CLOCK 9
#define SNDRV_COMPRESS_LATENCY_MODE 10
#define SNDRV_COMPRESS_RENDER_MODE_AUDIO_MASTER 0
#define SNDRV_COMPRESS_RENDER_MODE_STC_MASTER 1
#define SNDRV_COMPRESS_RENDER_MODE_TTP 2
#define SNDRV_COMPRESS_CLK_REC_MODE_NONE 0
#define SNDRV_COMPRESS_CLK_REC_MODE_AUTO 1
#define SNDRV_COMPRESS_DSP_POSITION 10
#define SNDRV_COMPRESS_LEGACY_LATENCY_MODE 0
#define SNDRV_COMPRESS_LOW_LATENCY_MODE 1

#endif
