/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
/* Qualcomm userspace/DSP additions from Renoir 5.4 compress_params.h. */
#ifndef __RENOIR_COMPRESS_H
#define __RENOIR_COMPRESS_H

#include <sound/compress_params.h>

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

#endif
