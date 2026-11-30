# SPDX-License-Identifier: GPL-2.0-only
ccflags-y += -I$(src)/vidc

msm-vidc-objs := vidc/msm_v4l2_vidc.o \
                vidc/msm_vidc_compat.o \
                vidc/msm_vidc_platform.o \
                vidc/msm_vidc_common.o \
                vidc/msm_vidc.o \
                vidc/msm_vdec.o \
                vidc/msm_venc.o \
                vidc/msm_smem.o \
                vidc/msm_vidc_debug.o \
                vidc/msm_vidc_res_parse.o \
                vidc/hfi_common.o \
                vidc/hfi_iris2.o \
                vidc/hfi_response_handler.o \
                vidc/hfi_packetization.o \
                vidc/vidc_hfi.o \
                vidc/msm_vidc_clocks.o \
                vidc/msm_vidc_bus_iris2.o \
                vidc/msm_vidc_buffer_calculations.o

obj-m := msm-vidc.o

