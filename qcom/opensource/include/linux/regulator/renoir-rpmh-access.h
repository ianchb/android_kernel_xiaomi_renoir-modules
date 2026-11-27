/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _LINUX_RENOIR_RPMH_ACCESS_H
#define _LINUX_RENOIR_RPMH_ACCESS_H

struct regulator;
struct rpmh_aggr_vreg;

/* Locks only the real RPMh provider. No regulator/clock API may be called
 * between these calls. Returns ERR_PTR if the supply is absent or disabled.
 */
struct rpmh_aggr_vreg *rpmh_regulator_lock_supply(struct regulator *supply);
void rpmh_regulator_unlock_supply(struct rpmh_aggr_vreg *guard);

#endif
