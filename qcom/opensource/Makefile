# SPDX-License-Identifier: GPL-2.0-only
# Android invokes this directory through TARGET_KERNEL_EXT_MODULES.
module_root := $(abspath ../..)
stage := $(abspath $(O))/renoir-modules
vendor_src := $(stage)/qcom/opensource
qti := $(abspath $(module_root)/../sm8550)
dt := $(abspath $(module_root)/../renoir-devicetrees/qcom/renoir)
module_args := M=$(vendor_src) RENOIR_GKI=y RENOIR_QTI_INCLUDE=$(qti)/include RENOIR_DT_INCLUDE=$(dt)/include

.PHONY: modules modules_install
modules:
	rm -rf $(stage)
	mkdir -p $(vendor_src) $(stage)/nxp $(stage)/drivers $(stage)/fs
	cp -a $(CURDIR)/. $(vendor_src)/
	cp -a $(module_root)/nxp/. $(stage)/nxp/
	cp -a $(KERNEL_SRC)/net/wireless/. $(vendor_src)/renoir-cfg80211/
	cp $(qti)/drivers/soc/qcom/sps/*.[ch] $(vendor_src)/renoir-sps/
	cp $(addprefix $(KERNEL_SRC)/drivers/mmc/host/,sdhci-msm.h cqhci-core.c cqhci-crypto.c cqhci.h) $(vendor_src)/renoir-sdhci/
	cp -a $(module_root)/kernel $(stage)/
	cp -a $(module_root)/drivers/. $(stage)/drivers/
	cp -a $(qti)/kernel/sched/walt/. $(stage)/kernel/sched/walt/
	ln -s $(qti)/include $(stage)/include
	ln -s $(KERNEL_SRC)/kernel/sched/sched.h $(stage)/kernel/sched/sched.h
	ln -s $(KERNEL_SRC)/fs/proc $(stage)/fs/proc
	ln -s $(KERNEL_SRC)/drivers/android $(stage)/drivers/android
	cp $(KERNEL_SRC)/drivers/soc/qcom/qmi_interface.c $(vendor_src)/qmi-helpers/qmi_interface.c
	$(MAKE) -C $(KERNEL_SRC) $(module_args) modules

modules_install:
	$(MAKE) -C $(KERNEL_SRC) $(module_args) INSTALL_MOD_DIR=extra/qcom/opensource CONFIG_MODULE_SIG_ALL= modules_install
