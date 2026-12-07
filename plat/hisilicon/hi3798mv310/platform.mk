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

MV310 := plat/hisilicon/hi3798mv310
PLAT_INCLUDES := -I$(MV310)/include -I$(MV310)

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
                $(MV310)/reset.S \
                $(MV310)/platform.c \
                $(MV310)/psci.c
