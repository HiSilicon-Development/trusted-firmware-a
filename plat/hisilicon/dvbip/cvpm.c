/* SPDX-License-Identifier: GPL-2.0-only */
/* Board-side C51 protocol from DVB-IP hi3798cv200-pm.c. */
#include <stdint.h>

#include <arch_helpers.h>
#include <common/bl_common.h>
#include <common/debug.h>
#include <common/runtime_svc.h>
#include <lib/el3_runtime/context_mgmt.h>
#include <lib/psci/psci.h>
#include <lib/spinlock.h>
#include <plat/common/platform.h>

#include <platform_def.h>

#include "cvpm.h"

#define SYS 0xf8000000UL
#define CRG 0xf8a22000UL
#define PMC 0xf8a23000UL
#define MCU 0xf8400000UL
#define DATA (MCU + 0x7000)
#define START (MCU + 0xf000)
#define GICD 0xf1001000UL
#define GICC 0xf1002000UL
#define SIP 0xc2003798U
#define CVPM_MAGIC 0x4356504dU
#define CVPM_ABI 2U
#define CVPM_CAPS 7U
#define CORE_RESET_MASK 0xee00U
#define EINVAL 22
#define EACCES 13
#define EBUSY 16
#define EIO 5
#define ENODATA 61
#define EOPNOTSUPP 95
#define ETIMEDOUT 110

typedef uint32_t u32;
typedef uint64_t u64;

static inline u32 rd(u64 a) { return *(volatile u32 *)a; }
static inline void barrier(void) { __asm__ volatile("dsb sy" ::: "memory"); }
static inline void wr(u64 a, u32 v) { *(volatile u32 *)a = v; barrier(); }
static void fatal(void) __attribute__((noreturn));
static void fatal(void) { for (;;) __asm__ volatile("wfi" ::: "memory"); }

/* Retained BL31 data; PSCI remains the only owner of CPU/domain state. */
static spinlock_t cvpm_lock;
static uintptr_t resume_pc;
static u32 armed, off_armed, owned, sleeping, wake_valid;
static u32 irlo, irhi, timeout, enabled;
static u32 ca_chip, ca_vendor;
static u32 wake[4];
static u32 saved_gen[11];
static u32 pwm[2], pll[7][2], pll_locks, cpu_clock, bus_clock, ddr_timer;
static u32 ir_access;
static u32 saved_svb;
static u32 gic_words, gic_ctlr, gicc[4], gic_sgi[4];
static u32 gic_group[32], gic_enable[32], gic_pending[32], gic_active[32];
static u32 gic_priority[256], gic_target[256], gic_config[64];
static const u32 pll_offset[7] = {0x00, 0x08, 0x10, 0x20, 0x28, 0x30, 0x38};
static const u32 c51_code[] = {
#include "cvpm-c51.inc"
};

CASSERT(sizeof(c51_code) == 21468, incorrect_c51_image_size);

static int valid_entry(u64 v)
{
	return v && !(v & 3) && v < DVBIP_DDR_LIMIT &&
	       (v < BL31_BASE || v >= BL31_LIMIT);
}
static void delay_us(u32 us)
{
	u64 a, b;
	__asm__ volatile("mrs %0, cntpct_el0" : "=r"(a));
	do { __asm__ volatile("mrs %0, cntpct_el0" : "=r"(b)); }
	while (b - a < (u64)us * 24);
}
static int wait_mask(u64 a, u32 mask, u32 value)
{
	for (u32 n = 0; n < 10000; n++) {
		if ((rd(a) & mask) == value) return 0;
		delay_us(10);
	}
	return -ETIMEDOUT;
}
static int interrupt_pending(void)
{
	u64 pending;
	__asm__ volatile("mrs %0, isr_el1" : "=r"(pending));
	return pending != 0;
}
static int hardware_quiescent(void)
{
	/* CV200 CRG22 request and CRG85 acknowledgement must agree. */
	if (((rd(CRG + 0x154) >> 12) & 3) != (rd(CRG + 0x58) & 3)) return 0;
	/* Linux rebuilds its GIC CPU interface, not an interrupted priority
	 * stack. Never power down with a secure or non-secure APR to preserve. */
	for (u32 n = 0; n < 4; n++)
		if (rd(GICC + 0xd0 + n * 4) || rd(GICC + 0xe0 + n * 4)) return 0;
	return !interrupt_pending();
}
static int security(void)
{
	/* Read the BSP CA identity layout, never turn an unknown value into a
	 * non-CA development chip. No fuse, security lock or key register writes.
	 */
	u32 a = rd(0xf8ab0128), b = rd(0xf8ab0060);
	int legacy = a == 0x2a13c812 || a == 0x6edbe953;
	int nocs = b == 0x2a13c812 || b == 0x6edbe953;
	if ((!legacy && !nocs) || (legacy && nocs && a != b)) return -EACCES;
	ca_chip = (legacy ? a : b) == 0x6edbe953;
	ca_vendor = ca_chip ? rd(legacy ? 0xf8ab012c : 0xf8ab00f0) & 255 : 0;
	if (rd(legacy ? 0xf8a90144 : 0xf8ab4108) & 3) return -EACCES;
	if (rd(0xf8ab0080) & 0x10) return -EACCES; /* DDR wake disabled */
	/* A running authenticated runtime-check policy must not be silently
	 * replaced by newly invented vectors or by suppressing the check flag.
	 */
	if (rd(0xf8ab0084) & 0x100000) return -EOPNOTSUPP;
	/* NAGRA's C51 branch intentionally skips DDRPHY save/selfrefresh; its
	 * OEM preparation is not the generic CV200 path. Vendor7 may select
	 * VERIMATRIX_ULTRA's different image/TEE service; identity alone cannot
	 * authorize selecting the non-Ultra image.
	 */
	if (ca_chip) {
		switch (ca_vendor) {
		case 2: case 3: case 5: case 6: case 8: case 0xb: case 0xc: case 0xe:
			break;
		default: return -EOPNOTSUPP;
		}
	}
	return 0;
}
static int load_mcu(void)
{
	int rc = security();
	if (rc) return rc;
	if (rd(START)) return -EBUSY;
	for (u32 n = 0; n < sizeof(c51_code) / sizeof(c51_code[0]); n++)
		wr(MCU + n * 4, c51_code[n]);
	for (u32 n = 0; n < sizeof(c51_code) / sizeof(c51_code[0]); n++)
		if (rd(MCU + n * 4) != c51_code[n]) return -EIO;
	owned = 1;
	return 0;
}
/* BSP ddr_wakeup_check/main.c + hash.c protocol, with bounded waits and
 * checked errors. This is SHA1, not HMAC/key-ladder access. The five raw
 * digest-register words preserve exactly the BSP/BootROM byte convention.
 */
static int prepare_wake_hash(void)
{
	if (!ca_chip || !(rd(0xf8ab0084) & (1U << 24))) return 0;
	u64 h = 0xf9a10000;
	u32 old = rd(CRG + 0xc4), digest[5];
	if ((old & 1) && !(rd(h + 8) & 1)) return -EBUSY;
	u64 selector = read_csselr_el1();
	dcsw_op_all(DCCISW);
	write_csselr_el1(selector);
	isb();
	wr(CRG + 0xc4, old | 0x10); delay_us(10);
	wr(CRG + 0xc4, (old & ~0x10U) | 1); delay_us(10);
	int rc = wait_mask(h + 8, 1, 1);
	if (rc) goto out;
	/* C51 SetDDRWakeUpParams fixes address0, length10MiB, count1. */
	wr(h, 0xa00040); wr(h + 4, 0);
	wr(h + 0xc, rd(h + 0xc) & ~7U); wr(h + 0x10, 1);
	rc = wait_mask(h + 8, 8, 8); if (rc) goto out;
	wr(h + 0x14, 0); wr(h + 0x18, 0xa00000);
	rc = wait_mask(h + 0x20, 0xffffffffU, 0xa00000); if (rc) goto out;
	wr(h + 0xc, rd(h + 0xc) | 1);
	for (u32 n = 0; n < 16; n++) {
		rc = wait_mask(h + 8, 8, 8); if (rc) goto out;
		wr(h + 0x1c, n == 0 ? 0x80 : n == 15 ? 5 : 0);
	}
	rc = wait_mask(h + 8, 1, 1); if (rc) goto out;
	if (rd(h + 8) & 0xf0) { rc = -EIO; goto out; }
	for (u32 n = 0; n < 5; n++) digest[n] = rd(h + 0x30 + n * 4);
	for (u32 n = 0; n < 5; n++) wr(SYS + 0xf6c + n * 4, digest[n]);
out:
	/* Reset only the engine acquired above, then restore its clock field. */
	wr(CRG + 0xc4, rd(CRG + 0xc4) | 0x10);
	wr(CRG + 0xc4, old);
	return rc;
}
static void restore_gen(void)
{
	wr(SYS + 0xa4, saved_gen[0]); wr(SYS + 0xf8, saved_gen[1]);
	wr(SYS + 0xb0, saved_gen[2]); wr(SYS + 0xb4, saved_gen[3]);
	wr(SYS + 0xbc, saved_gen[4]); wr(SYS + 0xcc, saved_gen[5]);
	for (u32 n = 0; n < 5; n++) wr(SYS + 0xf6c + n * 4, saved_gen[n + 6]);
	/* BootROM clears the GPU corner byte; Linux's selected OPP bin survives. */
	wr(SYS + 0xc4, saved_svb);
}
static void save_hardware(void)
{
	pwm[0] = rd(PMC + 0x18); pwm[1] = rd(PMC + 0x20);
	for (u32 n = 0; n < 7; n++) {
		pll[n][0] = rd(CRG + pll_offset[n]);
		pll[n][1] = rd(CRG + pll_offset[n] + 4);
	}
	/* CV200 pm_v100 reads the effective APLL integer divider. Its chip
	 * header also exposes the fractional status used by this snapshot. */
	u32 tuned = rd(CRG + 0x294) & 0xfff;
	if (tuned) {
		pll[0][1] = (pll[0][1] & ~0xfffU) | tuned;
		pll[0][0] = (pll[0][0] & ~0xffffffU) | (rd(CRG + 0x298) & 0xffffff);
	}
	pll_locks = rd(CRG + 0x150) & 0x7f;
	cpu_clock = rd(CRG + 0x48); bus_clock = rd(CRG + 0x58);
	ddr_timer = rd(CRG + 0x128);
	/* BootROM resets the shared access policy during DDR-retaining wake. */
	ir_access = rd(0xf8a80010);
	saved_svb = rd(SYS + 0xc4);
	saved_gen[0] = rd(SYS + 0xa4); saved_gen[1] = rd(SYS + 0xf8);
	saved_gen[2] = rd(SYS + 0xb0); saved_gen[3] = rd(SYS + 0xb4);
	saved_gen[4] = rd(SYS + 0xbc); saved_gen[5] = rd(SYS + 0xcc);
	for (u32 n = 0; n < 5; n++) saved_gen[n + 6] = rd(SYS + 0xf6c + n * 4);

	gic_words = ((rd(GICD + 4) & 31) + 1);
	gic_ctlr = rd(GICD);
	gicc[0] = rd(GICC); gicc[1] = rd(GICC + 4); gicc[2] = rd(GICC + 8);
	gicc[3] = rd(GICC + 0x1c);
	for (u32 n = 0; n < 4; n++) gic_sgi[n] = rd(GICD + 0xf20 + n * 4);
	for (u32 n = 0; n < gic_words; n++) {
		gic_group[n] = rd(GICD + 0x80 + n * 4);
		gic_enable[n] = rd(GICD + 0x100 + n * 4);
		gic_pending[n] = rd(GICD + 0x200 + n * 4);
		gic_active[n] = rd(GICD + 0x300 + n * 4);
	}
	for (u32 n = 0; n < gic_words * 8; n++) {
		gic_priority[n] = rd(GICD + 0x400 + n * 4);
		gic_target[n] = rd(GICD + 0x800 + n * 4);
	}
	for (u32 n = 0; n < gic_words * 2; n++) gic_config[n] = rd(GICD + 0xc00 + n * 4);
}
static void restore_hardware(void)
{
	/* BootROM has already brought DDR back. Never touch its live DPLL. */
	if (rd(CRG + 0x10) != pll[2][0] || rd(CRG + 0x14) != pll[2][1]) fatal();
	/* Execute at BSP's 400MHz safe source while restoring voltage first. */
	wr(CRG + 0x48, 0x206); wr(CRG + 0x48, 0x606);
	/* Put the core bus on its safe source before lowering core voltage or
	 * touching source PLLs; a register write alone is not a mux ACK. */
	wr(CRG + 0x58, 0);
	if (wait_mask(CRG + 0x154, 3U << 12, 0)) fatal();
	wr(PMC + 0x18, pwm[0]); wr(PMC + 0x20, pwm[1]);
	if (rd(PMC + 0x18) != pwm[0] || rd(PMC + 0x20) != pwm[1]) fatal();
	/* Match CV200 c51_resume's voltage-settling interval. */
	delay_us(15000);
	for (u32 n = 0; n < 7; n++) {
		if (n == 2) continue;
		u64 a = CRG + pll_offset[n];
		if (rd(a) != pll[n][0] || rd(a + 4) != pll[n][1]) {
			wr(a + 4, pll[n][1] | (1U << 20));
			wr(a, pll[n][0]); wr(a + 4, pll[n][1]);
		}
	}
	if (wait_mask(CRG + 0x150, pll_locks, pll_locks)) fatal();
	wr(CRG + 0x128, ddr_timer);
	wr(CRG + 0x58, bus_clock);
	if (wait_mask(CRG + 0x154, 3U << 12, (bus_clock & 3U) << 12)) fatal();
	wr(CRG + 0x48, cpu_clock & ~(1U << 10)); wr(CRG + 0x48, cpu_clock);
	/* Replay the exact saved policy, never a fixed permissive value. */
	if (rd(0xf8a80010) != ir_access) {
		wr(0xf8a80010, ir_access);
		if (rd(0xf8a80010) != ir_access) fatal();
	}
	/* Preserve distributor configuration and pending wake events. ENTER
	 * required empty APR/NSAPR; Linux subsequently rebuilds its NS CPU
	 * interface and restores its own enable/active snapshot. */
	wr(GICD, 0);
	for (u32 n = 0; n < gic_words; n++) wr(GICD + 0x80 + n * 4, gic_group[n]);
	for (u32 n = 0; n < gic_words * 8; n++) {
		wr(GICD + 0x400 + n * 4, gic_priority[n]);
		if (n >= 8) wr(GICD + 0x800 + n * 4, gic_target[n]);
	}
	for (u32 n = 1; n < gic_words * 2; n++) wr(GICD + 0xc00 + n * 4, gic_config[n]);
	for (u32 n = 0; n < gic_words; n++) {
		wr(GICD + 0x100 + n * 4, gic_enable[n]);
		wr(GICD + 0x200 + n * 4, n ? gic_pending[n] : gic_pending[n] & 0xffff0000U);
		wr(GICD + 0x300 + n * 4, gic_active[n]);
	}
	for (u32 n = 0; n < 4; n++) wr(GICD + 0xf20 + n * 4, gic_sgi[n]);
	wr(GICC + 4, gicc[1]); wr(GICC + 8, gicc[2]);
	wr(GICC + 0x1c, gicc[3]);
	wr(GICC, gicc[0]); wr(GICD, gic_ctlr);
	restore_gen();
}
static void configure_mcu(int poweroff)
{
	/* CV200 chip enum0x21 + revision0x200. No invented CA vendor/key/GPIO.
	 * wdgon=0 retains DDR for suspend; wdgon=1 cold-resets on IR wake.
	 * dbgmask=1 is the BSP default (power-down suppression mask is 0x4).
	 */
	wr(SYS + 0xb0, 0x02000021 | (ca_chip << 8));
	for (u32 n = 0; n < 16; n++) wr(DATA + n * 4, 0);
	wr(DATA, 0x02000021); wr(DATA + 4, poweroff ? 1 : 0); wr(DATA + 8, 1);
	wr(DATA + 0x1c, !poweroff && (enabled & 2) ? timeout : 0xffffffffU);
	/* GPIO-key type suppresses unsupported keyled hardware accesses. */
	wr(DATA + 0x20, 5);
	wr(DATA + 0x28, ca_vendor);
	/* Raw mode's bounded match loop honors zero keys. The BSP standard
	 * ISR unconditionally compares slot0 even when ir_pmocnum is zero.
	 */
	wr(DATA + 0x30, 4); wr(DATA + 0x34, poweroff || (enabled & 1) ? 1 : 0);
	wr(DATA + 0x38, irlo); wr(DATA + 0x3c, irhi);
	wr(DATA + 0x51c, 0); wr(DATA + 0x52c, 0);
	for (u32 n = 0; n < 4; n++) wr(DATA + 0xff0 + n * 4, 0xffffffffU);
	if (poweroff) {
		/* CV200 SaveStandbyFlag only skips writing GEN0 when wdgon=1;
		 * it does NOT erase a stale retention marker. SystemResume writes
		 * SYS+8=1 (not a watchdog). Remove both old resume entrypoints. */
		wr(SYS + 0x80, 0); wr(SYS + 0xa4, 0); wr(SYS + 0xf8, 0);
	} else {
		wr(SYS + 0xa4, (uintptr_t)cvpm_wake32);
		wr(SYS + 0xf8, (uintptr_t)cvpm_wake64);
	}
	/* CA ADVCA_RUN_CHECK consumes GEN15; normal WaitforEnterFlag GEN13. */
	if (ca_chip) wr(SYS + 0xbc, 0x80510001);
	else if (!poweroff) wr(SYS + 0xbc, saved_gen[4]);
	wr(SYS + 0xb4, ca_chip ? 0 : 0x12345678);
}
/* UART0 is the existing cold handoff's PL011: FR.TXFF bit5, byte DR.
 * Never wait indefinitely for diagnostics on a stopped/unavailable UART. */
static void off_puts(const char *s)
{
	for (; *s; s++) {
		u32 tries = 10000;
		while ((rd(0xf8b00018) & (1U << 5)) && --tries) barrier();
		if (!tries) return;
		*(volatile unsigned char *)0xf8b00000UL = *s;
		barrier();
	}
}
static void off_fail(const char *reason) __attribute__((noreturn));
static void off_fail(const char *reason)
{
	__asm__ volatile("msr daifset, #0xf\n\tisb" ::: "memory");
	off_puts("CVPM SYSTEM_OFF failed: "); off_puts(reason);
	off_puts("; halted (not powered off)\r\n");
	fatal();
}
void dvbip_cvpm_system_off(void)
{
	__asm__ volatile("msr daifset, #0xf\n\tisb" ::: "memory");
	if (plat_my_core_pos() != 0)
		off_fail("CPU0 required");
	/* Linux has sent stop IPIs, not CPU_OFF. ON secondaries are valid;
	 * never wait on a lock that an NS-stopped secondary might own. */
	if (!spin_trylock(&cvpm_lock))
		off_fail("CVPM transition in progress");
	for (u32 n = 1; n < PLATFORM_CORE_COUNT; n++) {
		int status = psci_affinity_info(n, 0);
		if (status != AFF_STATE_ON && status != AFF_STATE_OFF)
			off_fail("CPU transition in progress");
	}
	if (sleeping || !off_armed || !owned)
		off_fail("poweroff not armed/owned");
	off_armed = 0; armed = 0; wake_valid = 0;
	if (security()) off_fail("security policy rejected");
	if (rd(START)) off_fail("C51 already running");
	/* No hardware snapshot, DDR hash/PHY save, retention or pm_warm path.
	 * Recheck the validated, exclusively acquired image before handoff. */
	for (u32 n = 0; n < sizeof(c51_code) / sizeof(c51_code[0]); n++)
		if (rd(MCU + n * 4) != c51_code[n]) off_fail("C51 image changed");
	configure_mcu(1);
	if (rd(SYS + 0x80) || rd(SYS + 0xa4) || rd(SYS + 0xf8) ||
	    rd(SYS + 0xb0) != (0x02000021 | (ca_chip << 8)) ||
	    rd(DATA) != 0x02000021 || rd(DATA + 4) != 1 || rd(DATA + 8) != 1 ||
	    rd(DATA + 0x1c) != 0xffffffffU || rd(DATA + 0x20) != 5 ||
	    rd(DATA + 0x28) != ca_vendor || rd(DATA + 0x30) != 4 ||
	    rd(DATA + 0x34) != 1 || rd(DATA + 0x38) != irlo || rd(DATA + 0x3c) != irhi ||
	    rd(DATA + 0xc) || rd(DATA + 0x10) || rd(DATA + 0x2c) ||
	    rd(DATA + 0x51c) || rd(DATA + 0x52c) ||
	    rd(SYS + 0xb4) != (ca_chip ? 0 : 0x12345678) ||
	    (ca_chip && rd(SYS + 0xbc) != 0x80510001))
		off_fail("C51 configuration rejected");
	(void)cvpm_start_wait(0);
	off_fail("C51 start rejected");
}

void cvpm_resume(void)
{
	entry_point_info_t ep = { 0 };

	if (plat_my_core_pos() != 0 || sleeping != CVPM_MAGIC || !owned ||
	    !valid_entry(resume_pc))
		panic();
	/* BootROM restored DDR. Keep the PSCI OFF cores in reset. CPU_ON
	 * programs TF-A's normal warm vector before releasing each core. */
	wr(CRG + 0x50, rd(CRG + 0x50) | CORE_RESET_MASK);
	/* Snapshot the actual wake data before stopping the MCU. */
	wake[0] = rd(DATA + 0xff8); wake[1] = rd(DATA + 0xffc);
	wake[2] = rd(DATA + 0xff0); wake[3] = rd(DATA + 0xff4);
	wake_valid = wake[0] <= 5 && wake[1] != UINT32_MAX;
	wr(START, 0);
	if (rd(START))
		panic();
	write_cntfrq_el0(DVBIP_COUNTER_HZ);
	restore_hardware();
	wr(SYS + 0x80, 0);
	if (rd(SYS + 0x80))
		panic();
	sleeping = 0;
	SET_PARAM_HEAD(&ep, PARAM_EP, VERSION_1, 0);
	SET_SECURITY_STATE(ep.h.attr, NON_SECURE);
	ep.pc = resume_pc;
	resume_pc = 0;
	ep.spsr = SPSR_64(MODE_EL2, MODE_SP_ELX, DISABLE_ALL_EXCEPTIONS);
	write_cntvoff_el2(0);
	cm_init_my_context(&ep);
	cm_prepare_el3_exit_ns();
}

static int configure_wake(u64 lo, u64 hi, u64 seconds, u64 mask, int poweroff)
{
	int rc;

	armed = 0; off_armed = 0; wake_valid = 0;
	if (lo > UINT32_MAX || hi > UINT32_MAX || seconds > UINT32_MAX ||
	    !mask || (mask & ~3UL) || (poweroff && mask != 1) ||
	    ((mask & 2) ? (!seconds || seconds == UINT32_MAX) : seconds != UINT32_MAX))
		return -EINVAL;
	rc = load_mcu();
	if (rc)
		return rc;
	irlo = lo; irhi = hi; timeout = seconds; enabled = mask;
	off_armed = poweroff;
	armed = !poweroff;
	return 0;
}

/* Called with cvpm_lock held. No TF-A PSCI state is rewritten. */
static int enter(u64 pc, u64 arg)
{
	int rc;

	if (!valid_entry(pc) || arg) {
		armed = 0;
		return -EINVAL;
	}
	if (!armed || !owned)
		return -EACCES;
	armed = 0;
	rc = security();
	if (rc)
		return rc;
	for (u32 n = 1; n < PLATFORM_CORE_COUNT; n++)
		if (psci_affinity_info(n, 0) != AFF_STATE_OFF)
			return -EBUSY;
	if (rd(START) || !hardware_quiescent())
		return -EBUSY;
	for (u32 n = 0; n < ARRAY_SIZE(c51_code); n++)
		if (rd(MCU + n * 4) != c51_code[n])
			return -EIO;
	save_hardware();
	rc = prepare_wake_hash();
	if (rc || interrupt_pending()) {
		restore_gen();
		return rc ? rc : -EBUSY;
	}
	configure_mcu(0);
	resume_pc = pc;
	sleeping = CVPM_MAGIC;
	spin_unlock(&cvpm_lock);
	rc = cvpm_start_wait(1);
	/* The irreversible handoff did not occur; original cache state is back. */
	spin_lock(&cvpm_lock);
	sleeping = 0;
	resume_pc = 0;
	restore_gen();
	return rc;
}

uintptr_t dvbip_cvpm_smc(uint32_t fid, u_register_t op, u_register_t x2,
			 u_register_t x3, u_register_t x4, void *cookie,
			 void *handle, u_register_t flags)
{
	u_register_t r1 = 0, r2 = 0, r3 = 0, r4 = 0;
	int rc = 0;

	if (fid != SIP || !is_caller_non_secure(flags))
		SMC_RET1(handle, SMC_UNK);
	if (op == 0)
		SMC_RET5(handle, CVPM_MAGIC, CVPM_ABI, CVPM_CAPS, 0, 0);
	if (op == 2 && plat_my_core_pos() != 0)
		SMC_RET5(handle, -EINVAL, 0, 0, 0, 0);
	spin_lock(&cvpm_lock);
	if (sleeping) {
		spin_unlock(&cvpm_lock);
		SMC_RET5(handle, -EBUSY, 0, 0, 0, 0);
	}
	switch (op) {
	case 1:
	case 5:
		rc = configure_wake(x2, x3, x4, SMC_GET_GP(handle, CTX_GPREG_X5), op == 5);
		if (!rc)
			r1 = 0x1ae4b668U;
		break;
	case 2:
		rc = enter(x2, x3);
		break;
	case 3:
		if (!wake_valid) {
			rc = -ENODATA;
			break;
		}
		r1 = wake[0]; r2 = wake[1]; r3 = wake[2]; r4 = wake[3];
		wake_valid = 0;
		break;
	case 4:
		armed = 0; off_armed = 0; wake_valid = 0;
		if (owned) {
			wr(START, 0);
			rc = rd(START) ? -EIO : 0;
			if (!rc)
				owned = 0;
		}
		break;
	default:
		rc = -EINVAL;
	}
	spin_unlock(&cvpm_lock);
	SMC_RET5(handle, rc, r1, r2, r3, r4);
}
