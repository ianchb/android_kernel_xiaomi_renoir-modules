// SPDX-License-Identifier: GPL-2.0-only
#include <linux/module.h>
#define CREATE_TRACE_POINTS
#include <trace/events/rproc_qcom.h>
EXPORT_TRACEPOINT_SYMBOL_GPL(rproc_qcom_event);
MODULE_DESCRIPTION("External Qualcomm remoteproc event provider");
MODULE_LICENSE("GPL v2");
