/* SPDX-License-Identifier: GPL-2.0 WITH Linux-syscall-note */
#ifndef __RENOIR_COMPRESS_TIMESTAMP_H
#define __RENOIR_COMPRESS_TIMESTAMP_H

#include <linux/types.h>

#define COMPRESSED_TIMESTAMP_FLAG 0x0001

struct snd_codec_metadata {
	__u32 length;
	__u32 offset;
	__u64 timestamp;
	__u32 reserved[4];
};

#endif
