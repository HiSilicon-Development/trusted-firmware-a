/* SPDX-License-Identifier: BSD-3-Clause */
#include <stdint.h>

#include <arch_helpers.h>
#include <bl31/bl31.h>
#include <common/debug.h>
#include <drivers/arm/gicv2.h>
#include <drivers/arm/pl011.h>
#include <drivers/delay_timer.h>
#include <drivers/generic_delay_timer.h>
#include <lib/mmio.h>
#include <lib/psci/psci.h>
#include <lib/spinlock.h>
#include <lib/xlat_tables/xlat_tables_v2.h>
#include <plat/common/platform.h>

#include <platform_def.h>

#if DVBIP_CVPM
#include "cvpm.h"
#endif

#if DVBIP_PRE_SMP_APLL_1200
void dvbip_normalize_cpu_apll_1200(void);
#endif

static entry_point_info_t linux_ep;
static console_t console;
static uintptr_t secondary_entry;
static spinlock_t cpu_reset_lock;
static const unsigned char topology[] = { PLATFORM_CLUSTER_COUNT, PLATFORM_CORE_COUNT };
static unsigned int target_masks[PLATFORM_CORE_COUNT];
static const gicv2_driver_data_t gic_data = {
	.gicd_base = DVBIP_GICD,
	.gicc_base = DVBIP_GICC,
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

	if ((mpidr & MPIDR_AFFINITY_MASK & ~MPIDR_CPU_MASK) != 0 ||
	    core >= PLATFORM_CORE_COUNT) {
		return -1;
	}
	return core;
}

unsigned int plat_get_syscnt_freq2(void)
{
	return DVBIP_COUNTER_HZ;
}

entry_point_info_t *bl31_plat_get_next_image_ep_info(uint32_t type)
{
	return type == NON_SECURE ? &linux_ep : NULL;
}

void bl31_early_platform_setup2(u_register_t arg0, u_register_t arg1,
				u_register_t arg2, u_register_t arg3)
{
	if (console_pl011_register(DVBIP_UART0, 0, 0, &console) == 0) {
		panic();
	}
	SET_PARAM_HEAD(&linux_ep, PARAM_EP, VERSION_1, 0);
	SET_SECURITY_STATE(linux_ep.h.attr, NON_SECURE);
	linux_ep.pc = DVBIP_IMAGE_BASE;
	linux_ep.spsr = SPSR_64(MODE_EL2, MODE_SP_ELX, DISABLE_ALL_EXCEPTIONS);
	linux_ep.args.arg0 = DVBIP_DTB_BASE;
#if DVBIP_CVPM
	NOTICE("DVB-IP Hi3798CV200 TF-A BL31 (PSCI + CVPM + ADVCA)\n");
#else
	NOTICE("DVB-IP Hi3798CV200 TF-A BL31 (PSCI + ADVCA)\n");
#endif
}

void bl31_plat_arch_setup(void)
{
	mmap_add_region(BL31_BASE, BL31_BASE, BL31_LIMIT - BL31_BASE,
			MT_MEMORY | MT_RW | MT_SECURE);
	mmap_add_region(BL_CODE_BASE, BL_CODE_BASE, BL_CODE_END - BL_CODE_BASE,
			MT_CODE | MT_SECURE);
	mmap_add_region(DVBIP_MMIO_BASE, DVBIP_MMIO_BASE, DVBIP_MMIO_SIZE,
			MT_DEVICE | MT_RW | MT_SECURE);
#if USE_COHERENT_MEM
	mmap_add_region(BL_COHERENT_RAM_BASE, BL_COHERENT_RAM_BASE,
			BL_COHERENT_RAM_END - BL_COHERENT_RAM_BASE,
			MT_DEVICE | MT_RW | MT_SECURE);
#endif
	init_xlat_tables();
	enable_mmu_el3(0);
}

/* CV200 baseline: Linux owns every interrupt, no secure IRQ sources. */
static void cv200_enable_gic_cpu(void)
{
	mmio_write_32(DVBIP_GICD + 0x080, UINT32_MAX);
	mmio_write_32(DVBIP_GICD + 0x100, 0xffff);
	mmio_write_32(DVBIP_GICC + 0x008, 0);
	mmio_write_32(DVBIP_GICC + 0x01c, 0);
	mmio_write_32(DVBIP_GICC + 0x004, 0x80);
	mmio_write_32(DVBIP_GICC, 0x1e7);
	dsbsy();
}

void bl31_platform_setup(void)
{
	unsigned int words;

	generic_delay_timer_init();
	/* Expose CV200 IR peripheral to non-secure Linux without altering
	 * boot authentication, DDRC, or TZASC security policy. */
	mmio_write_32(0xf8a80010, 0xfff9ffff);
	dsbsy();
#if DVBIP_PRE_SMP_APLL_1200
	/* DVB-IP1002 Fastboot leaves APLL at 1596 MHz; normalize to 1200 MHz
	 * while CPU0 is alone at EL3 before releasing secondary cores. */
	dvbip_normalize_cpu_apll_1200();
#endif
	gicv2_driver_init(&gic_data);
	mmio_write_32(DVBIP_GICD, 0);
	words = (mmio_read_32(DVBIP_GICD + 4) & 0x1f) + 1;
	for (unsigned int i = 0; i < words; i++) {
		mmio_write_32(DVBIP_GICD + 0x080 + 4 * i, UINT32_MAX);
		mmio_write_32(DVBIP_GICD + 0x280 + 4 * i, UINT32_MAX);
		mmio_write_32(DVBIP_GICD + 0x380 + 4 * i, UINT32_MAX);
	}
	mmio_write_32(DVBIP_GICD, 3);
	cv200_enable_gic_cpu();
}

void bl31_plat_runtime_setup(void)
{
	write_cntvoff_el2(0);
}

static int cpu_on(u_register_t mpidr)
{
	int core = plat_core_pos_by_mpidr(mpidr);
	uint32_t reset, por, clock, safe_clock;

	if (core <= 0) {
		return PSCI_E_INVALID_PARAMS;
	}
	reset = BIT_32(core + 8);
	por = BIT_32(core + 12);
	/* PSCI serializes a target CPU, not the cluster-wide CRG/RVBAR. */
	spin_lock(&cpu_reset_lock);
	mmio_write_32(DVBIP_RVBAR, secondary_entry);
	mmio_setbits_32(DVBIP_AARCH_MODE, 0xf);
	clock = mmio_read_32(DVBIP_CPU_LP);
	safe_clock = (clock & ~0x407U) | 6U;
	mmio_write_32(DVBIP_CPU_LP, safe_clock);
	mmio_write_32(DVBIP_CPU_LP, safe_clock | BIT_32(10));
	dsbsy();
	mmio_setbits_32(DVBIP_CPU_RST, reset | por);
	dsbsy();
	udelay(1);
	mmio_clrbits_32(DVBIP_CPU_RST, por);
	dsbsy();
	mmio_clrbits_32(DVBIP_CPU_RST, reset);
	dsbsy();
	udelay(1);
	mmio_write_32(DVBIP_CPU_LP, clock & ~BIT_32(10));
	mmio_write_32(DVBIP_CPU_LP, clock);
	dsbsy();
	spin_unlock(&cpu_reset_lock);
	return PSCI_E_SUCCESS;
}

static int cpu_off_early(const psci_power_state_t *state)
{
	/* Keep CPU0 available as the resident boot/restart CPU. */
	return plat_my_core_pos() == 0 ? PSCI_E_DENIED : PSCI_E_SUCCESS;
}

static void cpu_off(const psci_power_state_t *state)
{
	/* TF-A finishes its OFF transition and parks the core via A53 WFI. */
	gicv2_cpuif_disable();
	dsbsy();
}

static void cpu_on_finish(const psci_power_state_t *state)
{
	cv200_enable_gic_cpu();
}

static int validate_ns_entry(uintptr_t entry)
{
	if (entry == 0 || (entry & 3) != 0 || entry >= DVBIP_DDR_LIMIT ||
	    (entry >= BL31_BASE && entry < BL31_LIMIT)) {
		return PSCI_E_INVALID_ADDRESS;
	}
	return PSCI_E_SUCCESS;
}

static void __dead2 system_reset(void)
{
	/* SP805 uses the existing CV200 reset route; no MCU or DDR retention. */
	mmio_setbits_32(DVBIP_WDT_GATE, BIT_32(0));
	mmio_write_32(DVBIP_WDT0 + 0xc00, 0x1acce551);
	mmio_write_32(DVBIP_WDT0 + 0x000, DVBIP_COUNTER_HZ / 10);
	mmio_write_32(DVBIP_WDT0 + 0x008, 3);
	dsbsy();
	for (;;) {
		wfi();
	}
}

static const plat_psci_ops_t psci_ops = {
	.pwr_domain_on = cpu_on,
	.pwr_domain_off_early = cpu_off_early,
	.pwr_domain_off = cpu_off,
	.pwr_domain_on_finish = cpu_on_finish,
	.validate_ns_entrypoint = validate_ns_entry,
	.system_reset = system_reset,
#if DVBIP_CVPM
	.system_off = dvbip_cvpm_system_off,
#endif
};

int plat_setup_psci_ops(uintptr_t entry, const plat_psci_ops_t **ops)
{
	secondary_entry = entry;
	flush_dcache_range((uintptr_t)&secondary_entry, sizeof(secondary_entry));
	*ops = &psci_ops;
	return 0;
}
