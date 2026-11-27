/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _LINUX_RENOIR_THERMAL_H
#define _LINUX_RENOIR_THERMAL_H
struct device;
/* Returns a referenced real zone device, or ERR_PTR; caller must put_device. */
struct device *renoir_pmic_thermal_get_zone_device(struct device *sensor);
#endif
