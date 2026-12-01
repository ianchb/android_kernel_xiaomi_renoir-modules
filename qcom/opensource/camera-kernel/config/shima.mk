# Settings for compiling shima camera architecture

# Localized KCONFIG settings
CONFIG_SPECTRA_ISP := y
CONFIG_SPECTRA_ICP := y
CONFIG_SPECTRA_JPEG := y
CONFIG_SPECTRA_SENSOR := y

# Flags to pass into C preprocessor
ccflags-y += -DCAM_SHIMA_LEGACY_ABI
ccflags-y += -DCONFIG_MSM_GLOBAL_SYNX_MODULE=1
ccflags-y += -I$(CAMERA_KERNEL_ROOT)/../renoir-cvp/synx -I$(CAMERA_KERNEL_ROOT)/../renoir-cvp/include
ifneq ($(RENOIR_GKI),y)
override KBUILD_EXTRA_SYMBOLS += $(CAMERA_KERNEL_ROOT)/../renoir-cvp/Module.symvers
endif
ccflags-y += -DCONFIG_SPECTRA_ISP=1
ccflags-y += -DCONFIG_SPECTRA_ICP=1
ccflags-y += -DCONFIG_SPECTRA_JPEG=1
ccflags-y += -DCONFIG_SPECTRA_SENSOR=1
