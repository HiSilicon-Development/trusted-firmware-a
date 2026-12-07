/* SPDX-License-Identifier: GPL-2.0-only */
/*
 * ADVCA key-ladder and secure DMX key-group SiP SMC service (0xc200a001).
 *
 *   cmd 0: read-only status (ADVCA_STATE, ADVCA_CFG, OTP_PV1)
 *   cmd 1: load 16-byte smartcard session key (x3..x6) into the MISC key
 *          ladder and arm DMX CW_SECURE_FLAG = 0xffffffff; returns status in
 *          x0 and CW_SECURE_FLAG readback in x1.
 *   cmd 2: decrypt 16-byte ciphertext CW (x3..x6) into demux key group
 *          key_addr = slot * 2 + parity (x2); plaintext CW never leaves HW.
 *   cmd 3: clear one secure demux key group (x2 = slot, x3 = 0x434c5247).
 */
#include <stdint.h>

#include <arch_helpers.h>
#include <common/runtime_svc.h>
#include <lib/mmio.h>
#include <lib/spinlock.h>

#include "advca.h"

#define ADVCA_CFG		UL(0xf8a90000)
#define ADVCA_STATE		UL(0xf8a90038)
#define ADVCA_MISC_CTRL		UL(0xf8a900c0)
#define ADVCA_DIN0		UL(0xf8a901a0)
#define ADVCA_KL_SEC_EN		UL(0xf8a90200)
#define ADVCA_CHIP_ID		UL(0xf8ab0084)

#define DMX_SEC_CW_SET		UL(0xf9c03e00)
#define DMX_SEC_CW_DATA		UL(0xf9c03e04)
#define DMX_CW_SECURE_FLAG	UL(0xf9c03e10)
#define DMX_CW_WORD		U(0x3)
#define DMX_CW_PARITY		BIT_32(8)
#define DMX_CW_GROUP		(U(0x1f) << 9)
#define DMX_CW_TYPE		(U(0xff) << 16)
#define DMX_CW_IV		BIT_32(24)
#define DMX_KEY_GROUPS		U(32)

#define ADVCA_CLEAR_MAGIC	U(0x434c5247) /* "CLRG" */

#define ERR_EAGAIN		11
#define ERR_EINVAL		22
#define ERR_ETIMEDOUT		110

static spinlock_t advca_lock;

static inline uint32_t advca_rd(uintptr_t addr)
{
	return mmio_read_32(addr);
}

static inline void advca_wr(uintptr_t addr, uint32_t val)
{
	mmio_write_32(addr, val);
	dsbsy();
}

static void advca_delay_us(uint32_t us)
{
	uint64_t start = read_cntpct_el0();

	while ((read_cntpct_el0() - start) < (uint64_t)us * 24ULL) {
		;
	}
}

static int advca_idle(uint32_t ms)
{
	for (uint32_t n = 0; n < ms; n++) {
		if ((advca_rd(ADVCA_STATE) & BIT_32(31)) == 0U) {
			return 0;
		}
		advca_delay_us(1000);
	}
	return -ERR_ETIMEDOUT;
}

static uint32_t advca_xfer(uint32_t ctrl, const uint32_t w[4])
{
	if (advca_idle(20) != 0) {
		return advca_rd(ADVCA_STATE);
	}
	for (uint32_t n = 0; n < 4U; n++) {
		advca_wr(ADVCA_DIN0 + n * 4U, w[n]);
	}
	advca_wr(ADVCA_MISC_CTRL, ctrl);
	(void)advca_idle(50);
	return advca_rd(ADVCA_STATE);
}

static int dmx_clear_group(uint32_t group)
{
	if (group >= DMX_KEY_GROUPS) {
		return -ERR_EINVAL;
	}
	/* Refuse before CW_SECURE_FLAG is armed: touching the secure window
	 * earlier latches the one-shot flag at 0 for the rest of the boot. */
	if (advca_rd(DMX_CW_SECURE_FLAG) != UINT32_MAX) {
		return -ERR_EAGAIN;
	}
	for (uint32_t parity = 0; parity < 2U; parity++) {
		for (uint32_t word = 0; word < 2U; word++) {
			uint32_t ctrl = advca_rd(DMX_SEC_CW_SET);

			ctrl &= ~(DMX_CW_WORD | DMX_CW_PARITY | DMX_CW_GROUP |
				  DMX_CW_TYPE | DMX_CW_IV);
			ctrl |= word | ((group & 0x1fU) << 9);
			if (parity != 0U) {
				ctrl |= DMX_CW_PARITY;
			}
			advca_wr(DMX_SEC_CW_SET, ctrl);
			advca_wr(DMX_SEC_CW_DATA, 0U);
		}
	}
	(void)advca_rd(DMX_SEC_CW_DATA);
	return 0;
}

uintptr_t dvbip_advca_smc(uint32_t fid, u_register_t x1, u_register_t x2,
			  u_register_t x3, u_register_t x4, void *cookie,
			  void *handle, u_register_t flags)
{
	static const uint32_t k0[4] = { 0x00000001U, 0U, 0U, 0U };
	u_register_t x5 = SMC_GET_GP(handle, CTX_GPREG_X5);
	u_register_t x6 = SMC_GET_GP(handle, CTX_GPREG_X6);
	u_register_t x7 = SMC_GET_GP(handle, CTX_GPREG_X7);
	u_register_t r0 = (u_register_t)-1;
	u_register_t r1 = 0, r2 = 0, r3 = 0;

	if (fid != DVBIP_SIP_ADVCA || !is_caller_non_secure(flags)) {
		SMC_RET1(handle, SMC_UNK);
	}

	spin_lock(&advca_lock);
	switch ((uint32_t)x1) {
	case 0U:
		r0 = 0;
		r1 = advca_rd(ADVCA_STATE);
		r2 = advca_rd(ADVCA_CFG);
		r3 = advca_rd(ADVCA_CHIP_ID);
		break;
	case 1U: {
		uint32_t sk[4] = { (uint32_t)x3, (uint32_t)x4,
				   (uint32_t)x5, (uint32_t)x6 };
		uint32_t ex = (uint32_t)x7;
		uint32_t alg = 0;
		uint32_t st;

		if ((advca_rd(ADVCA_CFG) & 1U) == 0U) {
			r0 = (u_register_t)-2;
			break;
		}
		if ((ex & BIT_32(31)) != 0U) {
			alg = (((ex >> 2) & 1U) << 2) |
			      (((ex >> 7) & 1U) << 7);
		}
		advca_wr(ADVCA_KL_SEC_EN, 0x7fffU);
		(void)advca_xfer(alg, k0);
		st = advca_xfer(alg | 1U, sk);
		r0 = st;
		if ((st & 0xfU) == 0U) {
			for (uint32_t n = 0; n < 2U; n++) {
				if (advca_rd(DMX_CW_SECURE_FLAG) == UINT32_MAX) {
					break;
				}
				advca_wr(DMX_CW_SECURE_FLAG, UINT32_MAX);
			}
			r1 = advca_rd(DMX_CW_SECURE_FLAG);
		}
		break;
	}
	case 2U: {
		uint32_t cw[4] = { (uint32_t)x3, (uint32_t)x4,
				   (uint32_t)x5, (uint32_t)x6 };
		uint32_t key_addr = (uint32_t)x2 & 0xffU;
		uint32_t ex = (uint32_t)x7;
		uint32_t ctrl;

		if ((ex & BIT_32(31)) != 0U) {
			ctrl = (ex & 3U) |
			       (((ex >> 2) & 1U) << 2) |
			       (((ex >> 3) & 1U) << 3) |
			       (((ex >> 7) & 1U) << 7) |
			       (key_addr << 8) |
			       (((ex >> 8) & 0xffU) << 16);
		} else {
			ctrl = 2U | (key_addr << 8);
		}
		r0 = advca_xfer(ctrl, cw);
		break;
	}
	case 3U: {
		uint32_t group = (uint32_t)x2;

		if (group >= DMX_KEY_GROUPS ||
		    (uint32_t)x3 != ADVCA_CLEAR_MAGIC) {
			r0 = (u_register_t)-1;
			break;
		}
		r0 = (u_register_t)(long)dmx_clear_group(group);
		break;
	}
	default:
		r0 = (u_register_t)-1;
		break;
	}
	spin_unlock(&advca_lock);
	SMC_RET4(handle, r0, r1, r2, r3);
}
