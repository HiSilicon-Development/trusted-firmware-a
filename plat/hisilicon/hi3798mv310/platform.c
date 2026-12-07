/* SPDX-License-Identifier: BSD-3-Clause */
#include <stdint.h>

#include <arch_helpers.h>
#include <bl31/bl31.h>
#include <common/debug.h>
#include <drivers/arm/gicv2.h>
#include <drivers/arm/pl011.h>
#include <drivers/generic_delay_timer.h>
#include <lib/mmio.h>
#include <lib/xlat_tables/xlat_tables_v2.h>
#include <plat/common/platform.h>

#include <platform_def.h>
#include "mv310_private.h"

static entry_point_info_t linux_ep;
static console_t console;
static const unsigned char topology[] = {
	PLATFORM_CLUSTER_COUNT,
	PLATFORM_CORE_COUNT,
};
static unsigned int target_masks[PLATFORM_CORE_COUNT];
static const gicv2_driver_data_t gic_data = {
	.gicd_base = MV310_GICD,
	.gicc_base = MV310_GICC,
	.target_masks = target_masks,
	.target_masks_num = ARRAY_SIZE(target_masks),
};

const unsigned char *plat_get_power_domain_tree_desc(void)
{
	return topology;
}

int plat_core_pos_by_mpidr(u_register_t mpidr)
{
	unsigned int core = mpidr & MPIDR_CPU_MASK;

	if ((mpidr & MPIDR_AFFINITY_MASK & ~MPIDR_CPU_MASK) != 0U ||
	    core >= PLATFORM_CORE_COUNT) {
		return -1;
	}
	return (int)core;
}

unsigned int plat_get_syscnt_freq2(void)
{
	return MV310_COUNTER_HZ;
}

entry_point_info_t *bl31_plat_get_next_image_ep_info(uint32_t type)
{
	return (type == NON_SECURE) ? &linux_ep : NULL;
}

void bl31_early_platform_setup2(u_register_t arg0, u_register_t arg1,
				u_register_t arg2, u_register_t arg3)
{
	if (console_pl011_register(MV310_UART0, 0, 0, &console) == 0) {
		panic();
	}
	SET_PARAM_HEAD(&linux_ep, PARAM_EP, VERSION_1, 0);
	SET_SECURITY_STATE(linux_ep.h.attr, NON_SECURE);
	linux_ep.pc = MV310_IMAGE_BASE;
	linux_ep.spsr = SPSR_64(MODE_EL2, MODE_SP_ELX, DISABLE_ALL_EXCEPTIONS);
	linux_ep.args.arg0 = MV310_DTB_BASE;
	NOTICE("Hi3798MV310 TF-A BL31 (PSCI 1.1)\n");
}

void bl31_plat_arch_setup(void)
{
	mmap_add_region(BL31_BASE, BL31_BASE, BL31_LIMIT - BL31_BASE,
			MT_MEMORY | MT_RW | MT_SECURE);
	mmap_add_region(BL_CODE_BASE, BL_CODE_BASE, BL_CODE_END - BL_CODE_BASE,
			MT_CODE | MT_SECURE);
	mmap_add_region(MV310_MMIO_BASE, MV310_MMIO_BASE, MV310_MMIO_SIZE,
			MT_DEVICE | MT_RW | MT_SECURE);
#if USE_COHERENT_MEM
	mmap_add_region(BL_COHERENT_RAM_BASE, BL_COHERENT_RAM_BASE,
			BL_COHERENT_RAM_END - BL_COHERENT_RAM_BASE,
			MT_DEVICE | MT_RW | MT_SECURE);
#endif
	init_xlat_tables();
	enable_mmu_el3(0);
}

/* Route all GICv2 interrupts to non-secure Group 1 for Linux ownership. */
void mv310_enable_gic_cpu(void)
{
	mmio_write_32(MV310_GICD + 0x080U, UINT32_MAX);
	mmio_write_32(MV310_GICD + 0x100U, 0xffffU);
	mmio_write_32(MV310_GICC + 0x008U, 0U);
	mmio_write_32(MV310_GICC + 0x01cU, 0U);
	mmio_write_32(MV310_GICC + 0x004U, 0x80U);
	mmio_write_32(MV310_GICC, 0x1e7U);
	dsbsy();
}

void bl31_platform_setup(void)
{
	unsigned int words;

	generic_delay_timer_init();
	gicv2_driver_init(&gic_data);
	mmio_write_32(MV310_GICD, 0U);
	words = (mmio_read_32(MV310_GICD + 4U) & 0x1fU) + 1U;
	for (unsigned int i = 0U; i < words; i++) {
		mmio_write_32(MV310_GICD + 0x080U + 4U * i, UINT32_MAX);
		mmio_write_32(MV310_GICD + 0x280U + 4U * i, UINT32_MAX);
		mmio_write_32(MV310_GICD + 0x380U + 4U * i, UINT32_MAX);
	}
	mmio_write_32(MV310_GICD, 3U);
	mv310_enable_gic_cpu();
}

void bl31_plat_runtime_setup(void)
{
	write_cntvoff_el2(0);
}
