# SPDX-License-Identifier: BSD-3-Clause

ARM_ARCH_MAJOR := 8
ARM_ARCH_MINOR := 2
COLD_BOOT_SINGLE_CPU := 1
PROGRAMMABLE_RESET_ADDRESS := 1
HW_ASSISTED_COHERENCY := 1
USE_COHERENT_MEM := 0
PL011_GENERIC_UART := 1
ENABLE_SVE_FOR_NS := 0
CTX_INCLUDE_FPREGS := 1
INIT_UNUSED_NS_EL2 := 1
GICV3_SUPPORT_GIC600 := 1

GK6323 := plat/hisilicon/gk6323v100c
PLAT_INCLUDES := -I$(GK6323)/include -I$(GK6323)

include drivers/arm/gic/v3/gicv3.mk
include lib/xlat_tables_v2/xlat_tables.mk

BL31_SOURCES += drivers/arm/pl011/aarch64/pl011_console.S \
                $(GICV3_SOURCES) \
                drivers/delay_timer/delay_timer.c \
                drivers/delay_timer/generic_delay_timer.c \
                lib/cpus/aarch64/cortex_a55.S \
                $(XLAT_TABLES_LIB_SRCS) \
                plat/common/plat_gicv3.c \
                plat/common/plat_psci_common.c \
                $(GK6323)/reset.S \
                $(GK6323)/gic.c \
                $(GK6323)/platform.c \
                $(GK6323)/psci.c
