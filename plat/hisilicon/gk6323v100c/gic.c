/* SPDX-License-Identifier: BSD-3-Clause */
#include <stdint.h>

#include <drivers/arm/gicv3.h>
#include <lib/mmio.h>
#include <plat/common/platform.h>

#include <platform_def.h>
#include "gk6323_private.h"

static uintptr_t gk6323_rdistif_base_addrs[PLATFORM_CORE_COUNT];

static unsigned int gk6323_mpidr_to_core_pos(u_register_t mpidr)
{
	return (unsigned int)plat_core_pos_by_mpidr(mpidr);
}

static const gicv3_driver_data_t gk6323_gic_data = {
	.gicd_base = GK6323_GICD,
	.gicr_base = GK6323_GICR,
	.rdistif_num = PLATFORM_CORE_COUNT,
	.rdistif_base_addrs = gk6323_rdistif_base_addrs,
	.mpidr_to_core_pos = gk6323_mpidr_to_core_pos,
};

static void gk6323_gicr_power_on(unsigned int core)
{
	uintptr_t pwrr = GK6323_GICR + (uintptr_t)core * GK6323_GICR_STRIDE +
			 GK6323_GICR_PWRR_OFF;

	mmio_write_32(pwrr, 0U);
	while ((mmio_read_32(pwrr) & GK6323_GICR_PWRR_ONGOING) != 0U) {
		;
	}
}

void gk6323_gic_driver_init(void)
{
	gicv3_driver_init(&gk6323_gic_data);
}

void gk6323_gic_init(void)
{
	unsigned int core = plat_my_core_pos();

	gk6323_gicr_power_on(core);
	gicv3_distif_init();
	gicv3_rdistif_init(core);
	gicv3_cpuif_enable(core);
}

void gk6323_gic_pcpu_init(void)
{
	unsigned int core = plat_my_core_pos();

	gk6323_gicr_power_on(core);
	gicv3_rdistif_init(core);
}

void gk6323_gic_cpuif_enable(void)
{
	gicv3_cpuif_enable(plat_my_core_pos());
}

void gk6323_gic_cpuif_disable(void)
{
	gicv3_cpuif_disable(plat_my_core_pos());
}
