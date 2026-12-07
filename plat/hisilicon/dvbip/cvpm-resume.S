/* SPDX-License-Identifier: GPL-2.0-only */
#include <arch.h>
#include <asm_macros.S>
#include <el3_common_macros.S>
#include <lib/xlat_tables/xlat_mmu_helpers.h>
#include <platform_def.h>

	.globl cvpm_wake64
	.globl cvpm_start_wait
	.globl cvpm_wake32

/* DDR and BL31's translation tables survive. Do not initialize BSS again
 * or enter the standard PSCI warm path: CPU0 is still marked RUN/ON. */
func cvpm_wake64
	msr	daifset, #0xf
	mrs	x0, mpidr_el1
	tst	x0, #MPIDR_CPU_MASK
	b.ne	cvpm_park
	el3_entrypoint_common \
		_init_sctlr=1, _warm_boot_mailbox=0, _secondary_cold_boot=0, \
		_init_memory=0, _init_c_runtime=0, \
		_exception_vectors=runtime_exceptions, _pie_fixup_size=0
	/* reset_handler has rejoined the only coherent cluster. Other cores
	 * are reset-held by the board bridge or parked without using DDR. */
	mov	x0, xzr
	bl	bl31_plat_enable_mmu
	bl	cvpm_resume
	b	el3_exit
endfunc cvpm_wake64

/* Drop EL3 data caching before the final flush. After leaving coherency
 * the only accesses until either reset or rollback are to Device MMIO. */
func cvpm_start_wait
	stp	x19, x20, [sp, #-48]!
	stp	x21, x22, [sp, #16]
	str	x30, [sp, #32]
	mov	w22, w0
	mrs	x19, sctlr_el3
	mrs	x20, csselr_el1
	mrs	x21, S3_1_C15_C2_1
	bic	x0, x19, #SCTLR_C_BIT
	dsb	sy
	msr	sctlr_el3, x0
	isb
	mov	x0, #DCCISW
	bl	dcsw_op_all
	msr	csselr_el1, x20
	isb
	cbz	w22, 1f
	mrs	x0, isr_el1
	cbnz	x0, 2f
1:
	bic	x0, x21, #0x40
	msr	S3_1_C15_C2_1, x0
	dsb	sy
	isb
	mov_imm	x0, 0xf840f000
	mov	w1, #1
	str	w1, [x0]
	dsb	sy
	ldr	w2, [x0]
	cmp	w2, w1
	b.eq	cvpm_park
	str	wzr, [x0]
	dsb	sy
	ldr	w2, [x0]
	cbnz	w2, cvpm_park
	msr	S3_1_C15_C2_1, x21
	dsb	sy
	isb
	mov	w0, #-5 /* -EIO */
	b	3f
2:
	mov	w0, #-16 /* -EBUSY: IRQ before MCU start */
3:
	msr	sctlr_el3, x19
	isb
	ldr	x30, [sp, #32]
	ldp	x21, x22, [sp, #16]
	ldp	x19, x20, [sp], #48
	ret
endfunc cvpm_start_wait

cvpm_park:
	wfi
	b	cvpm_park

	.section .rodata.cvpm_wake32, "a", %progbits
	.balign 4
cvpm_wake32:
#include "cvpm-wake32.inc"
