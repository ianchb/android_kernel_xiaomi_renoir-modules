/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __QCOM_SHIMA_PAS_AOP_H__
#define __QCOM_SHIMA_PAS_AOP_H__
#include <linux/types.h>
struct device;
struct qcom_shima_pas_aop;
int qcom_shima_pas_aop_get(struct device *dev, const char *name,
		struct qcom_shima_pas_aop **result);
int qcom_shima_pas_aop_set(struct qcom_shima_pas_aop *aop, bool on);
#endif
