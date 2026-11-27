/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __QMP_RENOIR_PACKET_H__
#define __QMP_RENOIR_PACKET_H__
#include <linux/types.h>

struct qmp_pkt {
	u32 size;
	void *data;
};
#endif
