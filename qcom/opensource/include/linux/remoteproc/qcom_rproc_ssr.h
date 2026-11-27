/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __RENOIR_QCOM_RPROC_SSR_H__
#define __RENOIR_QCOM_RPROC_SSR_H__
#include <linux/remoteproc.h>
#include <linux/remoteproc/qcom_rproc.h>
struct qcom_ssr_subsystem;
struct qcom_rproc_ssr {
	struct rproc_subdev subdev;
	struct qcom_ssr_subsystem *info;
};
void qcom_add_ssr_subdev(struct rproc *rproc, struct qcom_rproc_ssr *ssr,
			 const char *ssr_name);
void qcom_remove_ssr_subdev(struct rproc *rproc, struct qcom_rproc_ssr *ssr);
#endif
