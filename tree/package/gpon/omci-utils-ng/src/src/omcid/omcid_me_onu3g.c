/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_alarm.h"
#include "omcid_onu3g.h"
#include "omcid_persona.h"
#include "omcid_table.h"
#include "base/base.h"
#include <string.h>

#define C441 441u
/* data layout: attribute n at its offset, the two table attributes keep a 2-byte placeholder (their rows are not stored) */
enum { O_FLASH = 0, O_REASON = 1, O_TOTAL = 2, O_VALID = 4, O_NEXT = 6, O_TBL6 = 8, O_SNAP = 10, O_TBL8 = 11, O_RESET = 13,
       DATA_SIZE = 14 };
#define TOTAL_SNAPSHOTS 10u        /* the vendor's default: 10 */
#define BIT(n) ((u16)(0x8000u >> ((n) - 1)))
#define WRITABLE (BIT(7) | BIT(9))
#define TABLES (BIT(6) | BIT(8))
#define DEFINED 0xff80u            /* attributes 1-9 */

static const struct me_attr onu3g_attrs[] = {
	{ 1, 1, O_FLASH, 1, 0, "Flash memory performance value" },
	{ 2, 1, O_REASON, 1, 0, "Latest restart reason" },
	{ 3, 2, O_TOTAL, 1, 0, "Total number of status snapshots" },
	{ 4, 2, O_VALID, 1, 0, "Number of valid status snapshots" },
	{ 5, 2, O_NEXT, 1, 0, "Next status snapshot index" },
	{ 6, 2, O_TBL6, 1, 0, "Status snapshot record table" },
	{ 7, 1, O_SNAP, 0, 1, "Snap action" },
	{ 8, 2, O_TBL8, 1, 0, "Most recent status snapshot" },
	{ 9, 1, O_RESET, 0, 1, "Reset action" },
};

/* ------------------------------------------------------------------------------------------- the restart reason */
static bool (*g_boot_src)(struct omci_ctx *ctx, struct omcid_onu3g_boot *b);
static bool g_have_code, g_set_ok, g_lost;
static u8 g_code;

void omcid_onu3g_boot_source(bool (*fn)(struct omci_ctx *ctx, struct omcid_onu3g_boot *b))
{
	g_boot_src = fn;
	g_have_code = g_set_ok = g_lost = false;
}

/* Nokia's code for our last reset (the order is sal_get_latest_restart_reason's precedence where ours overlaps it: a crash
 * record first, then U-Boot's hardware answer, then the requester of a software reboot) */
u8 omcid_onu3g_code(const struct omcid_onu3g_boot *b)
{
	if (!b)
		return OMCID_ONU3G_UNKNOWN;
	if (b->panic)
		return OMCID_ONU3G_CRASH;
	if (b->uboot == OMCID_BOOT_WATCHDOG)
		return OMCID_ONU3G_CRASH;               /* "Watchdog" -> 8 (kmsg.ko "watchdog timeout") */
	if (b->uboot == OMCID_BOOT_POWER_ON)
		return OMCID_ONU3G_POWER;
	if (b->who[0])                              /* a reboot of ours: "omci-ng: reboot requested by <who>:" */
		return str_eq(b->who, "omcid") ? OMCID_ONU3G_OMCI : OMCID_ONU3G_APP;   /* omciMgr in the trace -> 1, else 9 */
	if (b->uboot == OMCID_BOOT_SOFTWARE)
		return OMCID_ONU3G_APP;                 /* a software reboot nothing of ours asked for: a command -> 9 */
	return OMCID_ONU3G_UNKNOWN;                 /* the reset pin, a PLOAM reset, unread: no Nokia word matches -> 0 */
}

/* the pure readers of omcid_sys_boot.c's inputs */
bool omcid_boot_parse_reg(const char *reply, u32 *value)
{
	/* "errorcode=0 form=32 value=0x4 " (the driver CLI's onurg answer: luci.gpon onu_reg reads the same) */
	const char *v;
	u32 x = 0, nd = 0;
	if (!reply || !str_startswith(reply, "errorcode=0 ") || !(v = strstr(reply, "value=0x")))
		return false;
	for (v += 8; nd < 8; v++, nd++) {
		char c = *v;
		u32 d;
		if (c >= '0' && c <= '9')
			d = (u32)(c - '0');
		else if ((c | 0x20) >= 'a' && (c | 0x20) <= 'f')
			d = (u32)((c | 0x20) - 'a' + 10);
		else
			break;
		x = x << 4 | d;
	}
	if (!nd)
		return false;
	*value = x;
	return true;
}

/* the LAST "omci-ng: reboot requested by <who>:" of a kernel log text (src/common/omng_reboot.c step 2b writes it) */
bool omcid_boot_parse_who(const char *log, u32 len, char *who, u32 cap)
{
	static const char key[] = "omci-ng: reboot requested by ";
	const u32 kl = (u32)sizeof key - 1u;
	char cur[32];
	bool found = false;
	if (!log || !who || cap < 2)
		return false;
	who[0] = 0;
	for (u32 i = 0; i + kl < len; i++) {
		u32 j = 0;
		if (memcmp(log + i, key, kl) != 0)
			continue;
		for (i += kl; i < len && j + 1 < sizeof cur && log[i] != ':' && log[i] != '\n' && log[i] != ' '; i++)
			cur[j++] = log[i];
		cur[j] = 0;
		if (j > 0 && i < len && log[i] == ':') {
			strlcpy(who, cur, cap);
			found = true;
		}
	}
	return found;
}

bool omcid_boot_parse_panic(const char *log, u32 len)
{
	static const char *const words[] = { "Kernel panic", "Oops", NULL };
	static const char req[] = "omci-ng: reboot requested by ";
	const u32 rl = (u32)sizeof req - 1u;
	u32 from = 0;
	bool hit = false;
	if (!log)
		return false;
	for (u32 i = 0; i + rl <= len; i++)
		if (memcmp(log + i, req, rl) == 0) {
			for (from = i + rl; from < len && log[from] != '\n'; from++)
				;   /* (after the whole line: its free reason text never reads as the kernel's words) */
		}
	for (u32 w = 0; words[w] && !hit; w++) {
		u32 kl = (u32)strlen(words[w]);
		for (u32 i = from; i + kl <= len && !hit; i++)
			hit = memcmp(log + i, words[w], kl) == 0;
	}
	return hit;
}

static u8 restart_code(struct omci_ctx *ctx)
{
	if (g_lost)
		return 0;
	if (!g_have_code) {
		struct omcid_onu3g_boot b;
		memset(&b, 0, sizeof b);
		g_code = g_boot_src && g_boot_src(ctx, &b) ? omcid_onu3g_code(&b) : OMCID_ONU3G_UNKNOWN;
		g_have_code = true;
	}
	return g_code;
}

/* ------------------------------------------------------------------------------------------------ the handlers */
static void onu3g_init(struct mib *mib, struct me *me)
{
	memset(me->data, 0, DATA_SIZE);
	me->data[O_REASON] = restart_code(mib ? mib->ctx : NULL);
	set_be16(me->data + O_TOTAL, TOTAL_SNAPSHOTS);
}

/* the MIB build's path (mib_me_create_ex): the image patched with the values above, whatever a template line held */
static enum omci_result onu3g_init_ex(struct omci_ctx *ctx, struct mib *mib, struct me *me, const u8 *init_data)
{
	return mib_me_init_patched(ctx, mib, me, init_data, onu3g_init);
}

/* the snapshot archive's bytes (none: the module keeps no snapshot store) */
static enum omci_result onu3g_tbl_copy(struct omci_ctx *ctx, struct mib *mib, struct me *me, u8 attr, u8 *buf, u32 cap,
				       u32 *size)
{
	(void)ctx; (void)mib; (void)me; (void)attr; (void)buf; (void)cap;
	*size = 0;
	return OMCI_MR_OK;
}

/* a Get answer in the generic Get's frame (omcid_me_base.c omci_generic_get_failed): result, attribute mask, values, the optional
 * and execution masks */
static void get_rsp(const struct omci_msg *req, struct omci_rsp *rsp, u8 result, u16 amask, const u8 *vals, u32 nv, u16 opt,
		    u16 exec)
{
	static const u8 pad[OMCI_BASELINE_GET_VALUES_MAX];
	omci_rsp_put_u8(rsp, result);
	omci_rsp_put_be16(rsp, amask);
	if (req->extended) {
		omci_rsp_put_be16(rsp, opt);
		omci_rsp_put_be16(rsp, exec);
		omci_rsp_put_bytes(rsp, vals, nv);
	} else {
		omci_rsp_put_bytes(rsp, vals, nv);
		omci_rsp_put_bytes(rsp, pad, OMCI_BASELINE_GET_VALUES_MAX - nv);
		omci_rsp_put_be16(rsp, opt);
		omci_rsp_put_be16(rsp, exec);
	}
}

static enum omci_result onu3g_get(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				  struct omci_rsp *rsp)
{
	u16 mask, undef, opt, exec, amask = 0;
	u8 vals[OMCI_EXT_CONTENT_MAX];
	u32 nv = 0;
	u8 result;
	(void)ctx; (void)mib;
	if (req->content_len < 2) {
		omci_rsp_put_u8(rsp, (u8)OMCI_MR_PROC_ERR);
		return OMCI_MR_PROC_ERR;
	}
	mask = get_be16(req->content);
	undef = (u16)(mask & ~DEFINED);
	if (undef) {   /* the stack's rule for a bit past the class's count (Nokia's parser: 3, before omciMgr sees the request) */
		result = omcid_get_result(mask, undef, 0, &amask, &opt, &exec);
		get_rsp(req, rsp, result, 0, NULL, 0, opt, exec);
		return (enum omci_result)result;
	}
	if ((mask & TABLES) == TABLES || (mask & WRITABLE) || !mask) {
		/* two table attributes, a write-only attribute or nothing asked (each refused by Nokia's parser):
		 * 3, the result alone */
		get_rsp(req, rsp, (u8)OMCI_MR_PARAM_ERR, 0, NULL, 0, 0, 0);
		return OMCI_MR_PARAM_ERR;
	}
	if ((mask & TABLES) && !(mask & ~TABLES)) {
		/* one table attribute alone: its archive's size (0), the mask byte "attribute 8 asked" (as Nokia's parser) */
		u8 sz[4] = { 0, 0, 0, 0 };
		get_rsp(req, rsp, (u8)OMCI_MR_OK, (u16)((mask & BIT(8)) ? BIT(8) : 0), sz, 4, 0, 0);
		return OMCI_MR_OK;
	}
	for (u8 n = 1; n <= 9; n++) {
		const struct me_attr *a = &onu3g_attrs[n - 1];
		if (!(mask & BIT(n)))
			continue;
		if (TABLES & BIT(n)) {
			memset(vals + nv, 0, 4);   /* beside scalars: 4 zero bytes (as Nokia's parser serialises it) */
			nv += 4;
		} else {
			memcpy(vals + nv, me->data + a->offset, a->size);
			nv += a->size;
		}
		amask |= BIT(n);
	}
	get_rsp(req, rsp, (u8)OMCI_MR_OK, amask, vals, nv, 0, 0);
	return OMCI_MR_OK;
}

static enum omci_result onu3g_set(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				  struct omci_rsp *rsp)
{
	u16 mask;
	u32 at = 2;
	if (req->content_len < 2) {
		omcid_set_rsp(rsp, OMCI_MR_PROC_ERR, 0, 0);
		return OMCI_MR_PROC_ERR;
	}
	mask = get_be16(req->content);
	if (mask & (u16)~WRITABLE) {   /* as Nokia's parser: a bit outside the writable mask -> 3 */
		omcid_set_rsp(rsp, OMCI_MR_PARAM_ERR, 0, 0);
		return OMCI_MR_PARAM_ERR;
	}
	if ((mask & BIT(7)) && at < req->content_len)
		me->data[O_SNAP] = req->content[at++];
	if (mask & BIT(9)) {
		if (at >= req->content_len) {
			omcid_set_rsp(rsp, OMCI_MR_PROC_ERR, 0, 0);
			return OMCI_MR_PROC_ERR;
		}
		me->data[O_RESET] = req->content[at];
		memset(me->data + O_VALID, 0, 4);
	}
	{
		g_set_ok = true;   /* on the mib-change list: a later OLT MIB reset runs set_to_default */
		if (mib)
			mib_data_sync_bump(mib);
	}
	omcid_set_rsp(rsp, OMCI_MR_OK, 0, 0);
	if (mask & BIT(9))
		(void)omcid_avc_send_empty(ctx, me);   /* after the reset action: class 441 instance 0, mask 0 */
	return OMCI_MR_OK;
}

/* MIB build (ctx NULL) and every rebuild: an OLT MIB reset after a successful Set zeroes the restart reason for the rest of the
 * process (the vendor's reset of the listed ME; the reason is read only at construction) */
static void onu3g_reset(struct omci_ctx *ctx)
{
	if (ctx && ctx->mib && g_set_ok && ctx->mib->last_reset_by == OMCID_ORIGIN_OLT)
		g_lost = true;
	if (ctx && ctx->mib && ctx->mib->last_reset_by == OMCID_ORIGIN_OLT)
		g_set_ok = false;
}

static bool onu3g_front(const struct omci_msg *req, struct omci_rsp *rsp)
{
	u8 res;
	if (req->action == OMCI_ACT_CREATE || req->action == OMCI_ACT_DELETE)
		res = (u8)OMCI_MR_NOT_SUPPORTED;
	else if ((req->action == OMCI_ACT_SET || req->action == OMCI_ACT_SET_TABLE) && req->content_len >= 2 &&
		 (get_be16(req->content) & (u16)~WRITABLE))
		res = (u8)OMCI_MR_PARAM_ERR;
	else if (req->action == OMCI_ACT_GET && req->instance != 0 && req->content_len >= 2) {
		/* a Get of an absent instance: Nokia's parser's own mask checks come first — a bit
		 * past attribute 9 through the stack's rule (Nokia's 3), nothing asked or both tables 3; any other mask goes on (5) */
		u16 mask = get_be16(req->content), undef = (u16)(mask & ~DEFINED), am = 0, opt = 0, exec = 0;
		if (undef) {
			u8 r = omcid_get_result(mask, undef, 0, &am, &opt, &exec);
			get_rsp(req, rsp, r, 0, NULL, 0, opt, exec);
			return true;
		}
		if (mask && (mask & TABLES) != TABLES)
			return false;
		get_rsp(req, rsp, (u8)OMCI_MR_PARAM_ERR, 0, NULL, 0, 0, 0);
		return true;
	} else
		return false;
	omci_rsp_put_u8(rsp, res);
	return true;
}

/* a Get next: both tables are always empty (getOnt3gInfo fills nothing), so Nokia's parser finds nothing latched — 3, every other
 * byte 0 (no mask echoed) */
static enum omci_result onu3g_get_next(struct omci_ctx *ctx, struct mib *mib, struct me *me, const struct omci_msg *req,
				       struct omci_rsp *rsp)
{
	(void)ctx; (void)mib; (void)me; (void)req;
	omci_rsp_put_u8(rsp, (u8)OMCI_MR_PARAM_ERR);
	return OMCI_MR_PARAM_ERR;
}

static const struct omci_tbl_class onu3g_tbl = { .tbl_mask = TABLES, .copy = onu3g_tbl_copy };

static const struct me_class me_onu3g = {
	.class_id = C441, .name = "ONU3-G",
	.attrs = onu3g_attrs, .nattr = (u8)ARRAY_LEN(onu3g_attrs), .data_size = DATA_SIZE,
	.init = onu3g_init, .init_ex = onu3g_init_ex,
	.tbl = &onu3g_tbl,
	.persona_gated = true,
	.front = onu3g_front,
	.actions = {
		[OMCI_ACT_GET]      = onu3g_get,
		[OMCI_ACT_GET_NEXT] = onu3g_get_next,
		[OMCI_ACT_SET]      = onu3g_set,
	},
};

static const struct me_class *const onu3g_classes[] = { &me_onu3g };
static const u16 onu3g_defaults[] = { C441 };
static const struct omcid_group onu3g_group = {
	.name = "onu3g", .classes = onu3g_classes, .nclasses = 1, .default_ids = onu3g_defaults, .ndefault = 1,
	.reset = onu3g_reset,
};
OMCID_GROUP(onu3g_group);
