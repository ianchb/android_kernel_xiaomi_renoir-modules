/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef _LINUX_USB_RENOIR_DWC3_GSI_H
#define _LINUX_USB_RENOIR_DWC3_GSI_H

#include <linux/types.h>

struct usb_gadget;

bool renoir_dwc3_gsi_supported(struct usb_gadget *gadget);

#endif
