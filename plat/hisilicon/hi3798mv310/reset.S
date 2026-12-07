/* SPDX-License-Identifier: BSD-3-Clause */
#include <arch.h>
#include <asm_macros.S>
#include <platform_def.h>

	.globl	plat_reset_handler
	.globl	plat_my_core_pos
	.globl	plat_crash_console_init
	.globl	plat_crash_console_putc
	.globl	platform_mem_init
	.globl	plat_crash_console_flush

/* Quiesce inherited AArch32 timer state and prepare EL2 for AArch64. */
func plat_reset_handler
	mov	x0, #SCR_HCE_BIT
	msr	scr_el3, x0
	isb
	mov_imm	x0, HCR_RW_BIT
	msr	hcr_el2, x0
	msr	cntps_ctl_el1, xzr
	msr	cntp_ctl_el0, xzr
	msr	cntv_ctl_el0, xzr
	msr	cnthp_ctl_el2, xzr
	isb
	ret
endfunc plat_reset_handler

/* Fastboot already trained DDR; keep live memory configuration intact. */
func platform_mem_init
	dsb	sy
	ret
endfunc platform_mem_init

func plat_my_core_pos
	mrs	x0, mpidr_el1
	and	x0, x0, #MPIDR_CPU_MASK
	ret
endfunc plat_my_core_pos

/* Reuse the Fastboot UART0 baud rate and pinmux configuration. */
func plat_crash_console_init
	mov	x0, #1
	ret
endfunc plat_crash_console_init

func plat_crash_console_putc
	mov_imm	x1, MV310_UART0
	b	console_pl011_core_putc
endfunc plat_crash_console_putc

func plat_crash_console_flush
	mov_imm	x0, MV310_UART0
	b	console_pl011_core_flush
endfunc plat_crash_console_flush
