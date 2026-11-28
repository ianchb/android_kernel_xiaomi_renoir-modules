/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _SOC_QCOM_RPMH_SHIMA_H
#define _SOC_QCOM_RPMH_SHIMA_H

#include <soc/qcom/rpmh.h>

int rpmh_mode_solver_set(const struct device *dev, bool enable);
int rpmh_write_sleep_and_wake(const struct device *dev);

#endif
