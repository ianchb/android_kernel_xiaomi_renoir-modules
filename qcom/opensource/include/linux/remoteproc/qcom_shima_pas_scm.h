/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef __QCOM_SHIMA_PAS_SCM_H
#define __QCOM_SHIMA_PAS_SCM_H

struct device;
struct qcom_shima_pas_scm;

int qcom_shima_pas_scm_get(struct device *dev,
                         struct qcom_shima_pas_scm **scm);
int qcom_shima_pas_scm_vote(struct qcom_shima_pas_scm *scm);
int qcom_shima_pas_scm_unvote(struct qcom_shima_pas_scm *scm);

#endif
