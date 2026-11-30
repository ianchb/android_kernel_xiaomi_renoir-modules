/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _RENOIR_MSM_GPIO_H
#define _RENOIR_MSM_GPIO_H

#include <linux/ioport.h>

bool msm_gpio_get_pin_address(unsigned int number, struct resource *res);

struct platform_device;
int msm_pinctrl_mpm_wake_set(struct platform_device *pdev,
			    unsigned int gpio, bool enable);

#endif
