/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * Normalize DVB-IP1002 Fastboot APLL state from 1596 MHz to 1200 MHz while
 * CPU0 is alone at EL3 with DAIF masked, keeping selector 0 active so Linux
 * cpufreq can subsequently retune the same APLL.
 */
#include <stdint.h>

#include <arch_helpers.h>
#include <common/debug.h>
#include <lib/mmio.h>

#include <platform_def.h>

#define APLL_TUNE_INT		U(0x1a4)
#define APLL_TUNE_FRAC		U(0x1a8)
#define APLL_TUNE_STEP_INT	U(0x1ac)
#define APLL_TUNE_STEP_FRAC	U(0x1b0)
#define APLL_TUNE_CTRL		U(0x1b4)
#define APLL_TUNE_STATUS	U(0x294)
#define CPU_PWM			UL(0xf8a23018)
#define SYS_COUNTER_CTRL	UL(0xf8bb0000)
#define SYS_COUNTER_ENABLE	UL(0xf8bb0020)

static void __dead2 apll_halt(void)
{
	for (;;) {
		wfi();
	}
}

void dvbip_normalize_cpu_apll_1200(void)
{
	const uintptr_t crg = DVBIP_CRG;
	uint32_t crg18 = mmio_read_32(crg + 0x48);
	uint32_t cfg0 = mmio_read_32(crg + 0x00);
	uint32_t cfg1 = mmio_read_32(crg + 0x04);
	uint32_t tune_int = mmio_read_32(crg + APLL_TUNE_INT);
	uint32_t tune_frac = mmio_read_32(crg + APLL_TUNE_FRAC);
	uint32_t step_int = mmio_read_32(crg + APLL_TUNE_STEP_INT);
	uint32_t step_frac = mmio_read_32(crg + APLL_TUNE_STEP_FRAC);
	uint32_t tune_ctrl = mmio_read_32(crg + APLL_TUNE_CTRL);
	uint32_t status = mmio_read_32(crg + APLL_TUNE_STATUS);
	uint32_t pwm = mmio_read_32(CPU_PWM);

	NOTICE("IP1002 APLL normalize before CRG18=0x%08x CFG0=0x%08x CFG1=0x%08x "
	       "CTRL=0x%08x STATUS=0x%08x CPU_PWM=0x%08x\n",
	       crg18, cfg0, cfg1, tune_ctrl, status, pwm);

	/* Strict zero-write halt on any unexpected Fastboot clock state. */
	if (crg18 != 0x600U || cfg0 != 0x12000000U || cfg1 != 0x0800210aU ||
	    tune_ctrl != 1U || status != 0U ||
	    mmio_read_32(SYS_COUNTER_CTRL) != 0x103U ||
	    mmio_read_32(SYS_COUNTER_ENABLE) != 1U) {
		ERROR("IP1002 APLL initial-state mismatch; zero clock writes, halted\n");
		apll_halt();
	}

	/* Re-read to ensure inherited state is stable. */
	if (mmio_read_32(crg + 0x48) != crg18 ||
	    mmio_read_32(crg + 0x00) != cfg0 ||
	    mmio_read_32(crg + 0x04) != cfg1 ||
	    mmio_read_32(crg + APLL_TUNE_INT) != tune_int ||
	    mmio_read_32(crg + APLL_TUNE_FRAC) != tune_frac ||
	    mmio_read_32(crg + APLL_TUNE_STEP_INT) != step_int ||
	    mmio_read_32(crg + APLL_TUNE_STEP_FRAC) != step_frac ||
	    mmio_read_32(crg + APLL_TUNE_CTRL) != tune_ctrl ||
	    mmio_read_32(crg + APLL_TUNE_STATUS) != status) {
		ERROR("IP1002 APLL unstable inherited state; zero clock writes, halted\n");
		apll_halt();
	}

	uint32_t postdiv1 = (cfg0 >> 24) & 0x7U;
	uint32_t postdiv2 = (cfg0 >> 28) & 0x7U;
	uint32_t refdiv = (cfg1 >> 12) & 0x3fU;
	uint32_t target = postdiv1 * postdiv2 * refdiv * 50U;
	if (target != 0xc8U) {
		ERROR("IP1002 APLL unexpected divider product 0x%x; halted\n", target);
		apll_halt();
	}

	uint32_t new_int = (tune_int & ~0xfffU) | target;
	uint32_t new_frac = tune_frac & ~0x00ffffffU;
	uint32_t new_step_int = (step_int & ~0xfffU) | 1U;
	uint32_t new_step_frac = step_frac & ~0x00ffffffU;
	uint32_t pre_ctrl = (tune_ctrl | 0x4U) & ~0x8U;

	mmio_write_32(crg + APLL_TUNE_INT, new_int);
	mmio_write_32(crg + APLL_TUNE_FRAC, new_frac);
	mmio_write_32(crg + APLL_TUNE_STEP_INT, new_step_int);
	mmio_write_32(crg + APLL_TUNE_STEP_FRAC, new_step_frac);
	mmio_write_32(crg + APLL_TUNE_CTRL, pre_ctrl);
	dsbsy();

	if (mmio_read_32(crg + APLL_TUNE_INT) != new_int ||
	    mmio_read_32(crg + APLL_TUNE_FRAC) != new_frac ||
	    mmio_read_32(crg + APLL_TUNE_STEP_INT) != new_step_int ||
	    mmio_read_32(crg + APLL_TUNE_STEP_FRAC) != new_step_frac ||
	    mmio_read_32(crg + APLL_TUNE_CTRL) != pre_ctrl ||
	    mmio_read_32(crg + APLL_TUNE_STATUS) != 0U) {
		ERROR("IP1002 APLL pre-trigger verify failed; restoring snapshot\n");
		mmio_write_32(crg + APLL_TUNE_INT, tune_int);
		mmio_write_32(crg + APLL_TUNE_FRAC, tune_frac);
		mmio_write_32(crg + APLL_TUNE_STEP_INT, step_int);
		mmio_write_32(crg + APLL_TUNE_STEP_FRAC, step_frac);
		mmio_write_32(crg + APLL_TUNE_CTRL, tune_ctrl);
		dsbsy();
		apll_halt();
	}

	uint32_t live_ctrl = pre_ctrl | 0x8U;
	mmio_write_32(crg + APLL_TUNE_CTRL, live_ctrl);
	dsbsy();

	uint64_t deadline = read_cntpct_el0() + 2400000ULL;
	int reached = 0;
	do {
		status = mmio_read_32(crg + APLL_TUNE_STATUS);
		if (!(status & BIT_32(13)) && ((status & 0xfffU) == target)) {
			reached = 1;
			break;
		}
	} while (read_cntpct_el0() < deadline);

	if (!reached ||
	    mmio_read_32(crg + APLL_TUNE_INT) != new_int ||
	    mmio_read_32(crg + APLL_TUNE_FRAC) != new_frac ||
	    mmio_read_32(crg + APLL_TUNE_STEP_INT) != new_step_int ||
	    mmio_read_32(crg + APLL_TUNE_STEP_FRAC) != new_step_frac ||
	    mmio_read_32(crg + APLL_TUNE_CTRL) != live_ctrl ||
	    mmio_read_32(crg + 0x48) != crg18 ||
	    mmio_read_32(crg + 0x00) != cfg0 ||
	    mmio_read_32(crg + 0x04) != cfg1) {
		ERROR("IP1002 APLL transaction failed STATUS=0x%08x; attempting rollback\n", status);
		if (!(status & BIT_32(13))) {
			uint32_t orig_fbdiv = cfg1 & 0xfffU;
			mmio_write_32(crg + APLL_TUNE_INT, (tune_int & ~0xfffU) | orig_fbdiv);
			mmio_write_32(crg + APLL_TUNE_FRAC, new_frac);
			mmio_write_32(crg + APLL_TUNE_STEP_INT, new_step_int);
			mmio_write_32(crg + APLL_TUNE_STEP_FRAC, new_step_frac);
			mmio_write_32(crg + APLL_TUNE_CTRL, pre_ctrl);
			dsbsy();
			mmio_write_32(crg + APLL_TUNE_CTRL, live_ctrl);
			dsbsy();
			deadline = read_cntpct_el0() + 2400000ULL;
			while (read_cntpct_el0() < deadline) {
				status = mmio_read_32(crg + APLL_TUNE_STATUS);
				if (!(status & BIT_32(13)) && ((status & 0xfffU) == orig_fbdiv)) {
					mmio_write_32(crg + APLL_TUNE_INT, tune_int);
					mmio_write_32(crg + APLL_TUNE_FRAC, tune_frac);
					mmio_write_32(crg + APLL_TUNE_STEP_INT, step_int);
					mmio_write_32(crg + APLL_TUNE_STEP_FRAC, step_frac);
					mmio_write_32(crg + APLL_TUNE_CTRL, tune_ctrl);
					dsbsy();
					ERROR("IP1002 APLL rollback completed; halted\n");
					apll_halt();
				}
			}
		}
		ERROR("IP1002 APLL rollback failed; halted\n");
		apll_halt();
	}

	dsbsy();
	isb();
	NOTICE("IP1002 APLL normalized STATUS=0x%08x (1200 MHz)\n", status);
}
