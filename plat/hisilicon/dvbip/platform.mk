# SPDX-License-Identifier: BSD-3-Clause

COLD_BOOT_SINGLE_CPU := 1
PROGRAMMABLE_RESET_ADDRESS := 1
PL011_GENERIC_UART := 1
ENABLE_SVE_FOR_NS := 0
CTX_INCLUDE_FPREGS := 1
ERRATA_A53_835769 := 1
ERRATA_A53_843419 := 1
ERRATA_A53_855873 := 1
ERRATA_A53_1530924 := 1

DVBIP := plat/hisilicon/dvbip
PLAT_INCLUDES := -I$(DVBIP)/include -Iplat/hisilicon/poplar/include

include drivers/arm/gic/v2/gicv2.mk
include lib/xlat_tables_v2/xlat_tables.mk

BL31_SOURCES += drivers/arm/pl011/aarch64/pl011_console.S \
                $(GICV2_SOURCES) \
                drivers/delay_timer/delay_timer.c \
                drivers/delay_timer/generic_delay_timer.c \
                lib/cpus/aarch64/cortex_a53.S \
                $(XLAT_TABLES_LIB_SRCS) \
                plat/common/plat_gicv2.c \
                plat/common/plat_psci_common.c \
                $(DVBIP)/reset.S \
                $(DVBIP)/platform.c \
                $(DVBIP)/advca.c \
                $(DVBIP)/sip.c

DVBIP_PRE_SMP_APLL_1200 ?= 0
$(eval $(call assert_boolean,DVBIP_PRE_SMP_APLL_1200))
$(eval $(call add_define,DVBIP_PRE_SMP_APLL_1200))
ifeq ($(DVBIP_PRE_SMP_APLL_1200),1)
BL31_SOURCES += $(DVBIP)/apll1200.c
endif

# Optional CVPM standby/poweroff controller (requires externally prepared C51
# and AArch32 warm-wake inputs via prepare-cvpm.py).
DVBIP_CVPM ?= 0
$(eval $(call assert_boolean,DVBIP_CVPM))
$(eval $(call add_define,DVBIP_CVPM))
ifeq ($(DVBIP_CVPM),1)
ifeq ($(wildcard $(DVBIP_CVPM_INPUT)/cvpm-c51.inc),)
$(error run prepare-cvpm.py and set DVBIP_CVPM_INPUT to its output directory)
endif
ifeq ($(wildcard $(DVBIP_CVPM_INPUT)/cvpm-wake32.inc),)
$(error missing cvpm-wake32.inc in DVBIP_CVPM_INPUT)
endif
PLAT_INCLUDES += -I$(DVBIP_CVPM_INPUT)
BL31_SOURCES += $(DVBIP)/cvpm.c $(DVBIP)/cvpm-resume.S
endif
