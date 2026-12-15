/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_TABLE_H
#define OMCID_TABLE_H
#include "omcid.h"
#include "base/base.h"

#define OMCID_TBL_COPY_NUM         5u
#define OMCID_TBL_COPY_MAX         4096u
#define OMCID_TBL_COPY_TIMEOUT_MS  60000u
#define OMCID_TBL_NEXT_BASELINE    29u
#define OMCID_TBL_NEXT_EXTENDED    1963u
#define OMCID_TBL_SET_TABLE_MAX    1966u  /* the Set-table payload is capped at min(len - 2, 1966) */

struct omci_tbl_class {
	u16 tbl_mask;   /* the class's table attributes (bit 0x8000 >> (n-1)) */
	enum omci_result (*copy)(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap,
				 u32 *size);
	int (*update)(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *new_data, u16 mask);
	/* the vendor daemon's per-class table iterator (the MCC's, of 281/309/310/65531 — DATA: their records carry it, 171 does not).
	 * The multicast group owns its shape; NULL here. */
	const void *(*ops)(struct omci_ctx *ctx, struct me *me, u8 attr);
	u32 (*need)(struct omci_ctx *ctx, const struct me *me, u8 attr);   /* + ctx (311's AGL asks the MCC) */
};

/* the copy timeout's clock (monotonic ms). NULL (the default, and the unit test's unless it sets one) = copies never expire
 * by time — they are still replaced/evicted exactly as stock does. The daemon wires mono_ms (see README). */
void omci_tbl_clock_set(u64 (*now_ms)(void));
u8 omci_tbl_get_attr(struct mib *mib, const struct me *me, u16 mask);
void omci_tbl_copy_reset(void);   /* drop every latched copy (process start / tests) */

enum omci_result omci_tbl_get(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			      const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omci_tbl_get_next(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				   const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omci_tbl_set(struct omci_ctx *ctx, struct mib *mib, struct me *me,
			      const struct omci_msg *req, struct omci_rsp *rsp);
enum omci_result omci_tbl_set_table(struct omci_ctx *ctx, struct mib *mib, struct me *me,
				    const struct omci_msg *req, struct omci_rsp *rsp);

/* helpers shared with the class code */
const struct me_attr *omci_tbl_attr(const struct me_class *cls, u8 number);   /* NULL if the class lacks it */
static inline u16 omci_attr_bit(u8 n) { return (u16)(0x8000u >> (n - 1u)); }

#endif
