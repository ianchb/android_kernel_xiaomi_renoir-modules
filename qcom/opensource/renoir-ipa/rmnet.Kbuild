# SPDX-License-Identifier: GPL-2.0-only
ccflags-y += -DRMNET_LA_PLATFORM -DCONFIG_IPA3_MODULE=1 -DCONFIG_IPC_LOGGING_MODULE=1
ccflags-y += -I$(RENOIR_IPA_INCLUDE) -I$(RENOIR_IPA_INCLUDE)/uapi -I$(RENOIR_VENDOR_INCLUDE)
obj-m += rmnet_core.o rmnet_ctl.o
rmnet_core-y := rmnet_config.o rmnet_handlers.o rmnet_descriptor.o rmnet_genl.o \
	rmnet_map_command.o rmnet_map_data.o rmnet_module.o rmnet_vnd.o \
	rmnet_ll.o rmnet_ll_ipa.o qmi_rmnet.o wda_qmi.o dfc_qmi.o dfc_qmap.o \
	rmnet_qmap.o rmnet_ll_qmap.o
rmnet_ctl-y := rmnet_ctl_client.o rmnet_ctl_ipa.o
