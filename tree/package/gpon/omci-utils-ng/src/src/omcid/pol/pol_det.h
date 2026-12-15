/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef POL_DET_H
#define POL_DET_H

#include "base/base.h"
#include "omci_wire.h"
#include "str/str.h"


#define POL_DET_STALL_MS 70000u
#define POL_DET_SIG_N 32u
#define NGD_MIB_QUIET_MS 15000u     /* the set-up's quiet time once the upload began */
struct ngd_prov { u32 act, up, next; };
/* one MIB-reset cycle's provisioning */
struct ngd_fb {
	bool armed;         /* a MIB reset of this omcid instance was seen */
	bool upload;        /* the OLT started the MIB upload after it (MIB upload or MIB upload next counted) */
	u8 pad_[2];
	u32 up0, next0;     /* the MIB upload requests and the downstream MIB-upload-next count at the reset */
	u32 act;            /* the provisioning count last seen */
	u64 since_ms;       /* when it last moved: the quiet time runs from here */
};
/* A MIB reset at now_ms on the counts c: the cycle starts; nothing seen yet. */
void ngd_fb_arm_c(struct ngd_fb *f, const struct ngd_prov *c, u64 now_ms);
/* Follow the counts c at now_ms; true once the upload was seen and the provisioning has been quiet for quiet_ms (c NULL: false). */
bool ngd_fb_quiet_c(struct ngd_fb *f, const struct ngd_prov *c, u64 now_ms, u32 quiet_ms);

/* what pol_det_rx / pol_det_tick report (bits) */
#define POL_DET_RESET       0x01u   /* rx: the OLT's MIB reset (the cycle starts) */
#define POL_DET_PROVISIONED 0x02u   /* tick: omci.provisioned */
#define POL_DET_STALL       0x04u   /* tick: omci.stall kind "silence" (routine in *routine) */
#define POL_DET_STALL_O5    0x08u   /* tick: omci.stall kind "o5" */

struct pol_det {
	/* the cycle: the OLT's MIB resets and the provisioning tracker (the fallback's machine, ngd_fb_*) */
	u32 cycles;                     /* OLT MIB resets seen */
	u64 reset_ms;                   /* the newest (0 = none since omcid started) */
	struct ngd_prov cnt;            /* P0's counts as the stats page kept them (ngd_prov_of_page's three) */
	struct ngd_fb prov;
	bool prov_fired;                /* omci.provisioned was published for this cycle */
	/* the refusal signatures of this cycle: class << 16 | action << 8 | result */
	u32 nsig;
	u32 sig[POL_DET_SIG_N];
	/* the downstream silence */
	bool down_seen;                 /* the provider sent something since omcid started */
	bool stall_fired;               /* omci.stall was published for the current silence */
	u64 down_ms;                    /* the newest downstream message */
	u32 marks;                      /* downstream MIB upload + upload next + MIB reset messages */
	u32 creates;                    /* downstream Create messages */
	u32 cr_base;                    /* creates at the newest mark */
	u32 svc;                        /* downstream Create REQUESTS of ME 268 / 47 / 266 (GEM port, bridge port) */
	/* the O5 silence */
	bool o5_armed;
	u64 o5_ms;
	/* counters (omcid's status `detect`, the tests) */
	u32 n_provisioned, n_refused, n_fresh, n_stall, n_routine, n_o5;
};

/* one refused answer as pol_det_tx found it */
struct pol_det_refusal {
	u16 cls, inst;
	u8 action, result;
	bool fresh;
};

void pol_det_init(struct pol_det *d);
/* one OMCI message the OLT sent (the frame as the ONU FIFO delivered it), at now: the counts, the silence's clock, the cycle.
 * Returns POL_DET_RESET when it is the OLT's MIB reset */
u32  pol_det_rx(struct pol_det *d, const u8 *m, u32 len, u64 now);
/* one upstream message as the driver accepted it (the policy stage's rewrites included): true = a refused answer, *r filled */
bool pol_det_tx(struct pol_det *d, const u8 *m, u32 len, struct pol_det_refusal *r);
void pol_det_seed(struct pol_det *d, bool down_before, u32 svc_before, u64 now);
/* the driver's PLOAM state event {cur, prev} at now: an entry into O5 arms the O5 silence check, leaving O5 ends it */
void pol_det_ploam(struct pol_det *d, u32 cur, u32 prev, u64 now);
/* at a tick: POL_DET_PROVISIONED / POL_DET_STALL / POL_DET_STALL_O5 found (each once); *routine for POL_DET_STALL.
 * quiet_ms = the set-up's quiet time (NGD_MIB_QUIET_MS) */
u32  pol_det_tick(struct pol_det *d, u64 now, u32 quiet_ms, bool *routine);
/* the next time pol_det_tick has something to decide (0 = nothing pending) */
u64  pol_det_next(const struct pol_det *d, u32 quiet_ms);

#endif
