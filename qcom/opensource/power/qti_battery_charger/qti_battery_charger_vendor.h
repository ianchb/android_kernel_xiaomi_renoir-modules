/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef QTI_BATTERY_CHARGER_VENDOR_H
#define QTI_BATTERY_CHARGER_VENDOR_H

/* Numeric userspace values from the pinned Renoir 5.4 interface. */
enum qti_quick_charge_type {
	QUICK_CHARGE_NORMAL = 0,		/* Charging Power <= 10W */
	QUICK_CHARGE_FAST,			/* 10W < Charging Power <= 20W */
	QUICK_CHARGE_FLASH,			/* 20W < Charging Power <= 30W */
	QUICK_CHARGE_TURBE,			/* 30W < Charging Power <= 50W */
	QUICK_CHARGE_SUPER,			/* Charging Power > 50W */
	QUICK_CHARGE_MAX,
};

#endif /* QTI_BATTERY_CHARGER_VENDOR_H */
