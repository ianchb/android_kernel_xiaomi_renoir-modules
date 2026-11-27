/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __QCOM_SHIMA_PAS_RESOURCES_H__
#define __QCOM_SHIMA_PAS_RESOURCES_H__
struct device;
struct qcom_shima_pas_resources;
int qcom_shima_pas_resources_get(struct device *dev,
		struct qcom_shima_pas_resources **result);
int qcom_shima_pas_proxy_vote(struct qcom_shima_pas_resources *resources);
void qcom_shima_pas_proxy_unvote(struct qcom_shima_pas_resources *resources);
#endif
