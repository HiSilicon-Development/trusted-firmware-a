/* SPDX-License-Identifier: BSD-3-Clause */
#ifndef PLATFORM_DEF_H
#define PLATFORM_DEF_H

#include <arch.h>
#include <lib/utils_def.h>
#include <plat/common/common_def.h>

#define PLATFORM_LINKER_FORMAT		"elf64-littleaarch64"
#define PLATFORM_LINKER_ARCH		aarch64
#define PLATFORM_STACK_SIZE		U(0x800)
#define PLATFORM_CORE_COUNT		U(4)
#define PLATFORM_CLUSTER_COUNT		U(1)
#define PLATFORM_MAX_CPUS_PER_CLUSTER	PLATFORM_CORE_COUNT
#define CACHE_WRITEBACK_SHIFT		U(6)
#define CACHE_WRITEBACK_GRANULE		(1 << CACHE_WRITEBACK_SHIFT)
#define PLAT_MAX_PWR_LVL		MPIDR_AFFLVL1
#define PLAT_MAX_RET_STATE		U(1)
#define PLAT_MAX_OFF_STATE		U(2)
#define PLAT_PHY_ADDR_SPACE_SIZE	(ULL(1) << 32)
#define PLAT_VIRT_ADDR_SPACE_SIZE	PLAT_PHY_ADDR_SPACE_SIZE
#define MAX_XLAT_TABLES			U(6)
#define MAX_MMAP_REGIONS		U(8)

/*
 * GK6323V100C memory map matching the Fastboot / A32-to-A64 BL31 handoff:
 * PA 0x0 publishes the bl31_params pointer when present; default fallbacks
 * point to Image at 0x02000000 and DTB at 0x00020000.
 */
#define GK6323_HANDOFF_PTR		UL(0x00000000)
#define GK6323_DTB_BASE			UL(0x00020000)
#define GK6323_IMAGE_BASE		UL(0x02000000)
#define BL31_BASE			UL(0x08020000)
#define BL31_LIMIT			UL(0x08220000)
#define GK6323_DDR_LIMIT		UL(0x80000000)
#define GK6323_MMIO_BASE		UL(0xf0000000)
#define GK6323_MMIO_SIZE		UL(0x0f000000)

/* GIC-600 distributor and per-core redistributors (128 KiB stride). */
#define GK6323_GICD			UL(0xf1000000)
#define GK6323_GICR			UL(0xf1040000)
#define GK6323_GICR_STRIDE		UL(0x00020000)
#define GK6323_GICR_PWRR_OFF		U(0x24)
#define GK6323_GICR_PWRR_ONGOING	BIT_32(3)

/* Cortex-A55 cluster power status and per-core reset control registers. */
#define GK6323_CPU_PWR_BASE		UL(0xf5040014)
#define GK6323_CPU_PWR_STRIDE		UL(0x1c)
#define GK6323_CPU_PWR_DOWN_STATE	U(3)
#define GK6323_CPU_CTRL_BASE		UL(0xf5810000)

/* CRG, watchdog, system control, UART0, and SMMU/AXI security slots. */
#define GK6323_CRG			UL(0xf8a22000)
#define GK6323_WDT_GATE			(GK6323_CRG + U(0x178))
#define GK6323_WDT0			UL(0xf8a2c000)
#define GK6323_SEC_ATTR			UL(0xf8a80010)
#define GK6323_SEC_ATTR_NS_VAL		U(0x3eb6f7bc)
#define GK6323_AARCH_MODE		UL(0xf8a80030)
#define GK6323_RVBAR			UL(0xf8a80034)
#define GK6323_UART0			UL(0xf8b00000)
#define GK6323_SMMU_SEC_BASE		UL(0xf8ca0820)
#define GK6323_SMMU_SEC_STRIDE		UL(0x40)
#define GK6323_SMMU_SEC_COUNT		U(4)
#define GK6323_SMMU_SEC_NS_BITS		U(0x00040040)

#define GK6323_COUNTER_HZ		U(24000000)

#endif /* PLATFORM_DEF_H */
