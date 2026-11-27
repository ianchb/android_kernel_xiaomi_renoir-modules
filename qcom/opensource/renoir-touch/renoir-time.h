/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef RENOIR_TOUCH_TIME_H
#define RENOIR_TOUCH_TIME_H
#include <linux/time.h>
#include <linux/ktime.h>
#include <linux/timekeeping.h>
#include <uapi/linux/time_types.h>

/* Preserve the arm64 timeval wire layout of Xiaomi's raw-frame interface. */
static inline void renoir_touch_get_timeval(struct __kernel_old_timeval *tv)
{
	struct timespec64 ts;

	ktime_get_real_ts64(&ts);
	tv->tv_sec = ts.tv_sec;
	tv->tv_usec = ts.tv_nsec / NSEC_PER_USEC;
}
#endif
