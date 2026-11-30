// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2019-2021, The Linux Foundation. All rights reserved.
 */

#include <linux/module.h>
#include <linux/regmap.h>
#include <linux/of.h>
#include <linux/err.h>
#include <linux/spmi.h>
#include <linux/platform_device.h>
#include <linux/of_irq.h>
#include <linux/interrupt.h>
#include <linux/iio/consumer.h>
#include <linux/thermal.h>

#include "adc-tm.h"

#define ADC_TM_STATUS1				0x08
#define ADC_TM_STATUS_LOW_SET		0x09
#define ADC_TM_STATUS_LOW_CLR		0x0a
#define ADC_TM_STATUS_HIGH_SET		0x0b
#define ADC_TM_STATUS_HIGH_CLR		0x0c

#define ADC_TM_CFG_HS_SET			0x0d
#define ADC_TM_CFG_HS_FLAG			BIT(0)
#define ADC_TM_CFG_HS_CLR			0x0e

#define ADC_TM_NUM_BTM_CHAN			0x0f

#define ADC_TM_SID					0x40

#define ADC_TM_CH_CTL				0x41
#define ADC_TM_TM_CH_SEL			GENMASK(7, 5)
#define ADC_TM_TM_CH_SEL_MASK_SHIFT		5
#define ADC_TM_MEAS_INT_SEL			GENMASK(3, 2)
#define ADC_TM_MEAS_INT_SEL_MASK_SHIFT		2

#define ADC_TM_ADC_DIG_PARAM		0x42
#define ADC_TM_CTL_DEC_RATIO_MASK		GENMASK(3, 2)
#define ADC_TM_CTL_DEC_RATIO_SHIFT		2
#define ADC_TM_CTL_CAL_SEL			GENMASK(5, 4)
#define ADC_TM_CTL_CAL_SEL_MASK_SHIFT		4

#define ADC_TM_FAST_AVG_CTL			0x43
#define ADC_TM_FAST_AVG_EN			BIT(7)

#define ADC_TM_ADC_CH_SEL_CTL		0x44

#define ADC_TM_DELAY_CTL			0x45

#define ADC_TM_EN_CTL1				0x46
#define ADC_TM_EN				BIT(7)

#define ADC_TM_CONV_REQ				0x47
#define ADC_TM_CONV_REQ_EN			BIT(7)

#define ADC_TM_DATA_HOLD_CTL		0x48

#define ADC_TM_LOW_THR0			0x49
#define ADC_TM_LOW_THR1			0x4a
#define ADC_TM_HIGH_THR0		0x4b
#define ADC_TM_HIGH_THR1		0x4c
#define ADC_TM_LOWER_MASK(n)			((n) & GENMASK(7, 0))
#define ADC_TM_UPPER_MASK(n)			(((n) & GENMASK(15, 8)) >> 8)

#define ADC_TM_MEAS_IRQ_EN		0x4d
#define ADC_TM_MEAS_EN			BIT(7)

#define ADC_TM_MEAS_INT_LSB		0x50
#define ADC_TM_MEAS_INT_MSB		0x51
#define ADC_TM_MEAS_INT_MODE	0x52

#define ADC_TM_Mn_DATA0(n)			((n * 2) + 0xa0)
#define ADC_TM_Mn_DATA1(n)			((n * 2) + 0xa1)
#define ADC_TM_DATA_SHIFT			8

#define ADC_TM_POLL_DELAY_MIN_US		100
#define ADC_TM_POLL_DELAY_MAX_US		110
#define ADC_TM_POLL_RETRY_COUNT			3


static int32_t adc_tm7_conv_req(struct adc_tm_chip *chip)
{
	int rc = 0;
	u8 data = 0;
	unsigned int count;

	data = ADC_TM_EN;
	rc = adc_tm_write_reg(chip, ADC_TM_EN_CTL1, &data, 1);
	if (rc < 0) {
		pr_err("adc-tm enable failed with %d\n", rc);
		return rc;
	}

	data = ADC_TM_CFG_HS_FLAG;
	rc = adc_tm_write_reg(chip, ADC_TM_CFG_HS_SET, &data, 1);
	if (rc < 0) {
		pr_err("adc-tm handshake failed with %d\n", rc);
		return rc;
	}

	data = ADC_TM_CONV_REQ_EN;
	rc = adc_tm_write_reg(chip, ADC_TM_CONV_REQ, &data, 1);
	if (rc < 0) {
		pr_err("adc-tm request conversion failed with %d\n", rc);
		return rc;
	}

	for (count = 0; count < ADC_TM_POLL_RETRY_COUNT; count++) {
		rc = adc_tm_read_reg(chip, ADC_TM_CFG_HS_SET, &data, 1);
		if (rc < 0) {
			pr_err("adc-tm read failed with %d\n", rc);
			return rc;
		}

		if (!(data & ADC_TM_CFG_HS_FLAG))
			return rc;
		usleep_range(ADC_TM_POLL_DELAY_MIN_US,
			ADC_TM_POLL_DELAY_MAX_US);
	}

	pr_err("adc-tm conversion request handshake timed out\n");

	return -ETIMEDOUT;
}

static int adc_tm7_configure(struct adc_tm_sensor *sensor)
{
	struct adc_tm_chip *chip = sensor->chip;
	u8 buf[14];
	uint32_t mask = 0;
	int ret;

	ret = adc_tm_read_reg(chip, ADC_TM_SID, buf, 14);
	if (ret < 0) {
		pr_err("adc-tm block read failed with %d\n", ret);
		return ret;
	}

	buf[0] = sensor->sid;
	buf[1] &= ~ADC_TM_TM_CH_SEL;
	buf[1] |= sensor->btm_ch << ADC_TM_TM_CH_SEL_MASK_SHIFT;
	buf[1] &= ~ADC_TM_MEAS_INT_SEL;
	buf[1] |= sensor->meas_time << ADC_TM_MEAS_INT_SEL_MASK_SHIFT;

	/* Set calibration select, hw_settle delay */
	buf[2] &= ~ADC_TM_CTL_DEC_RATIO_MASK;
	buf[2] |= sensor->decimation << ADC_TM_CTL_DEC_RATIO_SHIFT;
	buf[2] &= ~ADC_TM_CTL_CAL_SEL;
	buf[2] |= sensor->cal_sel << ADC_TM_CTL_CAL_SEL_MASK_SHIFT;

	buf[3] = sensor->fast_avg_samples | ADC_TM_FAST_AVG_EN;

	buf[4] = sensor->adc_ch;

	buf[5] = sensor->hw_settle_time;

	mask = lower_32_bits(sensor->low_thr_voltage);
	buf[9] = ADC_TM_LOWER_MASK(mask);
	buf[10] = ADC_TM_UPPER_MASK(mask);

	mask = lower_32_bits(sensor->high_thr_voltage);
	buf[11] = ADC_TM_LOWER_MASK(mask);
	buf[12] = ADC_TM_UPPER_MASK(mask);

	buf[13] = (sensor->meas_en | sensor->high_thr_en << 1 |
				sensor->low_thr_en);

	ret = adc_tm_write_reg(chip, ADC_TM_SID, buf, 14);
	if (ret < 0)
		pr_err("adc-tm block write failed with %d\n", ret);

	return ret;
}

int adc_tm7_set_trip_temp(void *data, int low_temp, int high_temp)
{
	struct adc_tm_sensor *sensor = data;
	struct adc_tm_chip *chip;
	struct adc_tm_config tm_config;
	int ret;

	if (!sensor)
		return -EINVAL;

	pr_debug("%s:low_temp(mdegC):%d, high_temp(mdegC):%d\n", __func__,
							low_temp, high_temp);

	chip = sensor->chip;
	tm_config.high_thr_temp = tm_config.low_thr_temp = 0;
	if (high_temp != INT_MAX)
		tm_config.high_thr_temp = high_temp;
	if (low_temp > -INT_MAX)
		tm_config.low_thr_temp = low_temp;


	pr_debug("requested a low temp- %d and high temp- %d\n",
			tm_config.low_thr_temp, tm_config.high_thr_temp);
	adc_tm_scale_therm_voltage_100k_adc7(&tm_config);

	pr_debug("high_thr:0x%llx, low_thr:0x%llx\n",
		tm_config.high_thr_voltage, tm_config.low_thr_voltage);

	mutex_lock(&chip->adc_mutex_lock);

	if (high_temp != INT_MAX) {
		sensor->low_thr_voltage = tm_config.low_thr_voltage;
		sensor->low_thr_en = 1;
	} else
		sensor->low_thr_en = 0;

	if (low_temp > -INT_MAX) {
		sensor->high_thr_voltage = tm_config.high_thr_voltage;
		sensor->high_thr_en = 1;
	} else
		sensor->high_thr_en = 0;

	sensor->meas_en = sensor->high_thr_en || sensor->low_thr_en ? ADC_TM_MEAS_EN : 0;

	ret = adc_tm7_configure(sensor);
	if (ret < 0) {
		pr_err("Error during adc-tm configure:%d\n", ret);
		goto fail;
	}

	ret = adc_tm7_conv_req(chip);
	if (ret < 0) {
		pr_err("Error enabling adc-tm with %d\n", ret);
		goto fail;
	}

fail:
	mutex_unlock(&chip->adc_mutex_lock);

	return ret;
}

static irqreturn_t adc_tm7_handler(int irq, void *data)
{
	struct adc_tm_chip *chip = data;
	u8 status_low, status_high, buf[16], val;
	int ret, i;

	ret = adc_tm_read_reg(chip, ADC_TM_STATUS_LOW_CLR, &status_low, 1);
	if (ret < 0) {
		pr_err("adc-tm read status low failed with %d\n", ret);
		goto handler_end;
	}

	ret = adc_tm_read_reg(chip, ADC_TM_STATUS_HIGH_CLR, &status_high, 1);
	if (ret < 0) {
		pr_err("adc-tm read status high failed with %d\n", ret);
		goto handler_end;
	}

	ret = adc_tm_write_reg(chip, ADC_TM_STATUS_LOW_CLR, &status_low, 1);
	if (ret < 0) {
		pr_err("adc-tm clear status low failed with %d\n", ret);
		goto handler_end;
	}

	ret = adc_tm_write_reg(chip, ADC_TM_STATUS_HIGH_CLR, &status_high, 1);
	if (ret < 0) {
		pr_err("adc-tm clear status high failed with %d\n", ret);
		goto handler_end;
	}

	val = BIT(0);
	ret = adc_tm_write_reg(chip, ADC_TM_DATA_HOLD_CTL, &val, 1);
	if (ret < 0) {
		pr_err("adc-tm set hold failed with %d\n", ret);
		goto handler_end;
	}

	ret = adc_tm_read_reg(chip, ADC_TM_Mn_DATA0(0), buf, sizeof(buf));
	val = 0;
	if (adc_tm_write_reg(chip, ADC_TM_DATA_HOLD_CTL, &val, 1) || ret)
		goto handler_end;

	for (i = 0; i < chip->dt_channels; i++) {
		struct adc_tm_sensor *s = &chip->sensor[i];
		u16 code = (buf[2 * i + 1] << 8) | buf[2 * i];

		mutex_lock(&chip->adc_mutex_lock);
		if (!s->meas_en ||
		    !((s->low_thr_en && (status_low & BIT(i))) ||
		      (s->high_thr_en && (status_high & BIT(i))))) {
			mutex_unlock(&chip->adc_mutex_lock);
			continue;
		}
		s->last_temp = therm_fwd_scale_adc7(code);
		s->last_temp_set = s->last_temp != -EINVAL;
		mutex_unlock(&chip->adc_mutex_lock);
		thermal_zone_device_update(s->tzd, THERMAL_TRIP_VIOLATED);
	}

handler_end:
	return IRQ_HANDLED;
}

static void adc_tm7_disable_wake(void *data)
{
	disable_irq_wake((unsigned long)data);
}

int adc_tm7_register_interrupts(struct adc_tm_chip *chip)
{
	struct platform_device *pdev;
	int ret, irq;

	if (!chip)
		return -EINVAL;

	pdev = to_platform_device(chip->dev);

	irq = platform_get_irq_byname(pdev, "threshold");
	if (irq < 0) {
		dev_err(&pdev->dev, "failed to get irq %s\n",
			"threshold");
		return irq;
	}

	ret = devm_request_threaded_irq(&pdev->dev, irq, NULL,
			adc_tm7_handler,
			IRQF_TRIGGER_RISING | IRQF_ONESHOT,
			"threshold", chip);
	if (ret) {
		dev_err(&pdev->dev, "failed to get irq %s\n",
				"threshold");
		return ret;
	}

	if (!enable_irq_wake(irq))
		return devm_add_action_or_reset(chip->dev, adc_tm7_disable_wake,
						(void *)(unsigned long)irq);
	return 0;
}

int adc_tm7_init(struct adc_tm_chip *chip, uint32_t dt_chans)
{
	u8 channels_available;
	int ret;

	ret = adc_tm_read_reg(chip, ADC_TM_NUM_BTM_CHAN,
			&channels_available, 1);
	if (ret < 0) {
		pr_err("read failed for BTM channels\n");
		return ret;
	}

	if (dt_chans > channels_available) {
		pr_err("Number of nodes greater than channels supported:%d\n",
							channels_available);
		return -EINVAL;
	}

	mutex_init(&chip->adc_mutex_lock);

	return ret;
}

void adc_tm7_shutdown(void *data)
{
	struct adc_tm_chip *chip = data;
	u8 value = 0;

	mutex_lock(&chip->adc_mutex_lock);
	adc_tm_write_reg(chip, ADC_TM_EN_CTL1, &value, 1);
	value = ADC_TM_CONV_REQ_EN;
	adc_tm_write_reg(chip, ADC_TM_CONV_REQ, &value, 1);
	mutex_unlock(&chip->adc_mutex_lock);
}
