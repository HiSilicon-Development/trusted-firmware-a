/* SPDX-License-Identifier: BSD-3-Clause */
#include <stdint.h>

#include <arch_helpers.h>
#include <drivers/arm/gicv2.h>
#include <drivers/delay_timer.h>
#include <lib/mmio.h>
#include <lib/psci/psci.h>
#include <lib/spinlock.h>
#include <plat/common/platform.h>

#include <platform_def.h>
#include "mv310_private.h"

#define MV310_CPU_LP_TEMP_CLK	U(0x206)
#define MV310_CPU_LP_COMMIT_BIT	BIT_32(10)

static uintptr_t secondary_entry;
static spinlock_t cpu_reset_lock;

static int mv310_cpu_on(u_register_t mpidr)
{
	int core = plat_core_pos_by_mpidr(mpidr);
	uint32_t reset, por, clock;

	if (core <= 0) {
		return PSCI_E_INVALID_PARAMS;
	}

	reset = BIT_32(core + 8);
	por = BIT_32(core + 12);

	/* Serialize access to shared CRG CPU clock/reset and RVBAR registers. */
	spin_lock(&cpu_reset_lock);
	mmio_setbits_32(MV310_AARCH_MODE, 0xfU);
	mmio_write_32(MV310_RVBAR, (uint32_t)secondary_entry);
	dsbsy();

	/*
	 * Hi3798MV310 switches the cluster to a safe temporary clock
	 * (selector 6 with divider bit 9 set) while releasing POR and
	 * core reset on the target secondary CPU.
	 */
	clock = mmio_read_32(MV310_CPU_LP);
	mmio_write_32(MV310_CPU_LP, MV310_CPU_LP_TEMP_CLK);
	mmio_write_32(MV310_CPU_LP, MV310_CPU_LP_TEMP_CLK | MV310_CPU_LP_COMMIT_BIT);
	dsbsy();

	mmio_setbits_32(MV310_CPU_RST, reset | por);
	dsbsy();
	udelay(1);
	mmio_clrbits_32(MV310_CPU_RST, por);
	dsbsy();
	mmio_clrbits_32(MV310_CPU_RST, reset);
	dsbsy();
	udelay(1);

	mmio_write_32(MV310_CPU_LP, clock & ~MV310_CPU_LP_COMMIT_BIT);
	mmio_write_32(MV310_CPU_LP, clock);
	dsbsy();
	spin_unlock(&cpu_reset_lock);
	return PSCI_E_SUCCESS;
}

static int mv310_cpu_off_early(const psci_power_state_t *state)
{
	/* Keep CPU0 resident as the boot and system reset core. */
	return (plat_my_core_pos() == 0U) ? PSCI_E_DENIED : PSCI_E_SUCCESS;
}

static void mv310_cpu_off(const psci_power_state_t *state)
{
	gicv2_cpuif_disable();
	dsbsy();
}

static void mv310_cpu_on_finish(const psci_power_state_t *state)
{
	mv310_enable_gic_cpu();
}

static int mv310_validate_ns_entry(uintptr_t entry)
{
	if (entry == 0U || (entry & 3U) != 0U || entry >= MV310_DDR_LIMIT ||
	    (entry >= BL31_BASE && entry < BL31_LIMIT)) {
		return PSCI_E_INVALID_ADDRESS;
	}
	return PSCI_E_SUCCESS;
}

static void __dead2 mv310_system_reset(void)
{
	mmio_clrsetbits_32(MV310_WDT_GATE, BIT_32(4), BIT_32(0));
	udelay(1000);
	mmio_write_32(MV310_WDT0 + 0xc00U, 0x1acce551U);
	mmio_write_32(MV310_WDT0 + 0x000U, MV310_COUNTER_HZ / 10U);
	mmio_write_32(MV310_WDT0 + 0x008U, 3U);
	dsbsy();
	for (;;) {
		wfi();
	}
}

static const plat_psci_ops_t mv310_psci_ops = {
	.pwr_domain_on = mv310_cpu_on,
	.pwr_domain_off_early = mv310_cpu_off_early,
	.pwr_domain_off = mv310_cpu_off,
	.pwr_domain_on_finish = mv310_cpu_on_finish,
	.validate_ns_entrypoint = mv310_validate_ns_entry,
	.system_reset = mv310_system_reset,
};

int plat_setup_psci_ops(uintptr_t entry, const plat_psci_ops_t **ops)
{
	secondary_entry = entry;
	flush_dcache_range((uintptr_t)&secondary_entry, sizeof(secondary_entry));
	*ops = &mv310_psci_ops;
	return 0;
}
