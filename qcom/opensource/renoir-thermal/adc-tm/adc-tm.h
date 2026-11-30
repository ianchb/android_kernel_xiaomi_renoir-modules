/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Copyright (c) 2012-2020, The Linux Foundation. All rights reserved.
 * Copyright (c) 2022, Qualcomm Innovation Center, Inc. All rights reserved.
 */

#ifndef __QCOM_ADC_TM7_H__
#define __QCOM_ADC_TM7_H__
#include <linux/iio/consumer.h>
#include <linux/mutex.h>
#include <linux/thermal.h>

#define R_PU_100K	100000
#define RATIO_MAX_ADC7	0x4000

struct adc_tm_sensor {
	struct adc_tm_chip *chip;
	struct thermal_zone_device *tzd;
	struct iio_channel *adc;
	u32 sid, adc_ch, btm_ch;
	u32 cal_sel, meas_time, decimation, fast_avg_samples, hw_settle_time;
	s64 high_thr_voltage, low_thr_voltage;
	bool high_thr_en, low_thr_en;
	u8 meas_en;
	int last_temp;
	bool last_temp_set;
};

struct adc_tm_chip {
	struct device *dev;
	struct regmap *regmap;
	struct mutex adc_mutex_lock;
	u32 base, dt_channels;
	struct adc_tm_sensor sensor[];
};

struct adc_tm_config {
	int high_thr_temp, low_thr_temp;
	s64 high_thr_voltage, low_thr_voltage;
};

struct adc_tm_map_pt {
	s32 x, y;
};

int adc_tm_get_temp_vadc(struct adc_tm_sensor *sensor, int *temp);
int adc_tm_read_reg(struct adc_tm_chip *chip, s16 reg, u8 *data, int len);
int adc_tm_write_reg(struct adc_tm_chip *chip, s16 reg, u8 *data, int len);
int therm_fwd_scale_adc7(s64 code);
void adc_tm_scale_therm_voltage_100k_adc7(struct adc_tm_config *param);
int adc_tm7_set_trip_temp(void *data, int low_temp, int high_temp);
int adc_tm7_register_interrupts(struct adc_tm_chip *chip);
int adc_tm7_init(struct adc_tm_chip *chip, u32 dt_chans);
void adc_tm7_shutdown(void *data);
#endif
