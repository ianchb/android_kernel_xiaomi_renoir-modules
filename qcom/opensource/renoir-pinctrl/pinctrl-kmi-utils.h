/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef RENOIR_PINCTRL_KMI_UTILS_H
#define RENOIR_PINCTRL_KMI_UTILS_H
struct pinctrl_dev;
struct pinctrl_map;
void pinctrl_utils_free_map(struct pinctrl_dev *pctldev,
			   struct pinctrl_map *map, unsigned int num_maps);
int pinctrl_force_sleep(struct pinctrl_dev *pctldev);
int pinctrl_force_default(struct pinctrl_dev *pctldev);
#endif
