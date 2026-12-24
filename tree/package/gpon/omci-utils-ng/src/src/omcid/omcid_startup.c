/* SPDX-License-Identifier: GPL-2.0-only */
#include "omcid.h"
#include "omcid_equip.h"   /* the OMCC store (omcid_omcc_version_set) */
#include "omcid_vlan.h"
#include "omcid_qos.h"     /* omcid_omcc_mask(ctx) */
#include "omcid_uni.h"     /* omci_api_uni_portmap_init */
#include "omcid_swimage.h" /* the ME 7 group's mode: the startup's download test-mode row */
#include "omcid_mcast.h"   /* the ANI exception meter (the multicast group owns its state: ME 309/65531 rate updates) */
#include "omcid_config.h"  /* OMCID_OPT_*: the keys given on the command line */
#include "omcid_persona.h" /* a failed driver request marks the RESOURCE REFUSAL's cause */
#include "../common/omng_build.h" /* OMNG_BUILD_RECORD: -v's line */
#include "str/str.h"
#include <string.h>

/* ================================================================================================= options */
static const char help_text[] = "omcid, the OMCI daemon of omci-utils-ng\n";

/* the build record the daemon hands in (omcid_opts_build_record): the omci-utils-ng package's first SOURCE line */
static const char *g_build_record;

void omcid_opts_build_record(const char *rec)
{
	g_build_record = rec;
}
static const char help_opts[] =
	"\nOptions:\n"
	"-l, --log                            Specify log file\n"
	"-o, --omcc                           Select OMCC version\n"
	"-p, --config-path                    Specify custom config path\n"
	"-c, --console                        Start console\n"
	"-t, --trace-ioctl                    Trace onu driver ioctls\n"
	"-d, --debug_level <number>           Default debug level for all modules\n"
	"                                     (0 - max level .. 4 - no output)\n"
	"-i, --iop-mask                       IOP option mask\n"
	"-g, --lct-port                       Specify UNI index to be used as local debug port (1..4)\n"
	"-m, --model                          Specify ONU layout model\n"
	"-h, --help                           Print help (this message) and exit\n"
	"-v, --version                        Print version information and exit\n";   /* (%u %u = 0, 4) */

static bool scan_num(const char *s, u32 base, u32 *out)
{
	u64 v = 0;
	bool neg = false, any = false;
	while (*s == ' ' || (*s >= '\t' && *s <= '\r'))
		s++;
	if (*s == '+' || *s == '-')
		neg = *s++ == '-';
	if (base == 0) {
		if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
			base = 16;
			s += 2;
		} else if (s[0] == '0') {
			base = 8;
		} else {
			base = 10;
		}
	}
	for (;; s++) {
		u32 d;
		if (*s >= '0' && *s <= '9') d = (u32)(*s - '0');
		else if (*s >= 'a' && *s <= 'f') d = (u32)(*s - 'a' + 10);
		else if (*s >= 'A' && *s <= 'F') d = (u32)(*s - 'A' + 10);
		else break;
		if (d >= base)
			break;
		v = v * base + d;
		if (v > 0xffffffffull)
			v = 0xffffffffull;
		any = true;
	}
	if (!any)
		return false;
	*out = neg ? (u32)(0u - (u32)v) : (u32)v;
	return true;
}

static int bad(strbuf *out, const char *what, char opt)
{
	if (out)
		sb_printf(out, "[omcid] %s value for argument '-%c'\n", what, opt);
	return 1;
}

static int opt_arm(struct omcid_opts *o, char c, const char *arg, strbuf *out)
{
	u32 v = 0;
	switch (c) {
	case 'h':
		if (out) {
			sb_puts(out, help_text);
			sb_puts(out, "Usage: omcid [options]\n");
			sb_puts(out, help_opts);
		}
		return 1;
	case 'v':
		if (out) {
			if (g_build_record && *g_build_record)
				sb_printf(out, "omcid, the OMCI daemon of %s\n", g_build_record);
			else
				sb_puts(out, "omcid, the OMCI daemon of omci-utils-ng (no build record: " OMNG_BUILD_RECORD " is missing)\n");
		}
		return 1;
	case 'c':
		o->console = true;
		return 0;
	case 't':   /* DATA: slot 17 = the default arm — accepted, no effect */
	case 'm':   /* DATA: slot 10 = the default arm — its argument is consumed, nothing stored */
		if (c == 't')
			o->trace = true;
		return 0;
	case 'd':
		if (!arg) return bad(out, "Missing", c);
		if (!scan_num(arg, 10, &v)) return bad(out, "Invalid", c);
		if (v > OMCID_LOG_LEVEL_MAX) {
			if (out) sb_printf(out, "omcid: -d %u is not a level 0-%d: ignored\n", v, OMCID_LOG_LEVEL_MAX);
			o->given |= OMCID_OPT_D;
			return 0;
		}
		o->dbg_level = (int)v;
		o->given |= OMCID_OPT_D;
		return 0;
	case 'l':
		if (!arg) return bad(out, "Missing", c);
		if (!*arg) return bad(out, "Invalid", c);
		o->log_path = arg;
		o->given |= OMCID_OPT_L;
		return 0;
	case 'o':
		if (!arg) return bad(out, "Missing", c);
		if (!scan_num(arg, 10, &v)) return bad(out, "Invalid", c);
		if (out) sb_printf(out, "[omcid] Use OMCC version 0x%02x\n", v);
		if (out && !omcid_omcc_known(v))
			sb_printf(out, "[omcid] OMCC version %u is not one omcid knows (128-134, 150, 160-164, 176-180): "
				     "the OLT is told 0x82\n", v);
		o->omcc = v;
		o->given |= OMCID_OPT_O;
		return 0;
	case 'p':
		if (!arg) return bad(out, "Missing", c);
		if (!*arg) return bad(out, "Invalid", c);
		o->mib_path = arg;
		o->given |= OMCID_OPT_P;
		return 0;
	case 'i':
		if (!arg) return bad(out, "Missing", c);
		if (!scan_num(arg, 0, &v)) return bad(out, "Invalid", c);
		if (out) sb_printf(out, "[omcid] Use IOP option mask 0x%08X\n", v);
		o->iop_mask = v;
		o->given |= OMCID_OPT_I;
		return 0;
	case 'g':
		if (!arg) return bad(out, "Missing", c);
		if (!scan_num(arg, 10, &v)) return bad(out, "Invalid", c);
		if (out) sb_printf(out, "[omcid] Use LAN %d as LCT debug port\n", (int)(v - 1));
		o->lct_port = (u8)v;
		o->given |= OMCID_OPT_G;
		return 0;
	default:
		return 0;
	}
}

static bool opt_has_arg(char c) { return c == 'o' || c == 'p' || c == 'l' || c == 'd' || c == 'i' || c == 'g' || c == 'm'; }

int omcid_opts_parse(struct omcid_opts *o, int argc, char *const argv[], strbuf *out)
{
	static const struct { const char *name; char c; } longs[] = {
		{ "omcc", 'o' }, { "config-path", 'p' }, { "help", 'h' }, { "version", 'v' }, { "console", 'c' },
		{ "trace-ioctl", 't' }, { "log", 'l' }, { "debug_level", 'd' }, { "iop-mask", 'i' }, { "lct-port", 'g' },
		{ "model", 'm' },
	};
	memset(o, 0, sizeof *o);
	o->lct_port = 0xFF;
	o->dbg_level = -1;
	for (int i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (!a || a[0] != '-' || !a[1])
			continue;
		if (a[1] == '-') {
			const char *nm = a + 2, *eq;
			char c = 0;
			u32 nl;
			if (!*nm)
				break;   /* "--": end of options */
			eq = strchr(nm, '=');
			nl = eq ? (u32)(eq - nm) : (u32)strlen(nm);
			for (u32 k = 0; k < ARRAY_LEN(longs); k++)
				if (strlen(longs[k].name) == nl && memcmp(longs[k].name, nm, nl) == 0)
					c = longs[k].c;
			if (!c) {
				if (out) sb_printf(out, "omcid: unrecognized option '%s'\n", a);
				continue;
			}
			if (opt_has_arg(c)) {
				const char *arg = eq ? eq + 1 : (i + 1 < argc ? argv[++i] : NULL);
				if (opt_arm(o, c, arg, out))
					return 1;
			} else if (opt_arm(o, c, NULL, out)) {
				return 1;
			}
			continue;
		}
		for (const char *p = a + 1; *p; p++) {
			char c = *p;
			if (!strchr("hvopctldigm", c)) {
				if (out) sb_printf(out, "omcid: invalid option -- '%c'\n", c);
				continue;   /* getopt's '?' falls in the default arm */
			}
			if (opt_has_arg(c)) {
				const char *arg = p[1] ? p + 1 : (i + 1 < argc ? argv[++i] : NULL);
				if (!arg) {
					if (out) sb_printf(out, "omcid: option requires an argument -- '%c'\n", c);
					break;   /* getopt returns '?' (ignored) */
				}
				if (opt_arm(o, c, arg, out))
					return 1;
				break;
			}
			if (opt_arm(o, c, NULL, out))
				return 1;
		}
	}
	return 0;
}

/* ================================================================================================= OMCC version */
void omcid_omcc_set(struct omci_ctx *ctx, u32 omcc)
{
	omcid_omcc_version_set(omcc > 0xffu ? 0u : (u8)omcc);
	ctx->omcc_mask = omcid_omcc_bit();
}

void omcid_run_defaults(struct omci_ctx *ctx)
{
	ctx->run.lct_port = 0xFF;
}

/* ================================================================================================= ioctls */
int omci_api_issue_fd(struct omci_ctx *ctx, int fd, u32 cmd, void *data, u32 size)
{
	static u32 none;   /* the per-device seams copy `size` bytes from data: never hand them NULL (FWD_TABLES_CLEANUP) */
	if (ctx && ctx->dev_issue_fd) {
		int rc = ctx->dev_issue_fd(ctx, fd, cmd, data, size);
		if (rc < 0)
			omcid_resource_mark(OMCID_RES_DRIVER);
		return rc;
	}
	if (!data)
		data = &none;
	if (fd == OMCID_FD_OPTIC || fd == OMCID_FD_OPTIC_EV)
		return omci_api_issue_optic(ctx, cmd, data, size);
	return omci_api_issue(ctx, cmd, data, size);
}

int omci_api_event_start(struct omci_ctx *ctx)
{
	u32 mask = OMCID_EVENT_MASK, mt = 0xffffffffu, one = 1;
	(void)omci_api_issue_fd(ctx, OMCID_FD_ONU_EV, OMCID_IOC_EVENT_ENABLE, &mask, 4);
	(void)omci_api_issue_fd(ctx, OMCID_FD_ONU_EV, OMCID_IOC_GPE_OMCI_MT_ENABLE_SET, &mt, 4);
	if (omci_api_issue_fd(ctx, OMCID_FD_OPTIC_EV, OMCID_IOC_OPTIC_EVENT_SET, &one, 4))
		return -1;
	{
		char tm[32];
		bool on = omcid_swimage_mode() == OMCID_SWDL_PRETEND;
		int rc;
		memset(tm, 0, sizeof tm);
		strlcpy(tm, on ? "omci_download_enable=1" : "omci_download_enable=0", sizeof tm);
		rc = omci_api_issue_fd(ctx, OMCID_FD_ONU_EV, OMCID_IOC_ONU_TEST_MODE_SET, tm, sizeof tm);
		omcid_swimage_test_mode_note(on, rc);
	}
	return 0;
}

int omci_api_init_seq(struct omci_ctx *ctx)
{
	u32 cap[7], gtc[15];
	memset(cap, 0, sizeof cap);
	if (omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_CAPABILITY_GET, cap, 28))
		return -1;   /* "Can't retrieve driver's capabilities" */
	memcpy(ctx->run.cap, cap, sizeof cap);
	if (omci_api_uni_portmap_init(ctx))
		return -1;   /* "LAN portmap get failed" + "Can't retrieve ONU LAN mapping" */
	memset(gtc, 0, sizeof gtc);
	if (omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GTC_CFG_GET, gtc, 58))
		return -1;   /* "Can't retrieve PLOAM emerg stop state" */
	ctx->run.emerg_stop = gtc[11] != 0;
	if (omci_api_event_start(ctx))
		return -1;   /* "Can't start event handling" */
	omci_api_mapper_reset(ctx);           /* no ioctl */
	return 0;
}

int omci_api_start_resume(struct omci_ctx *ctx)
{
	int rc = omci_api_ani_exception_meter_adopt(ctx);
	if (rc)
		return rc == -3 ? 3 : rc;
	return omci_api_sce_common_ip_handling(ctx, (u8)((omcid_omcc_mask(ctx) & 0x300u) == 0));
}

/* omci_api_start (every step's struct contents as the vendor's daemon issues them). Returns 0 or the failing step's result. The remote-device arm does
 * not exist for us (always local). */
int omci_api_start(struct omci_ctx *ctx)
{
	static const u32 exq[6][3] = { { 15, 180, 1 }, { 19, 176, 0 }, { 28, 176, 0 }, { 0, 176, 0 }, { 22, 181, 1 },
				       { 21, 176, 0 } };
	u32 fw[2], le, ll[13], ex[5], q[16], port[6];
	int rc;

	fw[0] = fw[1] = 0;
	if (omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_SCE_VERSION_GET, fw, 8))
		return -1;                                   /* "Can't retrieve firmware version" */
	le = 0;
	if (omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_ONU_LINE_ENABLE_GET, &le, 4) == 0 && le == 1)
		return omci_api_start_resume(ctx);
	for (u32 i = 0; i < 13; i++)
		ll[i] = 1;
	rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_LL_MODULES_ENABLE, ll, 52);
	if (rc)
		return rc;
	if (ctx->run.before_line)
		ctx->run.before_line(ctx);
	le = 1;
	rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_ONU_LINE_ENABLE_SET, &le, 4);
	if (rc)
		return rc;
	if (ctx->run.now_ms)
		ctx->run.line_ms = ctx->run.now_ms();
	for (u32 i = 0; i < 6; i++) {
		ex[0] = exq[i][0]; ex[1] = exq[i][1]; ex[2] = exq[i][2]; ex[3] = 0; ex[4] = 0;
		rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_EXC_QUEUE_CFG_SET, ex, 20);
		if (rc)
			return rc;
	}
	memset(q, 0, sizeof q);   /* stock reuses one stack struct (uninitialised the first time); the driver reads w0 */
	for (u32 i = 0; i < 8; i++) {
		q[0] = 160 + i;
		rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_EGRESS_QUEUE_CFG_GET, q, 64);
		if (rc)
			return rc;   /* "Egress queue %u cfg get failed" */
		q[3] = 0; q[5] = 0; q[4] = 0;
		q[7] = 40;
		q[6] = 128; q[8] = 128; q[9] = 128; q[10] = 128; q[11] = 128; q[12] = 128;
		rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_EGRESS_QUEUE_CFG_SET, q, 64);
		if (rc)
			return rc;   /* "Egress queue %u cfg set failed" */
	}
	memset(port, 0, sizeof port);
	port[0] = 68;
	rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_EGRESS_PORT_CFG_GET, port, 24);
	if (rc)
		return rc;
	port[2] = port[3] = port[4] = port[5] = 128;
	rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_EGRESS_PORT_CFG_SET, port, 24);
	if (rc)
		return rc;
	for (u32 i = 0; i < 8; i++) {
		q[0] = 176 + i;
		rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_EGRESS_QUEUE_CFG_GET, q, 64);
		if (rc)
			return rc;
		q[3] = 512;
		rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_EGRESS_QUEUE_CFG_SET, q, 64);
		if (rc)
			return rc;
	}
	rc = omci_api_ani_exception_meter_create(ctx);
	if (rc)
		return rc == -3 ? 3 : rc;
	return omci_api_sce_common_ip_handling(ctx, (u8)((omcid_omcc_mask(ctx) & 0x300u) == 0));
}

int omci_api_mib_destroy_tail(struct omci_ctx *ctx)
{
	u32 sce[44];
	int rc;
	(void)omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_FWD_TABLES_CLEANUP, NULL, 0);
	rc = omci_api_ani_exception_meter_reset(ctx);
	if (rc != 0 && rc != 4)
		return -13;          /* "DRV ERR(%d) ANI exception meter reset failed" */
	memset(sce, 0, sizeof sce);
	rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_SCE_CONSTANTS_GET, sce, OMCID_SCE_CONSTANTS_SIZE);
	if (rc == 0 && sce[30] != 0) {
		u32 mid = sce[29] & 0xffu;
		rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_METER_DELETE, &mid, 4);
		if (rc == 0) {
			sce[29] = 0;
			sce[30] = 0;
			rc = omci_api_issue_fd(ctx, OMCID_FD_ONU, OMCID_IOC_GPE_SCE_CONSTANTS_SET, sce,
					       OMCID_SCE_CONSTANTS_SIZE);
		}
	}
	if (rc != 0 && rc != 4)
		return -13;          /* "DRV ERR(%d) UXC meter delete failed" */
	return 0;
}
