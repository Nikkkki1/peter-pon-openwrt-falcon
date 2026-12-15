/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_ALU_H
#define OMCID_ALU_H

#include "base/base.h"

struct mib;
struct me;
struct omci_ctx;

#define OMCID_ALU_US 1u   /* the upstream IGMP control was set to 0 (the UNI's 65297) */
#define OMCID_ALU_DS 2u   /* the downstream control and TCI came from the UNI's 65305 row for 65297's MCVid */

/* the multicast subscriber sub (ME 310 instance)'s controls as its profile gives them (309 attrs 5 / 16): what the G-010G-R's
 * daemon makes of them on an ISAM 4.0 — the OMCID_ALU_* bits of what it decided (0 = nothing: not in force, no ME 47 / 65297);
 * us_inst / ds_inst (NULL = not wanted) = the 65297 / 65305 instance that decided */
u8 omcid_alu_mc_tags(struct mib *mib, u16 sub, u8 *us_ctrl, u8 *ds_ctrl, u16 *ds_tci, u16 *us_inst, u16 *ds_inst);
/* the dispatcher, after an OLT Set its class carried out (mask = the Set's): a 65305 table row taken, and for a 65297 Set or a
 * 65305 row every ME 310 programmed again (the daemon's connection timer) — nothing for any other class, or not in force */
void omcid_alu_olt_set(struct omci_ctx *ctx, struct mib *mib, const struct me *me, u16 mask);
/* in force: the family CIG's MecMgr, the build's kept OLT an ISAM 4.0 (ALCL, version bytes 4-5 = 00 02) */
bool omcid_alu40(void);
/* the tests: the tx mode the rows give VID vid on 65305 instance inst (0 = none) */
u8 omcid_alu_tx_mode(const struct mib *mib, u16 inst, u16 vid);

#endif
