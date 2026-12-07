/* SPDX-License-Identifier: BSD-3-Clause */
#ifndef DVBIP_CVPM_H
#define DVBIP_CVPM_H

#include <stdint.h>

#define DVBIP_SIP_CVPM	U(0xc2003798)

void dvbip_cvpm_system_off(void) __dead2;
void cvpm_wake64(void);
void cvpm_wake32(void);
int cvpm_start_wait(int check_irq);
void cvpm_resume(void);
uintptr_t dvbip_cvpm_smc(uint32_t fid, u_register_t op, u_register_t x2,
			 u_register_t x3, u_register_t x4, void *cookie,
			 void *handle, u_register_t flags);

#endif
