/* SPDX-License-Identifier: BSD-3-Clause */
/* Unified SiP SMC dispatcher for DVB-IP Hi3798CV200 (CVPM + ADVCA). */
#include <common/runtime_svc.h>

#include "advca.h"
#if DVBIP_CVPM
#include "cvpm.h"
#endif

static uintptr_t dvbip_sip_smc(uint32_t fid, u_register_t x1, u_register_t x2,
			       u_register_t x3, u_register_t x4, void *cookie,
			       void *handle, u_register_t flags)
{
	if (!is_caller_non_secure(flags)) {
		SMC_RET1(handle, SMC_UNK);
	}
#if DVBIP_CVPM
	if (fid == DVBIP_SIP_CVPM) {
		return dvbip_cvpm_smc(fid, x1, x2, x3, x4, cookie, handle, flags);
	}
#endif
	if (fid == DVBIP_SIP_ADVCA) {
		return dvbip_advca_smc(fid, x1, x2, x3, x4, cookie, handle, flags);
	}
	SMC_RET1(handle, SMC_UNK);
}

DECLARE_RT_SVC(dvbip_sip, OEN_SIP_START, OEN_SIP_END, SMC_TYPE_FAST, NULL, dvbip_sip_smc);
