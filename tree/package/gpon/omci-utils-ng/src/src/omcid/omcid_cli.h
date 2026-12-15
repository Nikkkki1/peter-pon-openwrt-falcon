/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_CLI_H
#define OMCID_CLI_H
#include "omcid.h"

#include "../common/omci_cli.h"

void omcid_cli_request(struct omci_ctx *ctx, struct mib *mib, char *req, u32 len, strbuf *out);

typedef int (*omcid_cli_rx_fn)(struct omci_ctx *ctx, struct mib *mib, const u8 *frame, u32 len);
void omcid_cli_set_rx(omcid_cli_rx_fn fn);

typedef void (*omcid_cli_stdout_fn)(const char *text, u32 len);
void omcid_cli_set_stdout(omcid_cli_stdout_fn fn);

struct omcid_cli_file_ops {
	long (*size)(const char *path);
	long (*read)(const char *path, u32 offset, u8 *buf, u32 n);
};
void omcid_cli_set_file_ops(const struct omcid_cli_file_ops *ops);

u32  omcid_cli_action_timeout(void);
bool omcid_cli_quit_requested(void);
void omcid_cli_reset(void);            /* the module's own state back to the process-start values (tests) */

#include "omcid_table.h"     /* OMCID_TBL_COPY_MAX */
#include "omcid_alarm.h"     /* OMCID_ALARM_BITMAP_SIZE */
#include "str/str.h"
#include <unistd.h>
#include <poll.h>
enum { OMCID_MER_VAL = 0, OMCID_MER_ROWS, OMCID_MER_TBLERR };
struct omcid_mer_attr {
	u8  n, size, fmt, kind;      /* kind: OMCID_MER_* */
	u16 prop, off;               /* OMCID_AP_*; VAL: the value's offset in data[] */
	bool skipped;                /* a TABLE attribute whose copy was not made (values off, or not asked for) */
	const char *name;
	u32 toff, tlen;              /* ROWS: the copy's bytes in tbl[] */
};
struct omcid_mer {
	int err;                     /* 0, or the pipe's errorcode: -8 no class, -11 no ME, -14 interval >= 3 */
	u16 class_id, inst, cprop;   /* cprop: the class property word (OMCID_MP_*) */
	const char *name, *upload;   /* the class name; meg's "Upload" word: yes / no / no_pm */
	struct me *me;
	bool values, has_alarms;     /* has_alarms false = meg's "-" */
	u8  alarms[OMCID_ALARM_BITMAP_SIZE];
	u8  nattr;
	u8  layout;
	u16 added;
	struct omcid_mer_attr at[16];   /* the attributes meg prints at this OMCC, in number order */
	u8  data[OMCID_ME_DATA_MAX + 256];   /* the ME through every getter (zero past OMCID_ME_DATA_MAX) */
	u32 tlen;
	u8  tbl[16u * OMCID_TBL_COPY_MAX];
};
/* one ME into r: values false = no getter and no table copy (md's list); want = the attributes whose TABLE copy is made
 * (0xFFFF = all, as the dump). Returns r->err. */
int  omcid_mer_collect(struct omci_ctx *ctx, struct mib *mib, u16 class_id, u16 inst, u32 interval, u16 want,
		       bool values, struct omcid_mer *r);
/* the same of a SHOWN entity (omcid_present.h: an id the model states and the MIB does not hold), as the OLT reads it: its
 * layout's attributes, its image (the model's values, the OLT's kept writes); no getter, no alarm, no table rows (the store's) */
struct omcid_present_ent;
int  omcid_mer_collect_shown(struct omci_ctx *ctx, struct mib *mib, struct omcid_present_ent *e, u16 want, bool values,
			     struct omcid_mer *r);
struct omcid_mer *omcid_mer_scratch(void);            /* the one static record (the daemon has no heap) */
const char *omcid_mer_type_name(u8 fmt);              /* PTR BF SINT UINT STR ENUM TBL, "" outside 1..7 */
void omcid_mer_props(u16 prop, char out[12]);         /* meg's 11-letter property string RWSAOUTPNEY / '-' */
/* the next ME in md's order (class array ascending, instances ascending), NULL past the last; prev NULL = the first */
struct me *omcid_mib_walk(struct mib *m, struct me *prev);
/* meadg's core: the attribute's size (-8 / -7), the ME (-11) and its validity at this OMCC (-14), one me_read; out gets
 * the value (*size bytes: 0 past the image), *size the model size */
int  omcid_core_attr_get(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, u32 attr, u8 *out, u32 cap, u32 *size);
int  omcid_core_attr_check(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, u32 attr);   /* the same, no read */
int  omcid_core_attr_set(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, u32 attr, const u8 *val, int nval,
			 bool avc, bool *changed, bool *avc_sent);
/* meads's core for n (1..16) attributes of one ME written as ONE write — every value staged on one image, the
 * class validate run once on it (the overlay's ME 171 association type + pointer: omcid_cli.c has the contract) */
struct omcid_attr_val { u32 attr; const u8 *val; int nval; };
int  omcid_core_attrs_set(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, const struct omcid_attr_val *av, u32 n,
			  bool avc, bool *changed, bool *avc_sent);
/* mec's core: one template line (cut at 1023 bytes) through the template's own parser -> the create; 0 = a class not in
 * the MIB (nothing made), as mec */
int  omcid_core_create_line(struct omci_ctx *ctx, struct mib *mib, const char *line);
/* the same create from a built image (the overlay's LOCAL instances, omcid_overlay.c): flags OMCID_MECREATE_* */
int  omcid_core_create(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst, u32 flags, const u8 *image);
int  omcid_core_delete(struct omci_ctx *ctx, struct mib *mib, u16 cls, u16 inst);   /* med's core: 0 / -11 */

/* ------------------------------------------------------- the texts (omcid_cli_text.c: usage texts, dump lines, names) */
extern const char omcid_cli_usage_md[], omcid_cli_usage_mda[], omcid_cli_usage_meg[], omcid_cli_usage_meadg[],
	omcid_cli_usage_meads[], omcid_cli_usage_mec[], omcid_cli_usage_med[], omcid_cli_usage_rmr[],
	omcid_cli_usage_meas[], omcid_cli_usage_atg[], omcid_cli_usage_ats[], omcid_cli_usage_mng[],
	omcid_cli_usage_help[];
extern const char omcid_cli_usage_cda[], omcid_cli_usage_cdx[], omcid_cli_usage_mdx[], omcid_cli_usage_cg[],
	omcid_cli_usage_dlg[], omcid_cli_usage_dls[], omcid_cli_usage_dmlg[], omcid_cli_usage_dmls[], omcid_cli_usage_vig[],
	omcid_cli_usage_omcivg[], omcid_cli_usage_cpg[], omcid_cli_usage_meis[], omcid_cli_usage_mecg[],
	omcid_cli_usage_meaog[], omcid_cli_usage_meatg[], omcid_cli_usage_meavg[], omcid_cli_usage_meapg[],
	omcid_cli_usage_measg[], omcid_cli_usage_rms[], omcid_cli_usage_acoff[], omcid_cli_usage_acon[], omcid_cli_usage_ie[],
	omcid_cli_usage_what[], omcid_cli_usage_quit[], omcid_cli_what[];
extern const char omcid_cli_legend[], omcid_cli_md_rule[], omcid_cli_dash[];
extern const char omcid_cli_usage_img[], omcid_cli_usage_ims[], omcid_cli_usage_mps[], omcid_cli_usage_aas[],
	omcid_cli_usage_fe[], omcid_cli_usage_asnr[], omcid_cli_usage_mr[], omcid_cli_usage_ac[], omcid_cli_usage_pe[],
	omcid_cli_usage_meag[], omcid_cli_usage_swiu[], omcid_cli_usage_almd[], omcid_cli_almd_rule[], omcid_cli_almd_head[];
struct omcid_cli_map_name { u32 type, count; const char *name; };
struct omcid_cli_get_mask { u16 class_id, mask; };                  /* the attributes `ac` announces (attribute 1 = 0x8000) */
extern const struct omcid_cli_map_name omcid_cli_map_names[];
extern const u32 omcid_cli_map_names_n;
extern const struct omcid_cli_get_mask omcid_cli_get_masks[];
extern const u32 omcid_cli_get_masks_n;

int  omcid_dbg_module_level_set(u32 module, u32 level);   /* -2 module >= 11 or level >= 5 */
int  omcid_dbg_module_level_get(u32 module, u32 *level);  /* -3 NULL, -2 (level 0) module >= 11 */
int  omcid_dbg_level_set(u32 level);                      /* every module; -2 level >= 5 (main's -d too) */
void omcid_dbg_mib_reset(void);                           /* mib_reset's save / restore of the levels */

/* the event's type and its {interface, action} strings as blobmsg_parse left them (NULL = absent / not a string): false =
 * nothing to do (another event, a field missing); else ifname = the 16-byte cut of the interface, *up = action "ifup" */
bool omcid_ubus_iface_event(const char *type, const char *iface, const char *action, char *ifname, u32 ifcap, bool *up);

int omcid_ifevent(struct omci_ctx *ctx, struct mib *mib, const char *ifname, bool up);
int omcid_ifevent_follow(struct omci_ctx *ctx, struct mib *mib, const char *ifname, bool up);

void omcid_ubus_sys_start(u64 now);               /* first connect attempt (never fails: retried every 5 s) */
void omcid_ubus_sys_pollfd(struct pollfd *pf);
u64  omcid_ubus_sys_next_due(void);
void omcid_ubus_sys_service(struct omci_ctx *ctx, struct mib *mib, short revents, u64 now);
void omcid_ubus_sys_flush(u32 budget_ms);          /* the exit: the queued netifd requests sent and answered (bounded) */
struct omcid_api_env;
void omcid_ubus_api_setup(struct omci_ctx *ctx, struct mib *mib, const struct omcid_api_env *env);
bool omcid_ubus_api_step(struct omci_ctx *ctx, struct mib *mib);
void omcid_ifevent_stored(struct mib *mib, const struct me *me, const u8 *image);

#endif
