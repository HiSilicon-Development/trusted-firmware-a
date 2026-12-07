/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef DVBIP_ADVCA_H
#define DVBIP_ADVCA_H

#include <stdint.h>

#define DVBIP_SIP_ADVCA	U(0xc200a001)

uintptr_t dvbip_advca_smc(uint32_t fid, u_register_t x1, u_register_t x2,
			  u_register_t x3, u_register_t x4, void *cookie,
			  void *handle, u_register_t flags);

#endif
