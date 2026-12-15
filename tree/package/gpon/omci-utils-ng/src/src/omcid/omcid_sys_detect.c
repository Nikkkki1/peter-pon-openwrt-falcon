/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid_detect.h"
#include "omcid_facts.h"    /* the detect members' renderer */
#include "omcid_ubusapi.h"
#include "omcid_stats.h"
#include "pol/pol_det.h"
#include "omcid_hook.h"
#include "omci_counters.h"
#include "str/str.h"
#include "mono/mono.h"

#if defined(__mips__)

static struct pol_det D;
static bool D_init, D_seeded;

void omcid_det_init(void)
{
	pol_det_init(&D);
	D_init = true;
	D_seeded = false;                        /* a new detector seeds again — the daemon inits once; hook_test twice */
}

void omcid_det_rx(const u8 *msg, u32 len, u64 now)
{
	if (!D_init)
		return;
	if (pol_det_rx(&D, msg, len, now) & POL_DET_RESET)
		omcid_stats_note();              /* the ending cycle's answers read before the new cycle's */
}

void omcid_det_tx(const u8 *msg, u32 len)
{
	struct pol_det_refusal r;
	if (!D_init)
		return;
	if (!pol_det_tx(&D, msg, len, &r))
		return;
	omcid_stats_note();                      /* the tally reads the ring while it holds this answer */
	omcid_api_ev_refused(r.cls, r.inst, r.action, r.result, r.fresh);
}

void omcid_det_session(u32 cur, u32 prev)
{
	if (D_init)
		pol_det_ploam(&D, cur, prev, mono_ms());
}

u64 omcid_det_tick(u64 now)
{
	u32 quiet, bits;
	bool routine = false;
	if (!D_init)
		return 0;
	if (!D_seeded) {
		const struct omio_stats *pg = omio_counters();
		{
			static const u16 svc_cls[] = { 268, 47, 266 };
			u32 svc = 0;
			for (u32 i = 0; i < ARRAY_LEN(svc_cls); i++) {
				u32 s = omio_me_slot(svc_cls[i]);
				if (s)
					svc += __atomic_load_n(&pg->me[s][OMIO_ME_CREATE], __ATOMIC_RELAXED);
			}
			pol_det_seed(&D, __atomic_load_n(&pg->dir[OMIO_DIR_DOWN].last_s, __ATOMIC_RELAXED) != 0u, svc, now);
			D_seeded = true;
		}
	}
	quiet = NGD_MIB_QUIET_MS;          /* no rule file sets mib-quiet any more */
	bits = pol_det_tick(&D, now, quiet, &routine);
	if (bits & POL_DET_PROVISIONED)
		omcid_api_ev_provisioned(D.cycles, quiet, D.reset_ms);
	if (bits & POL_DET_STALL)
		omcid_api_ev_stall("silence", routine, (u32)(now - D.down_ms));
	if (bits & POL_DET_STALL_O5)
		omcid_api_ev_stall("o5", false, (u32)(now - D.o5_ms));
	return pol_det_next(&D, quiet);
}

void omcid_det_facts(const struct omcid_rb_ops *rb)
{
	omcid_detect_render(rb, &D);
}

#endif
