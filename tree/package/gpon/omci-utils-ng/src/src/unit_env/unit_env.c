/* SPDX-License-Identifier: GPL-2.0-only */
#include "ue.h"
#include "omng_env.h"
#include "omng_envguard.h"
#include "omng_flashbad.h"
#include "omng_bootslot.h"
#include "omng_jffs2.h"
#include "omng_status.h"
#include "omng_paths.h"
#include "co_pure.h"
#include "omng_cmdline.h"
#include "gpon_keys.h"   /* gk_flag, THE flag truth rule */
#include "io/io.h"
#include "mono/mono.h"
#include "proc/proc.h"
#include "slog/slog.h"
#include "ucf/ucf.h"
#include "omng_mac_home.h"   /* THE MAC rule: the archive's MACs in force */
#include "arena/arena.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <syslog.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <sys/ioctl.h>
#include <stdarg.h>
#include "mtd/mtd.h"
#include "omng_reboot.h"
#include "co_goi.h"
#include "crc32/crc32.h"
#include "sha256/sha256.h"
#include <time.h>
#include <sys/file.h>

extern char **environ;                 /* POSIX: the program declares it (musl: <unistd.h> only with _GNU_SOURCE) */

#ifndef UNIT_ENV_MTD_WRITE
#define UNIT_ENV_MTD_WRITE 0
#endif
#define UE_VERSION "omci-utils-ng unit_env 1"
#define UE_TAR "/bin/tar"
#define UE_DOOR_UID "/sys/kernel/debug/spi-falcon/flash_health/unique_id"
#define UE_FILE_MAX (8u << 20)

static bool g_json, g_quiet;

#ifdef UE_TEST_HOOKS
static u32 g_cut_at, g_steps;
static bool g_cut_partial;             /* $UE_CUT_PARTIAL: a cut at an "erase" step leaves that block half erased (the reset) */
static void cut(const char *what)
{
	g_steps++;
	if (g_cut_at && g_steps == g_cut_at) {
		dprintf(1, "cut at step %u (%s)\n", g_steps, what);
		_exit(99);
	}
}
#else
#define cut(w) ((void)0)
#endif

static void say(const char *fmt, ...) ATTR_PRINTF(1, 2);
static void say(const char *fmt, ...)
{
	char b[512];
	va_list ap;
	if (g_json || g_quiet) return;
	va_start(ap, fmt);
	vsnprintf(b, sizeof b, fmt, ap);
	va_end(ap);
	dprintf(1, "%s\n", b);
}

static int usage_fd(int fd);
static int usage(void) { return usage_fd(2); }
static int bad(const char *what, const char *arg)
{
	dprintf(2, "unit_env: %s%s%s%s\n", what, arg ? " '" : "", arg ? arg : "", arg ? "'" : "");
	return usage();
}
static int usage_fd(int fd)
{
	dprintf(fd, "usage: omng unit_env snapshot [--quiet]\n"
		   "       omng unit_env version\n"
		   "       omng unit_env plan [--archive FILE] [--json]\n"
		   "       omng unit_env restore --archive FILE [--json]\n"
		   "       omng unit_env reset --plan|--go [--other-slot] [--reboot] [--json]\n"
		   "       omng unit_env reset --cancel [--json]\n"
		   "       omng unit_env envtest --plan|--go [--full] [--detach] [--json]\n"
		   "       omng unit_env rebuild --plan|--go [--detach] [--json]\n"
		   "       omng unit_env calgate download [--out FILE] [--json] | verify FILE|- [--json] | status [--json] | clear\n"
		   "  snapshot: refresh " OMNG_UNITSNAP_PATH ", the copy of the boot loader settings a backup carries\n"
		   "  plan:     what a restore does (names only); restore: a configuration backup, this module's own data kept\n"
		   "  reset:    back to factory defaults at the next start: settings erased, the GPON identity back to the factory\n"
		   "            serial, the address " UE_LCT_DEFAULT_ADDR "; the calibration, MAC address, console and boot settings\n"
		   "            stay. --other-slot also erases the other flash slot; --cancel withdraws a pending reset\n"
		   "  envtest:  test the boot loader settings area block by block and rewrite its two copies one at a time\n"
		   "            (--full: five patterns); rebuild: rewrite the two copies only. Both need the calibration backup\n"
		   "            check first: calgate download (save the file), then calgate verify FILE\n");
	return 2;
}

/* ============================================================================================== the env */
static struct omng_uenv g_x;
static const char *g_cfg;              /* the fw_env.config the env is opened through (NULL = /etc/fw_env.config; the reset's preinit run:
					* its own, reset_cfg) */
static u8 *g_env;                      /* a heap copy of the current data area (the plan's input) */
static u32 g_envlen;

static u32 uenv_flags(void)
{
	u32 f = UNIT_ENV_MTD_WRITE ? UENV_ALLOW_MTD_WRITE : 0;
#ifdef UE_TEST_HOOKS
	if (getenv("UE_FORCE_BOOLEAN")) f |= UENV_FORCE_BOOLEAN;     /* a file env with the NOR flag scheme (the tests' chroot) */
#endif
	return f;
}

/* read the env into g_env; the lock is held only while reading. need: a variable without which the caller has nothing to do —
 * when the current copy does not hold it, nothing is copied (g_env stays NULL, so env_get finds nothing) and 0 is returned */
static int env_read_if(const char *need)
{
	free(g_env);
	g_env = NULL;
	int r = omng_uenv_open(&g_x, g_cfg, NULL, uenv_flags(), false, OMNG_UENV_RT_LOCK, "unit_env");
	if (r) return r;
	u32 hdr = g_x.e.redundant ? 5 : 4;
	g_envlen = g_x.e.envsize - hdr;
	if (need && !ue_env_get(g_x.e.img[g_x.e.current] + hdr, g_envlen, need)) {
		omng_uenv_release(&g_x);
		return 0;
	}
	g_env = malloc(g_envlen);
	if (!g_env) r = -ENOMEM;
	else memcpy(g_env, g_x.e.img[g_x.e.current] + hdr, g_envlen);
	omng_uenv_release(&g_x);
	return r;
}

static int env_read(void) { return env_read_if(NULL); }
static const char *env_get(const char *n) { return g_env ? ue_env_get(g_env, g_envlen, n) : NULL; }

/* did THIS boot take its LCT address from the env? (`ip=` on the kernel command line: U-Boot's addip) */
static bool boot_addip(void)
{
	char t[2048], v[64];
	long n = io_read_file("/proc/cmdline", t, sizeof t);
	return n > 0 && omng_cmdline_get(t, "ip", v, sizeof v) && v[0];
}

/* ============================================================================================== the chip */
/* the door's unique ID (lowercase hex) into hex; false when there is none (no door, an unknown part, busy for 3 s) */
static bool chip_uid(char *hex, u32 cap)
{
	char t[96];
	hex[0] = 0;
	for (u32 i = 0; i < 150; i++) {
		long n = io_read_file(UE_DOOR_UID, t, sizeof t);
		if (n == -EBUSY) { mono_sleep_ms(20); continue; }
		if (n <= 0) return false;
		return ue_uid_parse(t, hex, cap) > 0;
	}
	return false;
}

/* the fingerprint a snapshot written now carries: the file's own when it names this chip (no churn), else a new salt.
 * NULL = no ID to compute one (the writer then keeps the file's line as it is). */
static const struct ue_chip *chip_for_snapshot(struct ue_chip *c, const char *uid)
{
	if (!uid[0]) return NULL;
	char *cur = malloc(UE_SNAP_MAX + 1);
	long n = cur ? io_read_file(omng_unitsnap_path, cur, UE_SNAP_MAX + 1) : -ENOMEM;
	bool keep = n > 0 && ue_snap_chip_line(cur, (u32)n, c) && ue_chip_match(c, uid) == UE_V_MATCH;
	if (cur) explicit_bzero(cur, UE_SNAP_MAX + 1);
	free(cur);
	if (keep) return c;
	u8 salt[UE_SALT_LEN];
	if (io_random(salt, sizeof salt) || ue_chip_compute(c, uid, salt)) return NULL;
	return c;
}

/* ============================================================================================== snapshot */
static int do_snapshot(void)
{
	char uid[40];
	struct ue_chip c;
	bool have = chip_uid(uid, sizeof uid);
	/* held across the write: no write-through of another writer lands between our read and our file */
	int r = omng_uenv_open(&g_x, NULL, NULL, uenv_flags(), false, OMNG_UENV_RT_LOCK, "unit_env");
	if (r) {
		say("snapshot not written: the boot loader settings cannot be read (error %d)", r);
		return 1;
	}
	u32 hdr = g_x.e.redundant ? 5 : 4;
	bool written = false;
	/* the copy U-Boot BOOTS (uenv_select_uboot); the two rules agree on every state uenv / fw_env / U-Boot leave, and where
	 * they do not (omng_envsafe.h DISAGREE: every env write is refused then) the snapshot describes the booted one */
	int sel = g_x.e.redundant ? uenv_select_uboot(g_x.e.img[0], g_x.e.img[1], g_x.e.envsize) : g_x.e.current;
	if (sel < 0) sel = g_x.e.current;
	r = omng_unitsnap_write(omng_unitsnap_path, g_x.e.img[sel] + hdr, g_x.e.envsize - hdr,
				have ? chip_for_snapshot(&c, uid) : NULL, &written);
	omng_uenv_release(&g_x);
	if (r) {
		say("snapshot not written: %s (error %d)", omng_unitsnap_path, r);
		slog(LOG_WARNING, "The copy of the boot loader settings for backups (%s) could not be written (error %d).",
		     omng_unitsnap_path, r);
		return 3;
	}
	say("snapshot %s: %s", written ? "written" : "unchanged", omng_unitsnap_path);
	return 0;
}

/* ============================================================================================== small file helpers */
static char *read_whole(const char *path, u32 *len)
{
	*len = 0;
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0) return NULL;
	struct stat st;
	char *b = NULL;
	if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size >= 0 && (u64)st.st_size < UE_FILE_MAX &&
	    (b = malloc((size_t)st.st_size + 1))) {
		long n = io_read_full(fd, b, (size_t)st.st_size);
		if (n != (long)st.st_size) { free(b); b = NULL; }
		else { b[n] = 0; *len = (u32)n; }
	}
	close(fd);
	return b;
}

/* base + ".ue-" + 8 random hex digits (the name of a file made next to its destination, or the private directory) */
static void fresh_name(char *out, u32 cap, const char *base)
{
	u32 r = 0;
	if (io_random(&r, sizeof r)) r = (u32)mono_ms() * 2654435761u;
	snprintf(out, cap, "%s.ue-%08x", base, r);
}

static int rm_rf(const char *path)
{
	struct stat st;
	if (lstat(path, &st)) return errno == ENOENT ? 0 : -errno;
	if (!S_ISDIR(st.st_mode)) return unlink(path) ? -errno : 0;
	DIR *d = opendir(path);
	if (!d) return -errno;
	struct dirent *de;
	int r = 0;
	while ((de = readdir(d))) {
		if (str_eq(de->d_name, ".") || str_eq(de->d_name, "..")) continue;
		char p[512];
		if ((u32)snprintf(p, sizeof p, "%s/%s", path, de->d_name) >= sizeof p) { r = -ENAMETOOLONG; continue; }
		int x = rm_rf(p);
		if (x && !r) r = x;
	}
	closedir(d);
	if (rmdir(path) && !r) r = -errno;
	return r;
}

/* ============================================================================================== the configuration */
struct pkg {
	const char *name;
	bool have;
	ucf_pkg p;
	struct arena a;
	struct ucf_big big;
};
static void pkg_free(struct pkg *k)
{
	if (k->have) ucf_big_free(&k->big);
	memset(&k->big, 0, sizeof k->big);
	k->have = false;
}
static int pkg_load(struct pkg *k, const char *name, const char *confdir, const char *savedir)
{
	char path[256];
	pkg_free(k);
	k->name = name;
	snprintf(path, sizeof path, "%s/%s", confdir, name);
	struct stat st;
	if (stat(path, &st) || !S_ISREG(st.st_mode)) return -ENOENT;
	struct ucf_dirs d = { confdir, savedir };
	memset(&k->big, 0, sizeof k->big);
	int r = ucf_load_grow(&k->p, &k->a, name, &d, &k->big);
	if (r) { ucf_big_free(&k->big); return r; }
	k->have = true;
	return 0;
}
/* "sec.opt" of a loaded package, joined like `uci get`; into out (NULL when absent) */
static const char *pkg_get(const struct pkg *k, const char *sec, const char *opt, char *out, u32 cap)
{
	strbuf sb;
	if (!k->have) return NULL;
	sb_init(&sb, out, cap);
	return ucf_get_joined(&k->p, sec, opt, &sb) ? NULL : out;
}

/* the configuration the restore leaves, as ue_core.c reads it: "pkg" alone = the archive carries that file */
struct cfgview { struct pkg *net, *gpon; };
static const char *cfg_get(const void *ctx, const char *key)
{
	static char ring[8][4096];
	static u32 next;
	const struct cfgview *v = ctx;
	char k[160];
	if (strlcpy(k, key, sizeof k) >= sizeof k) return NULL;
	char *d1 = strchr(k, '.');
	const struct pkg *p = NULL;
	if (d1) *d1 = 0;
	if (str_eq(k, "network")) p = v->net;
	else if (str_eq(k, "gpon")) p = v->gpon;
	if (!p || !p->have) return NULL;
	if (!d1) return "";                                     /* the package is there */
	char *sec = d1 + 1, *d2 = strchr(sec, '.');
	char *out = ring[next++ % 8];
	if (!d2) return pkg_get(p, sec, NULL, out, sizeof ring[0]);   /* a section: its type (`uci get`; the MAC resolver's walk) */
	*d2 = 0;
	return pkg_get(p, sec, d2 + 1, out, sizeof ring[0]);
}

/* ============================================================================================== the job */
#define UE_EDITS_MAX 48
struct job {
	char tmp[64], x[96], delta[96];
	const char *archive;
	char *snap_text;
	u32 snap_len;
	struct ue_snap *snap;                  /* NULL: none / refused */
	const char *snap_state;                /* "present" "absent" "damaged" "unknown_version" "malformed" */
	const char *snap_why;
	struct pkg a_net, a_gpon, t_net, t_gpon;
	struct ue_unit unit;
	bool chip_read;
	struct ue_plan *plan;
	u32 nkept;
	const char *kept[ARRAY_LEN(UE_KEEP_OWN)];
	u32 nedits;
	char edits[UE_EDITS_MAX][64];
	u32 installed, skipped, failed;
	/* the env transaction */
	bool env_tried, env_written;
	int env_err;
	char env_why[200];
	const char *ui_menu;                   /* the expert menu after the restore (ui_menu_sync) */
	const char *eeprom;                    /* the live EEPROM after the restore (eeprom_sync) */
	int eeprom_rc;
};

static void edit_note(struct job *j, const char *key)
{
	for (u32 i = 0; i < j->nedits; i++)
		if (str_eq(j->edits[i], key)) return;
	if (j->nedits < UE_EDITS_MAX) strlcpy(j->edits[j->nedits++], key, sizeof j->edits[0]);
}

static void job_free(struct job *j)
{
	pkg_free(&j->a_net);
	pkg_free(&j->a_gpon);
	pkg_free(&j->t_net);
	pkg_free(&j->t_gpon);
	if (j->snap_text) explicit_bzero(j->snap_text, j->snap_len);
	free(j->snap_text);
	free(j->snap);
	free(j->plan);
	if (j->tmp[0]) rm_rf(j->tmp);
}

/* tar -C x -xzf archive (busybox; the archive's member names are taken as tar takes them for `tar -C /`) */
static int unpack(struct job *j)
{
	char src[160];
	const char *a = j->archive;
	if (str_eq(a, "-")) {                       /* standard input -> a file first (sysupgrade -r -) */
		snprintf(src, sizeof src, "%s/archive.tgz", j->tmp);
		int fd = open(src, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
		if (fd < 0) return -errno;
		char b[4096];
		long n;
		u64 total = 0;
		while ((n = read(0, b, sizeof b)) > 0) {
			total += (u64)n;
			if (total > UE_FILE_MAX || io_write_all(fd, b, (size_t)n) != n) { close(fd); return -EFBIG; }
		}
		close(fd);
		if (n < 0) return -EIO;
		a = src;
	}
	if (mkdir(j->x, 0755) || mkdir(j->delta, 0700)) return -errno;
	const char *const argv[] = { UE_TAR, "-C", j->x, "-xzf", a, NULL };
	struct proc_io io = { PROC_NULL, PROC_NULL, PROC_INHERIT };
	/* the caller's environment, as sysupgrade's own `tar -C / -xzf` has it (platform_restore_backup's shell) */
	int pid = proc_spawn(argv, (const char *const *)environ, &io, NULL);
	if (pid < 0) return pid;
	int st = proc_wait(pid, 120000);
	if (st < 0) return st;
	return (WIFEXITED(st) && WEXITSTATUS(st) == 0) ? 0 : -EBADMSG;
}

static void load_snapshot(struct job *j)
{
	char p[160];
	snprintf(p, sizeof p, "%s/etc/omci-ng/unit_env.snapshot", j->x);
	j->snap_text = read_whole(p, &j->snap_len);
	j->snap_state = "absent";
	j->snap_why = "";
	if (!j->snap_text) return;
	struct ue_snap *s = malloc(sizeof *s);
	if (!s) { j->snap_state = "malformed"; return; }
	const char *why;
	int r = ue_snap_parse(s, j->snap_text, j->snap_len, &why);
	if (r) {
		free(s);
		j->snap_why = why;
		j->snap_state = r == -EBADMSG ? "damaged" : str_eq(why, "an unknown snapshot version") ? "unknown_version" : "malformed";
		return;
	}
	j->snap = s;
	j->snap_state = "present";
}

/* ---------------------------------------------------------------------------------------------- the configuration edits */
static int commit(struct job *j, const char *pkg, const struct ucf_op *ops, u32 n)
{
	if (!n) return 0;
	char conf[128];
	snprintf(conf, sizeof conf, "%s/etc/config", j->x);
	struct ucf_dirs d = { conf, j->delta };
	void *am = malloc(UCF_ARENA_MAX / 8);
	if (!am) return -ENOMEM;
	struct arena a;
	arena_init(&a, am, UCF_ARENA_MAX / 8);
	bool ch;
	int r = ucf_commit_ops(pkg, ops, n, &d, &a, &ch);
	free(am);
	return r;
}

static const ucf_sec *match_sec(const ucf_pkg *t, const ucf_sec *s)
{
	const char *want = NULL;
	for (const ucf_opt *o = s->opts; o; o = o->next)
		if (str_eq(o->name, "name") && !o->is_list && o->vals) want = o->vals->v;
	if (!str_eq(s->type, "device") && !s->anonymous) return ucf_find_sec(t, s->name);
	if (!want) return NULL;
	const ucf_sec *hit = NULL;                  /* the LAST one, as netifd applies the last `config device` naming a netdev */
	for (const ucf_sec *x = t->secs; x; x = x->next) {
		if (!str_eq(x->type, s->type)) continue;
		for (const ucf_opt *o = x->opts; o; o = o->next)
			if (str_eq(o->name, "name") && !o->is_list && o->vals && str_eq(o->vals->v, want)) hit = x;
	}
	return hit;
}

static const char *opt_str(const ucf_sec *s, const char *opt)
{
	if (!s) return NULL;
	for (const ucf_opt *o = s->opts; o; o = o->next)
		if (str_eq(o->name, opt) && !o->is_list && o->vals) return o->vals->v;
	return NULL;
}

/* the section THE resolver reads for iface's MAC in package p (the home, else the interface) and the value set there (NULL =
 * none); false when the interface names no netdev and has no section */
static bool mac_in_force(const ucf_pkg *p, const struct omng_mac_iface *f, const ucf_sec **sec, const char **val)
{
	char nd[OMNG_MAC_NETDEV_MAX + 8], at[24];
	omng_mac_iface_netdev(omng_ucf_get, (void *)p, f->iface, nd, sizeof nd);
	int idx = omng_mac_home_find(omng_ucf_get, (void *)p, nd[0] ? nd : f->iface, NULL);
	if (idx >= 0) {
		snprintf(at, sizeof at, "@device[%d]", idx);
		*sec = ucf_find_sec(p, at);
	} else {
		const ucf_sec *x = ucf_find_sec(p, f->iface);
		*sec = x && str_eq(x->type, "interface") ? x : NULL;
	}
	*val = opt_str(*sec, "macaddr");
	return *sec != NULL;
}

static int edit_macs(struct job *j)
{
	if (!j->a_net.have) return 0;
	static struct ucf_op ops[64];
	static char secref[64][24];
	u32 n = 0;
	const ucf_pkg *t = j->t_net.have ? &j->t_net.p : NULL;
	const ucf_sec *home[OMNG_MAC_IFACES_N];
	const char *mine_home[OMNG_MAC_IFACES_N];
	for (u32 k = 0; k < OMNG_MAC_IFACES_N; k++) {
		const char *theirs;
		const ucf_sec *ts = NULL;
		home[k] = NULL;
		mine_home[k] = NULL;
		if (mac_in_force(&j->a_net.p, &OMNG_MAC_IFACES[k], &home[k], &theirs) && t)
			(void)mac_in_force(t, &OMNG_MAC_IFACES[k], &ts, &mine_home[k]);
	}
	for (const ucf_sec *s = j->a_net.p.secs; s && n < ARRAY_LEN(ops); s = s->next) {
		const ucf_sec *ts = t ? match_sec(t, s) : NULL;
		const char *mine = opt_str(ts, "macaddr"), *theirs = opt_str(s, "macaddr");
		bool named = !s->anonymous, in_force = false;
		for (u32 k = 0; k < OMNG_MAC_IFACES_N; k++)
			if (s == home[k]) {
				mine = mine_home[k];
				in_force = true;
			}
		if (!theirs && !((named || in_force) && mine)) continue;
		if (str_eq(mine, theirs)) continue;
		/* the archive's own section names (anonymous ones by the cfgXXXXXX ucf generated: the same parser commits) */
		strlcpy(secref[n], s->name, sizeof secref[0]);
		ops[n] = (struct ucf_op){ mine ? UCF_SET : UCF_DELETE, secref[n], "macaddr", mine };
		n++;
		char note[64];
		snprintf(note, sizeof note, "network.%s.macaddr", named ? s->name : s->type);
		edit_note(j, note);
	}
	return commit(j, "network", ops, n);
}

/* ANOTHER module's archive brings its GPON identity — always. Its /etc/config/gpon is restored as it is; a credential
 * its module held only in its env (the snapshot) goes INTO that configuration, so config_onu applies it at the next start like
 * any configured one (the env itself is never written with another module's identity). */
static int edit_identity(struct job *j)
{
	if (!j->a_gpon.have || !j->snap) return 0;
	static struct ucf_op ops[16];
	static char vbuf[16][256], sec[16][32], opt[16][32];
	u32 n = 0;
	char a[256];
	static const char *const m[3][2] = { { "nSerial", "nSerial" }, { "omci_loid", "omci_loid" },
					     { "omci_lpwd", "omci_lpwd" } };
	for (u32 i = 0; i < 3; i++) {
		const char *sv = ue_snap_get(j->snap, m[i][0]);
		if (!sv || !sv[0] || pkg_get(&j->a_gpon, "onu", m[i][1], a, sizeof a)) continue;
		strlcpy(sec[n], "onu", sizeof sec[0]);
		strlcpy(opt[n], m[i][1], sizeof opt[0]);
		strlcpy(vbuf[n], sv, sizeof vbuf[0]);
		ops[n] = (struct ucf_op){ UCF_SET, sec[n], opt[n], vbuf[n] };
		n++;
		char note[64];
		snprintf(note, sizeof note, "gpon.onu.%s", m[i][1]);
		edit_note(j, note);
	}
	const char *np = ue_snap_get(j->snap, "nPassword");
	const char *pw = pkg_get(&j->a_gpon, "onu", "ploam_password", a, sizeof a);
	u8 b[CO_PLOAM_LEN];
	if (np && (!pw || !pw[0]) && co_npassword_bytes(np, b, NULL) > 0 && n + 2 <= ARRAY_LEN(ops)) {
		int fmt = co_ploam_notation(b, vbuf[n], sizeof vbuf[0]);
		if (vbuf[n][0]) {
			strlcpy(sec[n], "onu", sizeof sec[0]);
			strlcpy(opt[n], "ploam_password", sizeof opt[0]);
			ops[n] = (struct ucf_op){ UCF_SET, sec[n], opt[n], vbuf[n] };
			n++;
			strlcpy(sec[n], "onu", sizeof sec[0]);
			strlcpy(opt[n], "ploam_password_fmt", sizeof opt[0]);
			strlcpy(vbuf[n], fmt ? "hex" : "text", sizeof vbuf[0]);
			ops[n] = (struct ucf_op){ UCF_SET, sec[n], opt[n], vbuf[n] };
			n++;
			edit_note(j, "gpon.onu.ploam_password");
			edit_note(j, "gpon.onu.ploam_password_fmt");
		}
	}
	explicit_bzero(b, sizeof b);
	int r = commit(j, "gpon", ops, n);
	explicit_bzero(vbuf, sizeof vbuf);
	return r;
}

static int drop_import(struct job *j)
{
	static const struct ucf_op ops[2] = { { UCF_DELETE, "goi", "overwrite", NULL }, { UCF_DELETE, "goi", "goivalue", NULL } };
	char a[64];
	if (!j->a_gpon.have || !ucf_find_sec(&j->a_gpon.p, "goi")) return 0;
	bool o = pkg_get(&j->a_gpon, "goi", "overwrite", a, sizeof a) != NULL;
	bool v = ucf_find_opt(ucf_find_sec(&j->a_gpon.p, "goi"), "goivalue") != NULL;
	if (!o && !v) return 0;
	int r = commit(j, "gpon", ops, 2);
	if (!r) {
		edit_note(j, "gpon.goi.goivalue");
		char conf[128];
		snprintf(conf, sizeof conf, "%s/etc/config", j->x);
		r = pkg_load(&j->a_gpon, "gpon", conf, j->delta);
	}
	return r;
}

/* ---------------------------------------------------------------------------------------------- prepare (plan + restore) */
static int prepare(struct job *j)
{
	int e = -EEXIST;
	for (int k = 0; k < 20 && e == -EEXIST; k++) {          /* a private directory: a fresh random name, 0700 */
		fresh_name(j->tmp, sizeof j->tmp, "/tmp/unit_env");
		e = mkdir(j->tmp, 0700) ? -errno : 0;
	}
	if (e) {
		j->tmp[0] = 0;
		say("the archive cannot be read: no temporary directory (error %d)", e);
		return 1;
	}
	snprintf(j->x, sizeof j->x, "%s/x", j->tmp);
	snprintf(j->delta, sizeof j->delta, "%s/delta", j->tmp);
	int r = unpack(j);
	if (r) {
		say("the archive cannot be read (error %d)", r);
		return 1;
	}
	load_snapshot(j);
	r = env_read();
	if (r) {
		say("the boot loader settings cannot be read (error %d)", r);
		return 1;
	}
	char conf[128];
	snprintf(conf, sizeof conf, "%s/etc/config", j->x);
	pkg_load(&j->a_net, "network", conf, j->delta);
	pkg_load(&j->a_gpon, "gpon", conf, j->delta);
	pkg_load(&j->t_net, "network", "/etc/config", NULL);
	pkg_load(&j->t_gpon, "gpon", "/etc/config", NULL);
	/* the module: calibration, chip, factory serial */
	char p[160];
	u32 al = 0, tl = 0;
	snprintf(p, sizeof p, "%s/etc/config/goi_config", j->x);
	char *af = read_whole(p, &al), *tf = read_whole("/etc/config/goi_config", &tl);
	int calib = ue_calib_vote(env_get("goi_config"), tf, tl, j->snap ? ue_snap_get(j->snap, "goi_config") : NULL, af, al);
	free(af);
	free(tf);
	char uid[40];
	j->chip_read = chip_uid(uid, sizeof uid);
	int chip = j->snap && j->chip_read ? ue_chip_match(&j->snap->chip, uid) : UE_V_UNKNOWN;
	int gs = ue_gserial_vote(env_get("gSerial"), j->snap ? ue_snap_get(j->snap, "gSerial") : NULL);
	ue_unit_decide(&j->unit, calib, chip, gs);
	/* this module's own files are never taken from an archive */
	for (u32 i = 0; i < ARRAY_LEN(UE_KEEP_OWN); i++) {
		char q[200];
		struct stat st;
		snprintf(q, sizeof q, "%s%s", j->x, UE_KEEP_OWN[i]);
		if (lstat(q, &st)) continue;
		if (rm_rf(q)) {
			say("the archive cannot be filtered (%s)", UE_KEEP_OWN[i]);
			return 1;
		}
		j->kept[j->nkept++] = UE_KEEP_OWN[i];
	}
	if (drop_import(j)) {
		say("the archive's configuration cannot be adjusted for this module");
		return 1;
	}
	if (!j->unit.same) {
		if (edit_macs(j) || edit_identity(j)) {
			say("the archive's configuration cannot be adjusted for this module");
			return 1;
		}
		/* the edits are what is installed: read them back */
		pkg_load(&j->a_net, "network", conf, j->delta);
		pkg_load(&j->a_gpon, "gpon", conf, j->delta);
	}
	j->plan = malloc(sizeof *j->plan);
	if (!j->plan) return 1;
	struct cfgview cv = { &j->a_net, &j->a_gpon };
	struct cu_facts f;
	memset(&f, 0, sizeof f);
	f.identical = -1;
	struct ue_in in = { g_env, g_envlen, j->snap, cfg_get, &cv, j->unit, boot_addip(), &f };
	if (ue_plan_restore(&in, j->plan)) {
		say("the restore plan does not fit");
		return 1;
	}
	return 0;
}

/* ---------------------------------------------------------------------------------------------- install */
static int ensure_dir(const char *dst, const struct stat *src)
{
	struct stat st;
	if (stat(dst, &st) == 0) return S_ISDIR(st.st_mode) ? 0 : -ENOTDIR;     /* existing: its mode stays (a symlink to a
										 * directory is followed, as tar -C / does) */
	if (mkdir(dst, src->st_mode & 07777)) return -errno;
	if (lchown(dst, src->st_uid, src->st_gid)) {}
	return 0;
}

static int install_file(const char *src, const char *dst, const struct stat *s)
{
	char tmp[600];
	if (strlen(dst) + 16 >= sizeof tmp) return -ENAMETOOLONG;
	if (S_ISLNK(s->st_mode)) {
		char t[512];
		long n = readlink(src, t, sizeof t - 1);
		if (n < 0) return -errno;
		t[n] = 0;
		/* a fresh name for the link, then renamed over dst */
		for (int k = 0; k < 20; k++) {
			fresh_name(tmp, sizeof tmp, dst);
			int e = symlink(t, tmp) ? -errno : 0;
			if (e == -EEXIST) continue;
			if (e) return e;
			if (lchown(tmp, s->st_uid, s->st_gid)) {}
			e = rename(tmp, dst) ? -errno : 0;
			if (e) unlink(tmp);
			return e;
		}
		return -EEXIST;
	}
	u32 len;
	char *b = read_whole(src, &len);
	if (!b) return -EIO;
	int fd = -EEXIST;
	for (int k = 0; k < 20 && fd == -EEXIST; k++) {
		fresh_name(tmp, sizeof tmp, dst);
		fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
		if (fd < 0) fd = -errno;
	}
	if (fd < 0) { free(b); return fd; }
	int r = io_write_all(fd, b, len) == (long)len ? 0 : -EIO;
	free(b);
	if (!r && fchown(fd, s->st_uid, s->st_gid)) {}
	if (!r && fchmod(fd, s->st_mode & 07777)) r = -errno;
	struct timespec ts[2] = { s->st_atim, s->st_mtim };
	if (!r) futimens(fd, ts);
	if (!r && fsync(fd)) r = -errno;
	close(fd);
	if (!r && rename(tmp, dst)) r = -errno;
	if (r) unlink(tmp);
	return r;
}

/* src_dir (in the private copy) -> dst_dir (the root), every non-directory entry replaced atomically */
static void install_tree(struct job *j, const char *src_dir, const char *dst_dir)
{
	DIR *d = opendir(src_dir);
	if (!d) { j->failed++; return; }
	struct dirent *de;
	while ((de = readdir(d))) {
		if (str_eq(de->d_name, ".") || str_eq(de->d_name, "..")) continue;
		char s[512], t[512];
		if ((u32)snprintf(s, sizeof s, "%s/%s", src_dir, de->d_name) >= sizeof s ||
		    (u32)snprintf(t, sizeof t, "%s/%s", str_eq(dst_dir, "/") ? "" : dst_dir, de->d_name) >= sizeof t) {
			j->failed++;
			continue;
		}
		struct stat st, dt;
		if (lstat(s, &st)) { j->failed++; continue; }
		if (S_ISDIR(st.st_mode)) {
			if (ensure_dir(t, &st)) { j->failed++; continue; }
			install_tree(j, s, t);
		} else if (S_ISREG(st.st_mode) || S_ISLNK(st.st_mode)) {
			if (lstat(t, &dt) == 0 && S_ISDIR(dt.st_mode)) { j->skipped++; continue; }   /* never a directory replaced */
			cut("file");
			if (install_file(s, t, &st)) j->failed++;
			else j->installed++;
		} else {
			j->skipped++;                                   /* a device, FIFO or socket in a backup: not restored */
		}
	}
	closedir(d);
}

/* ---------------------------------------------------------------------------------------------- the env transaction */
static void env_apply(struct job *j)
{
	struct ue_plan *p = j->plan;
	if (!p->nb) return;
	j->env_tried = true;
	int r = omng_uenv_open(&g_x, NULL, NULL, uenv_flags(), true, OMNG_UENV_RT_LOCK, "unit_env");
	if (r) {
		j->env_err = r;
		snprintf(j->env_why, sizeof j->env_why, "the boot loader settings cannot be read");
		return;
	}
	u32 hdr = g_x.e.redundant ? 5 : 4;
	const u8 *now = g_x.e.img[g_x.e.current] + hdr;
	u32 nl = g_x.e.envsize - hdr;
	/* the env moved since the plan was made: the plan is made again on what is there now (the same rules) */
	if (nl != g_envlen) {
		j->env_err = -ESTALE;
		snprintf(j->env_why, sizeof j->env_why, "the boot loader settings changed size while the restore ran");
		goto out;
	}
	if (memcmp(now, g_env, nl)) {
		memcpy(g_env, now, nl);
		struct cfgview cv = { &j->a_net, &j->a_gpon };
		struct cu_facts f;
		memset(&f, 0, sizeof f);
		f.identical = -1;
		struct ue_in in = { g_env, g_envlen, j->snap, cfg_get, &cv, j->unit, boot_addip(), &f };
		if (ue_plan_restore(&in, p)) { j->env_err = -E2BIG; goto out; }
		if (p->id_refused) {
			j->env_err = -EPERM;
			snprintf(j->env_why, sizeof j->env_why, "the stored EEPROM image cannot be edited safely (%s)", p->id_refused);
			goto out;
		}
		if (!p->nb) goto out;
	}
	/* the writer's rules, row by row — one refusal refuses the whole transaction */
	for (u32 i = 0; i < p->n; i++) {
		const struct ue_row *w = &p->r[i];
		if (w->act != UE_A_SET && w->act != UE_A_DELETE) continue;
		if (!ue_write_ok(w, &j->unit, j->snap, uenv_get(now, nl, w->name) != NULL)) {
			j->env_err = -EPERM;
			snprintf(j->env_why, sizeof j->env_why, "%s may not be written by a restore", w->name);
			goto out;
		}
	}
	for (u32 i = 0; i < g_x.e.cfg.ndev; i++) {
		const struct uenv_dev *d = &g_x.e.cfg.dev[i];
		int g = omng_mtd_guard_dev(d->path, d->is_chr, UNIT_ENV_MTD_WRITE, false, NULL);
		if (g != OMNG_MTD_OK) {
			j->env_err = -EPERM;
			snprintf(j->env_why, sizeof j->env_why, "the boot loader settings on %s may not be written by this program", d->path);
			goto out;
		}
	}
	bool written = false;
	char why[200] = "";
	r = omng_uenv_setvars(&g_x, p->bn, p->bv, p->nb, &written, why, sizeof why);
	if (r) {
		j->env_err = r;
		snprintf(j->env_why, sizeof j->env_why, "%s", r == -EPROTO ? why : "the write failed");
		goto out;
	}
	j->env_written = written;
	/* read back: the copy both readers now select (uenv_setvars re-selected it) */
	now = g_x.e.img[g_x.e.current] + hdr;
	for (u32 i = 0; i < p->nb; i++) {
		const char *v = uenv_get(now, nl, p->bn[i]);
		if (p->bv[i][0] ? !str_eq(v, p->bv[i]) : v != NULL) {
			j->env_err = -EIO;
			snprintf(j->env_why, sizeof j->env_why, "the read-back of %s differs", p->bn[i]);
			break;
		}
	}
out:
	omng_uenv_release(&g_x);
}

/* ---------------------------------------------------------------------------------------------- the document */
static void jarr_str(strbuf *sb, const char *key, const char *const *v, u32 n)
{
	omng_json_key(sb, key);
	sb_putc(sb, '[');
	for (u32 i = 0; i < n; i++) {
		if (i) sb_putc(sb, ',');
		omng_json_str(sb, v[i]);
	}
	sb_putc(sb, ']');
}

static void jstr_or_null(strbuf *sb, const char *s)
{
	if (s) omng_json_str(sb, s);
	else sb_puts(sb, "null");
}

static const char *result_of(const struct job *j, bool restore)
{
	if (!restore) return "planned";
	if (j->failed) return "files_partial";
	if (j->env_tried && j->env_err) return "env_refused";
	return "ok";
}

static bool identity_restored(const struct job *j)
{
	return (!j->unit.same || j->snap) && j->a_gpon.have && !(j->plan && j->plan->id_refused);
}

#define UE_SFP_I2C OMNG_BIN_SFP_I2C
static void eeprom_sync(struct job *j)
{
	const struct ue_row *r = j->plan ? ue_plan_find(j->plan, "sfp_a2_info") : NULL;
	j->eeprom = "not_needed";
	j->eeprom_rc = 0;
	if (!r || !identity_restored(j) || j->env_err || j->failed) return;
	if (r->act != UE_A_SET && r->act != UE_A_KEEP) return;
	if (access(UE_SFP_I2C, X_OK)) {
		j->eeprom = "no_program";
		return;
	}
	bool whole = str_eq(r->reason, "installed_missing");
	const char *const argv[] = { UE_SFP_I2C, "-R", whole ? "image" : "ident", NULL };
	struct proc_io io = { PROC_NULL, PROC_NULL, PROC_INHERIT };
	int pid = proc_spawn(argv, (const char *const *)environ, &io, NULL);
	int st = pid < 0 ? pid : proc_wait(pid, 60000);
	j->eeprom_rc = st < 0 ? st : WIFEXITED(st) ? WEXITSTATUS(st) : 128;
	j->eeprom = j->eeprom_rc == 0 ? "synced" : "failed";
}

#define UE_GPON_MIGRATE "/usr/libexec/omci-ng/gpon_config_migrate"
static void config_migrate(struct job *j)
{
	if (j->failed || access(UE_GPON_MIGRATE, X_OK)) return;
	const char *const argv[] = { UE_GPON_MIGRATE, NULL };
	struct proc_io io = { PROC_NULL, PROC_NULL, PROC_INHERIT };
	int pid = proc_spawn(argv, (const char *const *)environ, &io, NULL);       /* as eeprom_sync */
	int st = pid < 0 ? pid : proc_wait(pid, 30000);
	int rc = st < 0 ? st : WIFEXITED(st) ? WEXITSTATUS(st) : 128;
	if (rc) slog(LOG_WARNING, "The restored settings were not converted to this firmware's option names (error %d).", rc);
}

static void zones_normalise(struct job *j)
{
	if (j->failed || access(OMNG_PROGRAM_PATH, X_OK)) return;
	const char *const argv[] = { OMNG_PROGRAM_PATH, "config_onu", "fw_zones", NULL };
	struct proc_io io = { PROC_NULL, PROC_NULL, PROC_INHERIT };
	int pid = proc_spawn(argv, (const char *const *)environ, &io, NULL);
	int st = pid < 0 ? pid : proc_wait(pid, 30000);
	int rc = st < 0 ? st : WIFEXITED(st) ? WEXITSTATUS(st) : 128;
	if (rc) slog(LOG_WARNING, "The restored firewall zones were not updated to list the module's interfaces (error %d).", rc);
}

static void render(strbuf *sb, struct job *j, const char *verb, bool restore)
{
	const struct ue_plan *p = j->plan;
	omng_env_open(sb, "unit_env", UE_VERSION, (s32)getpid());
	sb_puts(sb, ",\"unit_env\":{\"version\":1,\"verb\":");
	omng_json_str(sb, verb);
	sb_puts(sb, ",\"archive\":{\"snapshot\":");
	omng_json_str(sb, j->snap_state);
	sb_puts(sb, ",\"snapshot_why\":");
	jstr_or_null(sb, j->snap_why && j->snap_why[0] ? j->snap_why : NULL);
	sb_puts(sb, ",\"image\":");
	jstr_or_null(sb, j->snap ? j->snap->image : NULL);
	sb_puts(sb, "},\"unit\":{\"same\":");
	omng_json_bool(sb, j->unit.same);
	sb_puts(sb, ",\"basis\":");
	omng_json_str(sb, j->unit.basis);
	sb_puts(sb, ",\"calibration\":");
	omng_json_str(sb, ue_vote_name(j->unit.calibration));
	sb_puts(sb, ",\"chip\":");
	omng_json_str(sb, ue_vote_name(j->unit.chip));
	sb_puts(sb, ",\"factory_serial\":");
	omng_json_str(sb, ue_vote_name(j->unit.factory_serial));
	sb_puts(sb, ",\"chip_read\":");
	omng_json_bool(sb, j->chip_read);
	sb_puts(sb, ",\"conflict\":");
	omng_json_bool(sb, j->unit.conflict);
	sb_puts(sb, "},\"identity\":{\"restored\":");
	omng_json_bool(sb, identity_restored(j));
	sb_puts(sb, ",\"refused\":");
	jstr_or_null(sb, p ? p->id_refused : NULL);
	sb_puts(sb, "},\"files\":{");
	jarr_str(sb, "kept_own", j->kept, j->nkept);
	const char *ed[UE_EDITS_MAX];
	for (u32 i = 0; i < j->nedits; i++) ed[i] = j->edits[i];
	sb_putc(sb, ',');
	jarr_str(sb, "edited", ed, j->nedits);
	sb_printf(sb, ",\"installed\":%u,\"skipped\":%u,\"failed\":%u}", j->installed, j->skipped, j->failed);
	sb_puts(sb, ",\"env\":[");
	for (u32 i = 0; p && i < p->n; i++) {
		if (i) sb_putc(sb, ',');
		sb_puts(sb, "{\"name\":");
		omng_json_str(sb, p->r[i].name);
		sb_puts(sb, ",\"class\":");
		omng_json_str(sb, ue_class_name(p->r[i].cls));
		sb_puts(sb, ",\"action\":");
		omng_json_str(sb, ue_act_name(p->r[i].act));
		sb_puts(sb, ",\"reason\":");
		omng_json_str(sb, p->r[i].reason);
		sb_putc(sb, '}');
	}
	sb_puts(sb, "],");
	const char *cn[8];
	u32 nc = p ? MIN(p->conflicts, (u32)ARRAY_LEN(cn)) : 0;
	for (u32 i = 0; i < nc; i++) cn[i] = p->conflict_names[i];
	jarr_str(sb, "conflicts", cn, nc);
	sb_puts(sb, ",\"uboot_refused\":");
	jstr_or_null(sb, p && p->uboot_refused[0] ? p->uboot_refused : NULL);
	sb_printf(sb, ",\"env_write\":{\"changes\":%u,\"attempted\":", p ? p->nb : 0);
	omng_json_bool(sb, j->env_tried);
	sb_puts(sb, ",\"written\":");
	omng_json_bool(sb, j->env_written);
	sb_puts(sb, ",\"error\":");
	if (j->env_err) sb_printf(sb, "%d", j->env_err);
	else sb_puts(sb, "null");
	sb_puts(sb, ",\"why\":");
	jstr_or_null(sb, j->env_why[0] ? j->env_why : NULL);
	sb_puts(sb, "},\"ui_menu\":");
	omng_json_str(sb, j->ui_menu ? j->ui_menu : "not_run");
	sb_puts(sb, ",\"eeprom\":");
	omng_json_str(sb, j->eeprom ? j->eeprom : "not_run");
	sb_puts(sb, ",\"result\":");
	omng_json_str(sb, result_of(j, restore));
	sb_putc(sb, '}');
	omng_env_close(sb, 0, (u32)(mono_ms() / 1000u));
}

static void human(struct job *j, bool restore)
{
	const struct ue_plan *p = j->plan;
	say("module: %s (calibration %s, chip %s, factory serial %s)", j->unit.same ? "this one" : "another one",
	    ue_vote_name(j->unit.calibration), ue_vote_name(j->unit.chip), ue_vote_name(j->unit.factory_serial));
	say("boot loader settings in the archive: %s", j->snap_state);
	for (u32 i = 0; i < j->nkept; i++) say("kept from this module: %s", j->kept[i]);
	for (u32 i = 0; i < j->nedits; i++) say("changed in the backup's configuration: %s", j->edits[i]);
	if (p && p->id_refused)
		say("NOT restored: this module's stored EEPROM image cannot be edited safely (%s), so the backup's GPON identity "
		    "cannot replace this module's", p->id_refused);
	else if (identity_restored(j)) say("GPON identity: the backup's, applied at the next start");
	for (u32 i = 0; p && i < p->n; i++)
		if (p->r[i].act == UE_A_SET || p->r[i].act == UE_A_DELETE)
			say("%s %s (%s)", p->r[i].act == UE_A_SET ? "set" : "delete", p->r[i].name, p->r[i].reason);
	/* the LCT gateway the restore does not keep (or put back), said plainly — the env differs from the backup's there */
	const struct ue_row *gw = p ? ue_plan_find(p, "gatewayip") : NULL;
	if (gw && str_eq(gw->reason, "gateway_unusable"))
		say("LCT gateway: %s; it is not an address in the LCT subnet, so it is never used",
		    gw->act == UE_A_DELETE ? "removed from the boot loader settings" : "not put back into the boot loader settings");
	if (p && p->uboot_refused[0]) say("boot loader page settings not restored: %s", p->uboot_refused);
	if (restore) {
		say("files: %u restored, %u skipped, %u failed", j->installed, j->skipped, j->failed);
		if (j->env_err) say("boot loader settings NOT written: %s", j->env_why);
		else say("boot loader settings: %s", j->env_written ? "written" : "unchanged");
		if (str_eq(j->eeprom, "synced")) say("EEPROM: the restored identity is loaded into the running EEPROM");
		else if (str_eq(j->eeprom, "failed"))
			say("EEPROM NOT updated (sfp_i2c exit %d): run \"sfp_i2c -R ident\" before the reboot, or the module saves its "
			    "previous identity again", j->eeprom_rc);
	}
}

static int emit(struct job *j, const char *verb, bool restore)
{
	char *buf = malloc(256 * 1024);
	if (!buf) return -ENOMEM;
	strbuf sb;
	sb_init(&sb, buf, 256 * 1024);
	render(&sb, j, verb, restore);
	int r = sb_ok(&sb) ? 0 : -ENOBUFS;
	if (!r && restore) {
		mkdir("/etc/omci-ng", 0755);
		r = io_replace_file(UE_REPORT_PATH, buf, sb.len, 0644);
	}
	if (g_json && sb_ok(&sb)) io_write_all(1, buf, sb.len);
	else human(j, restore);
	free(buf);
	return r;
}

/* ---------------------------------------------------------------------------------------------- the expert menu */
#define UE_UI_MENU "/usr/share/luci/menu.d/luci-app-gpon-expert.json"
#define UE_UI_MENU_TEMPLATE "/usr/share/peterpon/menu.d/luci-app-gpon-expert.json"
static const char *ui_menu_sync(void)
{
	struct pkg k;
	char v[16];
	memset(&k, 0, sizeof k);
	bool expert = !pkg_load(&k, "gpon", "/etc/config", NULL) && gk_flag("gpon.ui.expert", pkg_get(&k, "ui", "expert", v, sizeof v));
	pkg_free(&k);
	const char *res = "simple";
	u32 len = 0;
	char *t = expert ? read_whole(UE_UI_MENU_TEMPLATE, &len) : NULL;
	if (t) {
		res = io_replace_file(UE_UI_MENU, t, len, 0644) ? "failed" : "expert";
		free(t);
	} else {
		if (unlink(UE_UI_MENU) && errno != ENOENT) res = "failed";
		else if (expert) res = "no_template";
	}
	DIR *d = opendir("/tmp");
	struct dirent *de;
	while (d && (de = readdir(d))) {
		if (strncmp(de->d_name, "luci-indexcache", 15)) continue;
		char p[300];
		snprintf(p, sizeof p, "/tmp/%s", de->d_name);
		unlink(p);
	}
	if (d) closedir(d);
	return res;
}

/* ---------------------------------------------------------------------------------------------- verbs */
static int do_restore(const char *archive, bool dry)
{
	struct job *j = calloc(1, sizeof *j);
	if (!j) return 1;
	j->archive = archive;
	int rc = prepare(j);
	if (rc) {
		job_free(j);
		free(j);
		free(g_env);
		return rc;
	}
	if (!dry && j->plan->id_refused) {
		emit(j, "plan", false);
		slog(LOG_WARNING, "Configuration NOT restored from a backup of %s: this module's stored EEPROM image "
		     "cannot be edited safely (%s).", j->unit.same ? "this module" : "another module", j->plan->id_refused);
		job_free(j);
		free(j);
		free(g_env);
		return 1;
	}
	if (dry) {
		emit(j, "plan", false);
		job_free(j);
		free(j);
		free(g_env);
		return 0;
	}
	install_tree(j, j->x, "/");
	j->ui_menu = ui_menu_sync();
	sync();
	cut("env");
	if (!j->failed) env_apply(j);
	cut("eeprom");
	eeprom_sync(j);                             /* the live EEPROM to the bytes the restore wrote */
	cut("migrate");
	config_migrate(j);
	zones_normalise(j);                         /* the zones' network lists name the module's interfaces */
	cut("snapshot");
	/* this module's snapshot: written by the env layer's hook when the env changed; refreshed here in every case (the chip) */
	do_snapshot();
	cut("report");
	int er = emit(j, "restore", true);
	slog(j->failed || j->env_err ? LOG_WARNING : LOG_NOTICE,
	     "Configuration restored from a backup of %s: %u files, boot loader settings %s%s%s%s.",
	     j->unit.same ? "this module" : "another module", j->installed,
	     j->failed ? "not applied (files failed)" : j->env_err ? "not applied: " : j->env_written ? "applied" : "unchanged",
	     j->env_err ? j->env_why : "", !j->unit.same ? "; this module's calibration and MAC addresses were kept" : "",
	     identity_restored(j) ? "; the GPON identity is the backup's" : "");
	if (str_eq(j->eeprom, "failed"))
		slog(LOG_WARNING, "The restored identity is NOT in the running EEPROM (sfp_i2c exit %d): run \"sfp_i2c -R ident\" before "
		     "the reboot, or the module saves its previous identity again.", j->eeprom_rc);
	if (er) slog(LOG_WARNING, "The restore report %s could not be written (error %d).", UE_REPORT_PATH, er);
	rc = j->failed ? 3 : 0;
	job_free(j);
	free(j);
	free(g_env);
	return rc;
}

/* plan without an archive: the env's inventory and what a restore does with each class */
static const char *class_action(u8 cls, const char *name, bool same)
{
	switch (cls) {
	case UE_C_LCT: case UE_C_ANCHOR: case UE_C_SETTING: case UE_C_UBOOT_USER: return "apply";
	case UE_C_CONSOLE: return str_eq(name, "asc0") ? "apply" : "never";
	case UE_C_FACTORY: return !same ? "never" : str_eq(name, "ethaddr") ? "apply" : "keep";
	case UE_C_IDENTITY: return !same && str_eq(name, "sfp_a2_info") ? "fields_reset" : "from_backup";
	default: return "never";
	}
}

static int do_inventory(void)
{
	int r = env_read();
	if (r) {
		dprintf(2, "omng unit_env: the boot loader settings cannot be read (error %d)\n", r);
		return 1;
	}
	char *buf = malloc(128 * 1024);
	if (!buf) return 1;
	strbuf sb;
	sb_init(&sb, buf, 128 * 1024);
	omng_env_open(&sb, "unit_env_vars", UE_VERSION, (s32)getpid());
	sb_puts(&sb, ",\"unit_env_vars\":{\"version\":1,\"vars\":[");
	u32 n = 0;
	for (const char *e = uenv_next(g_env, g_envlen, NULL); e; e = uenv_next(g_env, g_envlen, e)) {
		const char *eq = strchr(e, '=');
		if (!eq || eq == e || eq - e >= 128) continue;
		char nm[128];
		memcpy(nm, e, (size_t)(eq - e));
		nm[eq - e] = 0;
		u8 c = ue_class_of(nm);
		if (g_json) {
			if (n++) sb_putc(&sb, ',');
			sb_puts(&sb, "{\"name\":");
			omng_json_str(&sb, nm);
			sb_puts(&sb, ",\"class\":");
			omng_json_str(&sb, ue_class_name(c));
			sb_puts(&sb, ",\"in_snapshot\":");
			omng_json_bool(&sb, ue_class_in_snapshot(c));
			sb_puts(&sb, ",\"same_module\":");
			omng_json_str(&sb, class_action(c, nm, true));
			sb_puts(&sb, ",\"other_module\":");
			omng_json_str(&sb, class_action(c, nm, false));
			sb_putc(&sb, '}');
		} else {
			dprintf(1, "%-28s %-11s snapshot:%-3s same module:%-10s other module:%s\n", nm, ue_class_name(c),
				ue_class_in_snapshot(c) ? "yes" : "no", class_action(c, nm, true), class_action(c, nm, false));
		}
	}
	sb_puts(&sb, "]}");
	omng_env_close(&sb, 0, (u32)(mono_ms() / 1000u));
	if (g_json) {
		if (!sb_ok(&sb)) { free(buf); return 1; }
		io_write_all(1, buf, sb.len);
	}
	free(buf);
	free(g_env);
	return 0;
}

#define UE_PREINIT_CFG "/tmp/unit_env.fw_env.config"
static bool g_preinit;

static const char *reset_cfg(void)
{
	return omng_uenv_preinit_cfg(UE_PREINIT_CFG);
}

struct mtdinfo { int idx; u32 size, erasesize; char dev[24]; };
/* the ONE row of r[] named `name` (lib/mtd: none when two rows carry it) -> its index, size, erase size and /dev path */
static bool mtd_info_of(const struct mtd_row *r, u32 n, const char *name, struct mtdinfo *m)
{
	int i = mtd_row_find(r, n, name);
	if (i < 0) return false;
	m->idx = (int)r[i].idx;
	m->size = r[i].size;
	m->erasesize = r[i].erasesize;
	snprintf(m->dev, sizeof m->dev, "/dev/mtd%u", r[i].idx);
	return true;
}

/* is this boot an initramfs (a RAM boot)? the last mount on "/" in /proc/mounts: rootfs / tmpfs / ramfs. -1 unknown */
static int ram_boot(void)
{
	char t[8192];
	long n = io_read_file("/proc/mounts", t, sizeof t);
	if (n <= 0) return -1;
	char type[32] = "";
	for (char *l = t; l && *l; ) {
		char *e = strchr(l, '\n');
		if (e) *e = 0;
		char dev[128], mp[128], ty[32];
		if (sscanf(l, "%127s %127s %31s", dev, mp, ty) == 3 && str_eq(mp, "/")) strlcpy(type, ty, sizeof type);
		l = e ? e + 1 : NULL;
	}
	if (!type[0]) return -1;
	return str_eq(type, "rootfs") || str_eq(type, "tmpfs") || str_eq(type, "ramfs");
}

/* is /dev/mtdblock<idx> mounted? */
static bool mtd_mounted(int idx)
{
	char t[8192], want[32];
	long n = io_read_file("/proc/mounts", t, sizeof t);
	if (n <= 0) return false;
	snprintf(want, sizeof want, "/dev/mtdblock%d ", idx);
	return strstr(t, want) != NULL;
}

static int g_kfd = -1;
/* phase B speaks to the kernel log (no syslog in preinit); the other verbs through say() */
static void klog(const char *fmt, ...) ATTR_PRINTF(1, 2);
static void klog(const char *fmt, ...)
{
	char b[400];
	va_list ap;
	va_start(ap, fmt);
	int n = vsnprintf(b + 13, sizeof b - 14, fmt, ap);
	va_end(ap);
	if (!g_preinit) {
		say("%s", b + 13);
		if (n > 0) slog(LOG_NOTICE, "%s", b + 13);
		return;
	}
	memcpy(b, "<5>unit_env: ", 13);
	size_t l = strlen(b);
	b[l++] = '\n';
	if (g_kfd < 0) g_kfd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
	if (g_kfd >= 0) io_write_all(g_kfd, b, l);
	else io_write_all(2, b + 3, l - 3);
}

/* n bytes into erased cells at off, read back. 0 or -EIO */
static int mark_put(int fd, const u8 *p, u32 n, u32 off)
{
	u8 rb[OMNG_JFFS2_CLEAN_LEN];
#ifdef UE_TEST_HOOKS
	const char *bad = getenv("UE_MARK_FAIL");                  /* $UE_MARK_FAIL=OFFSET: a cleanmarker there is not taken */
	if (bad && n == sizeof rb && strtoul(bad, NULL, 0) == off) return -EIO;
#endif
	return io_pwrite_all(fd, p, n, off) != (long)n || io_pread_full(fd, rb, n, off) != (long)n || memcmp(rb, p, n) ? -EIO : 0;
}

/* erase every block of the mtd /proc/mtd names `name` (want = that name, for the guard), read it back blank; with mark, then
 * mark every block clean: an empty JFFS2, which mount_root mounts as it is. The first block last, so that a block that does not
 * take its mark leaves the first one free for fstools' 0xdeadc0de, what a freshly written image has there (mount_root: a tmpfs
 * overlay; `done` erases and formats: libfstools/overlay.c). 0 or -errno. */
static int mtd_erase_all(const struct mtdinfo *m, const char *want, bool mark, u32 *blocks)
{
	*blocks = 0;
	int fd = open(m->dev, O_RDWR | O_CLOEXEC);
	if (fd < 0) return -errno;
	struct stat st;
	int r = 0;
	if (fstat(fd, &st)) { r = -errno; goto out; }
	bool chr = S_ISCHR(st.st_mode);
	if (omng_mtd_guard_named(m->dev, chr, UNIT_ENV_MTD_WRITE, false, NULL, want) != OMNG_MTD_OK) { r = -EPERM; goto out; }
	if (mtd_mounted(m->idx)) { r = -EBUSY; goto out; }
	u32 size = m->size, es = m->erasesize;
	if (chr) {
		struct mtdio_info mi;
		if (ioctl(fd, MTDIO_GETINFO, &mi)) { r = -errno; goto out; }
		size = mi.size;
		es = mi.erasesize;
	}
	if (!es || size % es || !size) { r = -EINVAL; goto out; }
	u8 *buf = malloc(es);
	if (!buf) { r = -ENOMEM; goto out; }
	for (u32 off = 0; off < size; off += es) {
#ifdef UE_TEST_HOOKS
		if (g_cut_partial && g_cut_at && g_steps + 1 == g_cut_at) {  /* this step is the cut: THIS block left half erased */
			g_steps++;
			memset(buf, 0xff, es / 2);
			io_pwrite_all(fd, buf, es / 2, off);
			dprintf(1, "cut inside the erase of block %u\n", off / es);
			_exit(99);
		}
#endif
		cut("erase");
		if (chr) {
			/* unlock = true: the erased partition is written next by another program (the overlay's JFFS2, a flash) */
			if ((r = mtd_erase(fd, off, es, true))) break;
		} else {
			memset(buf, 0xff, es);
#ifdef UE_TEST_HOOKS
			/* $UE_ERASE_STUCK=N: block N of a file-backed mtd keeps one programmed bit (a worn sector) */
			const char *stuck = getenv("UE_ERASE_STUCK");
			if (stuck && strtoul(stuck, NULL, 10) == off / es) buf[es / 3] = 0xfe;
#endif
			if (io_pwrite_all(fd, buf, es, off) != (long)es) { r = -EIO; break; }
		}
		(*blocks)++;
	}
	for (u32 off = 0; !r && off < size; off += es) {           /* read back: every byte blank */
		if (io_pread_full(fd, buf, es, off) != (long)es) { r = -EIO; break; }
		for (u32 i = 0; i < es; i++)
			if (buf[i] != 0xff) { r = -EIO; break; }
	}
	free(buf);
	if (!r && mark) {
		static const u8 clean[OMNG_JFFS2_CLEAN_LEN] = OMNG_JFFS2_CLEAN, dc[4] = { 0xde, 0xad, 0xc0, 0xde };
		u32 off = size;
		do {
			off -= es;
			cut("mark");
			r = mark_put(fd, clean, sizeof clean, off);
		} while (!r && off);
		if (r && off) r = mark_put(fd, dc, sizeof dc, 0);
	}
	if (!r && fsync(fd) && errno != EINVAL) r = -errno;
out:
	close(fd);
	return r;
}

/* ---------------------------------------------------------------------------------------------- the facts */
struct rfacts {
	int ram;                               /* ram_boot() */
	int running, committed;                /* -1 unknown */
	bool marker, marker_ok;
	int mslot, mstage;
	bool overlay;                          /* rootfs_data exists */
	struct mtdinfo ov, other;
	bool other_present;
	bool running_retired;
	const char *refused;                   /* a fixed code, or NULL */
};

static void reset_facts(struct rfacts *f)
{
	memset(f, 0, sizeof *f);
	f->ram = ram_boot();
	/* /proc/mtd once (lib/mtd): a table we cannot hold whole names nothing */
	char t[4096];
	struct mtd_row rows[32];
	long n = io_read_file("/proc/mtd", t, sizeof t);
	u32 k = n > 0 ? mtd_rows(t, (size_t)n, rows, ARRAY_LEN(rows)) : 0;
	if (k > ARRAY_LEN(rows)) k = 0;
	f->running = mtd_slot_by_names(rows, k);
	f->committed = omng_boot_slot(env_get("bootcmd"), env_get("committed_image"));
	/* a layout with ONE slot (a "linux" partition and neither image0 nor image1: a whole-flash layout)
	 * has no other slot to mistake the marker for: the committed one is the one that boots (an image0 or
	 * image1 on two rows is NOT absent: no answer) */
	if (f->running < 0 && mtd_row_find(rows, k, "linux") >= 0 && mtd_row_find(rows, k, "image0") == -1 &&
	    mtd_row_find(rows, k, "image1") == -1)
		f->running = f->committed;
	const char *mk = env_get(UE_RESET_MARKER);
	f->marker = mk != NULL;
	f->marker_ok = ue_marker_parse(mk, &f->mslot, &f->mstage);
	f->overlay = mtd_info_of(rows, k, "rootfs_data", &f->ov);
	if (f->running >= 0) {
		char on[8];
		snprintf(on, sizeof on, "image%d", !f->running);
		f->other_present = mtd_info_of(rows, k, on, &f->other);
		f->running_retired = omng_flash_bad_names(env_get(OMNG_FLASH_BAD_VAR), f->running);
	}
}

/* ---------------------------------------------------------------------------------------------- one transaction */
enum { TX_PLAN_RESET, TX_MARK, TX_SLOT, TX_CANCEL, TX_DONE };
struct txres { bool tried, written; int err; char why[200]; };

/* ONE env transaction under the lock, planned on the env AS IT IS NOW: every row through ue_reset_write_ok (one refusal refuses
 * all), the MTD guard, omng_uenv_setvars (the env-safety verdict, CRC-last), then read back */
static void reset_txn(int kind, int running, struct ue_plan *p, struct ue_reset_out *o, struct txres *t)
{
	memset(t, 0, sizeof *t);
	int r = omng_uenv_open(&g_x, g_cfg, NULL, uenv_flags(), true, OMNG_UENV_RT_LOCK, "unit_env");
	if (r) {
		t->err = r;
		snprintf(t->why, sizeof t->why, "the boot loader settings cannot be read");
		return;
	}
	u32 hdr = g_x.e.redundant ? 5 : 4;
	const u8 *now = g_x.e.img[g_x.e.current] + hdr;
	u32 nl = g_x.e.envsize - hdr;
	int ms = -1, mst = 0;
	bool committed = ue_marker_parse(uenv_get(now, nl, UE_RESET_MARKER), &ms, &mst) && ms == running;
	struct ue_rw w = { 0, running, committed, uenv_get(now, nl, OMNG_FLASH_BAD_VAR) };
	char mk[8];
	memset(p, 0, sizeof *p);
	switch (kind) {
	case TX_PLAN_RESET: {
		snprintf(mk, sizeof mk, "%d:2", running);
		struct ue_reset_in in = { now, nl, mk };
		w.mode = UE_RW_RUN;
		if (ue_plan_reset(&in, p, o) || o->refused) {
			t->err = -EPERM;
			snprintf(t->why, sizeof t->why, "the reset was refused: %s", o->refused ? o->refused : "the plan does not fit");
			goto out;
		}
		break;
	}
	default: {
		/* the small fixed batches: rows made here, the same writer rule */
		static char names[4][24], vals[4][8];
		u32 k = 0;
		if (kind == TX_MARK) {
			w.mode = UE_RW_MARK;
			snprintf(vals[0], sizeof vals[0], "%d", running);
			p->r[k++] = (struct ue_row){ UE_RESET_MARKER, ue_class_of(UE_RESET_MARKER), UE_A_SET, vals[0], "reset_marker" };
		} else if (kind == TX_SLOT) {
			w.mode = UE_RW_SLOT;
			snprintf(names[0], sizeof names[0], "image%d_is_valid", !running);
			snprintf(names[1], sizeof names[1], "image%d_version", !running);
			snprintf(names[2], sizeof names[2], "image%d_is_valid", running);
			snprintf(vals[3], sizeof vals[3], "%d", running);
			p->r[k++] = (struct ue_row){ names[0], ue_class_of(names[0]), UE_A_SET, "0", "other_slot" };
			if (uenv_get(now, nl, names[1]))
				p->r[k++] = (struct ue_row){ names[1], ue_class_of(names[1]), UE_A_DELETE, NULL, "other_slot" };
			p->r[k++] = (struct ue_row){ "committed_image", ue_class_of("committed_image"), UE_A_SET, vals[3], "running_slot" };
			p->r[k++] = (struct ue_row){ names[2], ue_class_of(names[2]), UE_A_SET, "1", "running_slot" };
		} else {                                         /* TX_CANCEL / TX_DONE: the marker deleted */
			w.mode = kind == TX_CANCEL ? UE_RW_CANCEL : UE_RW_RUN;
			if (uenv_get(now, nl, UE_RESET_MARKER))
				p->r[k++] = (struct ue_row){ UE_RESET_MARKER, ue_class_of(UE_RESET_MARKER), UE_A_DELETE, NULL, "reset_marker" };
		}
		p->n = k;
		p->nb = 0;
		for (u32 i = 0; i < k; i++) {
			const char *cv = uenv_get(now, nl, p->r[i].name);
			bool same = p->r[i].act == UE_A_SET ? str_eq(cv, p->r[i].value) : cv == NULL;
			if (same) { p->r[i].act = UE_A_KEEP; continue; }
			p->bn[p->nb] = p->r[i].name;
			p->bv[p->nb++] = p->r[i].act == UE_A_SET ? p->r[i].value : "";
		}
	}
	}
	if (!p->nb) goto out;
	t->tried = true;
	for (u32 i = 0; i < p->n; i++) {
		const struct ue_row *x = &p->r[i];
		if (x->act != UE_A_SET && x->act != UE_A_DELETE) continue;
		if (!ue_reset_write_ok(x, &w, uenv_get(now, nl, x->name) != NULL)) {
			t->err = -EPERM;
			snprintf(t->why, sizeof t->why, "%s may not be written by a reset", x->name);
			goto out;
		}
	}
	for (u32 i = 0; i < g_x.e.cfg.ndev; i++) {
		const struct uenv_dev *d = &g_x.e.cfg.dev[i];
		if (omng_mtd_guard_dev(d->path, d->is_chr, UNIT_ENV_MTD_WRITE, false, NULL) != OMNG_MTD_OK) {
			t->err = -EPERM;
			snprintf(t->why, sizeof t->why, "the boot loader settings on %s may not be written by this program", d->path);
			goto out;
		}
	}
	char why[200] = "";
	cut("env");
	r = omng_uenv_setvars(&g_x, p->bn, p->bv, p->nb, &t->written, why, sizeof why);
	if (r) {
		t->err = r;
		snprintf(t->why, sizeof t->why, "%s", r == -EPROTO ? why : "the write failed");
		goto out;
	}
	now = g_x.e.img[g_x.e.current] + hdr;
	for (u32 i = 0; i < p->nb; i++) {
		const char *v = uenv_get(now, nl, p->bn[i]);
		if (p->bv[i][0] ? !str_eq(v, p->bv[i]) : v != NULL) {
			t->err = -EIO;
			snprintf(t->why, sizeof t->why, "the read-back of %s differs", p->bn[i]);
			break;
		}
	}
	cut("env_done");
out:
	omng_uenv_release(&g_x);
}

/* ---------------------------------------------------------------------------------------------- the document */
struct rdoc {
	const char *verb, *result;
	const struct rfacts *f;
	const struct ue_plan *p;               /* the batch shown (NULL: none) */
	const struct ue_reset_out *o;
	const struct txres *tx;                /* the last transaction (NULL: none) */
	bool other_asked, other_erased, overlay_erased;
	u32 other_blocks, overlay_blocks;
	int err;
	const char *why;
};

static void jint_or_null(strbuf *sb, int v)
{
	if (v >= 0) sb_printf(sb, "%d", v);
	else sb_puts(sb, "null");
}

static int reset_emit(const struct rdoc *d, bool to_file)
{
	char *buf = malloc(128 * 1024);
	if (!buf) return -ENOMEM;
	strbuf sb;
	sb_init(&sb, buf, 128 * 1024);
	const struct rfacts *f = d->f;
	omng_env_open(&sb, "unit_env_reset", UE_VERSION, (s32)getpid());
	sb_puts(&sb, ",\"unit_env_reset\":{\"version\":1,\"verb\":");
	omng_json_str(&sb, d->verb);
	sb_puts(&sb, ",\"boot\":");
	omng_json_str(&sb, f->ram == 1 ? "ram" : f->ram == 0 ? "flash" : "unknown");
	sb_puts(&sb, ",\"slot\":{\"running\":");
	jint_or_null(&sb, f->running);
	sb_puts(&sb, ",\"committed\":");
	jint_or_null(&sb, f->committed);
	sb_puts(&sb, "},\"marker\":{\"present\":");
	omng_json_bool(&sb, f->marker);
	sb_puts(&sb, ",\"slot\":");
	jint_or_null(&sb, f->marker_ok ? f->mslot : -1);
	sb_puts(&sb, ",\"stage\":");
	jint_or_null(&sb, f->marker_ok ? f->mstage : -1);
	sb_puts(&sb, ",\"this_slot\":");
	omng_json_bool(&sb, f->marker_ok && f->mslot == f->running);
	sb_puts(&sb, "},\"serial\":");
	omng_json_str(&sb, d->o ? d->o->serial : "none");
	sb_puts(&sb, ",\"eeprom\":");
	omng_json_str(&sb, d->o ? d->o->a2 : "absent");
	sb_puts(&sb, ",\"lct\":{\"address\":");
	omng_json_str(&sb, UE_LCT_DEFAULT_ADDR);
	sb_puts(&sb, ",\"netmask\":");
	omng_json_str(&sb, UE_LCT_DEFAULT_MASK);
	sb_puts(&sb, "},\"other_slot\":{\"asked\":");
	omng_json_bool(&sb, d->other_asked);
	sb_puts(&sb, ",\"present\":");
	omng_json_bool(&sb, f->other_present);
	sb_puts(&sb, ",\"slot\":");
	jint_or_null(&sb, f->running >= 0 ? !f->running : -1);
	sb_puts(&sb, ",\"erased\":");
	omng_json_bool(&sb, d->other_erased);
	sb_printf(&sb, ",\"blocks\":%u},\"overlay\":{\"present\":", d->other_blocks);
	omng_json_bool(&sb, f->overlay);
	sb_puts(&sb, ",\"erased\":");
	omng_json_bool(&sb, d->overlay_erased);
	sb_printf(&sb, ",\"blocks\":%u},\"env\":[", d->overlay_blocks);
	for (u32 i = 0; d->p && i < d->p->n; i++) {
		if (i) sb_putc(&sb, ',');
		sb_puts(&sb, "{\"name\":");
		omng_json_str(&sb, d->p->r[i].name);
		sb_puts(&sb, ",\"class\":");
		omng_json_str(&sb, ue_class_name(d->p->r[i].cls));
		sb_puts(&sb, ",\"action\":");
		omng_json_str(&sb, ue_act_name(d->p->r[i].act));
		sb_puts(&sb, ",\"reason\":");
		omng_json_str(&sb, d->p->r[i].reason);
		sb_putc(&sb, '}');
	}
	sb_printf(&sb, "],\"env_write\":{\"changes\":%u,\"attempted\":", d->p ? d->p->nb : 0);
	omng_json_bool(&sb, d->tx && d->tx->tried);
	sb_puts(&sb, ",\"written\":");
	omng_json_bool(&sb, d->tx && d->tx->written);
	sb_puts(&sb, ",\"error\":");
	if (d->err) sb_printf(&sb, "%d", d->err);
	else sb_puts(&sb, "null");
	sb_puts(&sb, ",\"why\":");
	jstr_or_null(&sb, d->why && d->why[0] ? d->why : NULL);
	sb_puts(&sb, "},\"refused\":");
	jstr_or_null(&sb, f->refused);
	sb_puts(&sb, ",\"result\":");
	omng_json_str(&sb, d->result);
	sb_putc(&sb, '}');
	omng_env_close(&sb, 0, (u32)(mono_ms() / 1000u));
	int r = sb_ok(&sb) ? 0 : -ENOBUFS;
	if (!r && to_file) {
		mkdir("/var/run/omci-ng", 0755);
		r = io_replace_file(UE_RESET_REPORT, buf, sb.len, 0644);
	}
	if (g_json && !r) io_write_all(1, buf, sb.len);
	free(buf);
	return r;
}

/* the human lines (no value: names and actions) */
static void reset_human(const struct rdoc *d)
{
	if (g_json || g_preinit) return;
	const struct rfacts *f = d->f;
	say("reset to defaults: %s", d->result);
	if (f->refused) say("refused: %s", f->refused);
	if (d->o) say("GPON serial after the reset: %s", str_eq(d->o->serial, "factory") ? "the factory serial"
						     : str_eq(d->o->serial, "kept") ? "the current one (no factory serial on this module)" : "none");
	say("address after the reset: %s, netmask %s", UE_LCT_DEFAULT_ADDR, UE_LCT_DEFAULT_MASK);
	if (f->marker) say("a reset is pending for slot %d (stage %d)", f->mslot, f->mstage);
	for (u32 i = 0; d->p && i < d->p->n; i++)
		if (d->p->r[i].act == UE_A_SET || d->p->r[i].act == UE_A_DELETE)
			say("%s %s (%s)", d->p->r[i].act == UE_A_SET ? "set" : "delete", d->p->r[i].name, d->p->r[i].reason);
	if (d->other_asked) say("the other slot: %s", d->other_erased ? "erased, marked invalid" : "not erased");
	if (d->err) say("not done: %s", d->why ? d->why : "error");
}

static void reset_boot_ip(void)
{
	static char t[4096], ip[4096];
	char out[512];
	long n = io_read_file("/proc/cmdline", t, sizeof t);
	if (n <= 0) return;
	u32 k = 0;
	for (const char *p = t; *p;) {                        /* the ip= tokens (the command line's space-separated words) */
		if (!strncmp(p, "ip=", 3)) k++;
		while (*p && *p != ' ') p++;
		while (*p == ' ') p++;
	}
	if (k != 1 || !omng_cmdline_get(t, "ip", ip, sizeof ip) || !ip[0]) return;
	const char *was[UE_BIP_N] = { env_get("ipaddr"), env_get("gatewayip"), env_get("netmask") };
	/* the batch leaves exactly these (ue_plan_reset; ue_reset_write_ok lets nothing else through; reset_txn read them back) */
	const char *now[UE_BIP_N] = { UE_LCT_DEFAULT_ADDR, NULL, UE_LCT_DEFAULT_MASK };
	if (ue_reset_boot_ip(ip, was, now, out, sizeof out - 1) <= 0) return;
	size_t l = strlen(out);
	out[l++] = '\n';
	mkdir("/var/run/omci-ng", 0755);
	if (io_replace_file(UE_RESET_BOOT_IP, out, l, 0644))
		klog("reset to defaults: this start keeps the old address; the next start uses %s", UE_LCT_DEFAULT_ADDR);
	else
		klog("reset to defaults: this start uses %s (netmask %s), not the old address the boot loader handed over",
		     UE_LCT_DEFAULT_ADDR, UE_LCT_DEFAULT_MASK);
}

/* ---------------------------------------------------------------------------------------------- the verbs */
static const char *reset_refusal(const struct rfacts *f, const struct ue_reset_out *o, bool other)
{
	if (f->ram != 0) return f->ram == 1 ? "ram_boot" : "boot_unknown";
	if (f->running < 0) return "slot_unknown";
	if (f->committed != f->running) return "switch_pending";
	if (!f->overlay) return "no_overlay";
	if (f->marker && f->marker_ok && f->mslot != f->running) return "marker_other_slot";
	if (f->marker && !f->marker_ok) return "marker_invalid";
	if (other && !f->other_present) return "no_other_slot";
	/* --other-slot retires the other slot and asserts the booting one valid; when a flash test RETIRED the booting slot
	 * (flash_bad), that would leave a retired slot as the only one U-Boot may start — refused, nothing written */
	if (other && f->running_retired) return "running_retired";
	return o->refused;
}

/* reset --plan / --go */
static int do_reset(bool go, bool other, bool reboot)
{
	g_cfg = reset_cfg();
	struct rfacts f;
	static struct ue_plan p;
	struct ue_reset_out o = { "none", "absent", NULL };
	struct rdoc d = { go ? "go" : "plan", "planned", &f, &p, &o, NULL, other, false, false, 0, 0, 0, NULL };
	int r = env_read();
	if (r) {
		memset(&f, 0, sizeof f);
		f.ram = ram_boot();
		f.running = f.committed = -1;
		f.refused = "env_unreadable";
		d.p = NULL;
		d.result = "refused";
		reset_emit(&d, false);
		reset_human(&d);
		return 1;
	}
	reset_facts(&f);
	struct ue_reset_in in = { g_env, g_envlen, NULL };
	if (f.running >= 0) {
		static char mk[8];
		snprintf(mk, sizeof mk, "%d:2", f.running);
		in.marker_want = mk;
	}
	if (ue_plan_reset(&in, &p, &o)) o.refused = "plan_too_big";
	f.refused = reset_refusal(&f, &o, other);
	if (f.refused) {
		d.result = "refused";
		reset_emit(&d, false);
		reset_human(&d);
		free(g_env);
		return 1;
	}
	if (!go) {
		reset_emit(&d, false);
		reset_human(&d);
		free(g_env);
		return 0;
	}
	static struct ue_plan tp;
	struct ue_reset_out to;
	struct txres tx;
	d.tx = &tx;
	if (other) {
		cut("slot");
		reset_txn(TX_SLOT, f.running, &tp, &to, &tx);
		if (tx.err) {
			d.err = tx.err, d.why = tx.why, d.result = "failed";
			goto done;
		}
		char on[8];
		snprintf(on, sizeof on, "image%d", !f.running);
		int e = mtd_erase_all(&f.other, on, false, &d.other_blocks);
		if (e) {
			d.err = e, d.why = "the other slot could not be erased", d.result = "failed";
			goto done;
		}
		d.other_erased = true;
	}
	cut("mark");
	reset_txn(TX_MARK, f.running, &tp, &to, &tx);
	if (tx.err) {
		d.err = tx.err, d.why = tx.why, d.result = "failed";
		goto done;
	}
	f.marker = f.marker_ok = true;
	f.mslot = f.running;
	f.mstage = 1;
	d.result = "pending";
	slog(LOG_NOTICE, "A reset to defaults is committed: it runs at the next start of this slot%s.",
	     d.other_erased ? "; the other slot was erased" : "");
done:
	reset_emit(&d, false);
	reset_human(&d);
	free(g_env);
	if (str_eq(d.result, "pending") && reboot) {
		/* the reason in syslog and in the kernel-log line that survives the reboot */
		static const char why[] = "to apply the reset to defaults (unit_env reset --reboot)";
		r = omng_reboot_start("unit_env", why, 0, 1000);
		if (r) omng_reboot_run("unit_env", why, 0, 1000);
	}
	return str_eq(d.result, "pending") ? 0 : 1;
}

/* reset --cancel: the marker deleted while the reset has not started */
static int do_reset_cancel(void)
{
	g_cfg = reset_cfg();
	struct rfacts f;
	struct rdoc d = { "cancel", "nothing", &f, NULL, NULL, NULL, false, false, false, 0, 0, 0, NULL };
	if (env_read()) {
		memset(&f, 0, sizeof f);
		f.running = f.committed = -1;
		f.refused = "env_unreadable";
		d.result = "refused";
		reset_emit(&d, false);
		reset_human(&d);
		return 1;
	}
	reset_facts(&f);
	if (f.marker && f.marker_ok && f.mstage == 2) {
		/* the env half is done: only the overlay erase is left; cancelling would leave the old settings on a reset identity */
		f.refused = "reset_half_done";
		d.result = "refused";
	} else if (f.marker) {
		static struct ue_plan tp;
		struct ue_reset_out to;
		struct txres tx;
		reset_txn(TX_CANCEL, f.running >= 0 ? f.running : 0, &tp, &to, &tx);
		d.tx = &tx;
		d.p = &tp;
		if (tx.err) d.err = tx.err, d.why = tx.why, d.result = "failed";
		else d.result = "cancelled", f.marker = false;
		if (!tx.err) slog(LOG_NOTICE, "The pending reset to defaults was cancelled.");
	}
	reset_emit(&d, false);
	reset_human(&d);
	free(g_env);
	return str_eq(d.result, "cancelled") || str_eq(d.result, "nothing") ? 0 : 1;
}

/* reset --preinit: phase B (the preinit hook, before mount_root). Silent and quick without a marker. */
static int do_reset_preinit(void)
{
	g_preinit = true;
	omng_unitsnap_path = NULL;             /* /etc is the read-only rom here: no write-through of the snapshot */
	g_cfg = reset_cfg();
	if (env_read_if(UE_RESET_MARKER)) return 0;   /* nothing can be known; config_onu's boot check reports the env */
	if (!env_get(UE_RESET_MARKER)) { free(g_env); return 0; }
	struct rfacts f;
	reset_facts(&f);
	/* a RAM boot never consumes it (the hook is not registered there either): the marker waits for a flash start */
	if (f.ram != 0) { free(g_env); return 0; }
	static struct ue_plan p;
	struct ue_reset_out o = { "none", "absent", NULL };
	struct txres tx;
	struct rdoc d = { "preinit", "failed", &f, &p, &o, &tx, false, false, false, 0, 0, 0, NULL };
	memset(&tx, 0, sizeof tx);
	int rc = 1;
	if (!f.marker_ok) {
		f.refused = "marker_invalid";
		d.result = "refused";
		d.p = NULL;
		klog("a reset marker with an unknown value is in the boot loader settings; nothing was reset");
		goto done;
	}
	if (f.running < 0 || !f.overlay) {
		f.refused = f.running < 0 ? "slot_unknown" : "no_overlay";
		d.result = "refused";
		d.p = NULL;
		klog("a reset to defaults is pending but this boot cannot run it (%s)", f.refused);
		goto done;
	}
	if (f.mslot != f.running) {
		d.result = "other_slot";
		d.p = NULL;
		klog("a reset to defaults is pending for the other slot; this slot is left as it is");
		rc = 0;
		goto done;
	}
	klog("reset to defaults: starting (slot %d)", f.running);
	reset_txn(TX_PLAN_RESET, f.running, &p, &o, &tx);
	if (tx.err) {
		f.refused = o.refused;
		d.err = tx.err, d.why = tx.why, d.result = o.refused ? "refused" : "failed";
		klog("reset to defaults NOT done: %s; it is tried again at the next start", tx.why);
		goto done;
	}
	f.mstage = 2;
	reset_boot_ip();                       /* the env holds the reset's address from here on; this start's ip= does not */
	int e = mtd_erase_all(&f.ov, "rootfs_data", true, &d.overlay_blocks);
	if (e) {
		d.err = e, d.why = "the settings partition could not be erased";
		klog("reset to defaults: the settings partition could not be erased (error %d); it is tried again at the next start", e);
		goto done;
	}
	d.overlay_erased = true;
	static struct ue_plan tp;
	struct ue_reset_out to;
	struct txres t2;
	cut("done");
	reset_txn(TX_DONE, f.running, &tp, &to, &t2);
	if (t2.err) {
		d.err = t2.err, d.why = t2.why;
		klog("reset to defaults: done, but the marker could not be removed (%s); the next start repeats the erase", t2.why);
		goto done;
	}
	f.marker = false;
	d.result = "done";
	rc = 0;
	klog("reset to defaults: done (%u settings changed, %u blocks erased)", p.nb, d.overlay_blocks);
done:
	reset_emit(&d, true);
	free(g_env);
	return rc;
}

#define UE_ET_REPORT "/var/run/omci-ng/unit_env_envtest.json"
#define UE_BOOT_ID "/proc/sys/kernel/random/boot_id"
#define UE_ENV_LOCK "/var/lock/fw_printenv.lock"
#define UE_RUN_LOCK "/var/lock/unit_env_envtest.lock"
#define UE_ET_LOCK_MS 60000u
#define UE_ET_SLOW_MS 2000u           /* an erase slower than the slowest datasheet maximum of the two parts (W25Q128 64 KiB: 2 s) */

static void boot_id(char *out, u32 cap)
{
	out[0] = 0;
	long n = io_read_file(UE_BOOT_ID, out, cap);
	if (n <= 0) { out[0] = 0; return; }
	out[n < (long)cap ? n : (long)cap - 1] = 0;
	char *nl = strchr(out, '\n');
	if (nl) *nl = 0;
}

static void gate_load(struct ue_gate *g)
{
	char t[512];
	long n = io_read_file(UE_GATE_PATH, t, sizeof t);
	if (n <= 0 || ue_gate_parse(g, t, (u32)n)) memset(g, 0, sizeof *g);
}

static int gate_store(const struct ue_gate *g)
{
	char t[512];
	int n = ue_gate_format(g, t, sizeof t);
	if (n < 0) return -EINVAL;
	mkdir("/var/run/omci-ng", 0755);
	return io_replace_file(UE_GATE_PATH, t, (size_t)n, 0600);
}

/* ---------------------------------------------------------------------------------------------- calgate */
static int cg_emit(const char *verb, const struct ue_gate *g, const char *refused, const char *result, bool valid)
{
	if (!g_json) {
		say("calibration backup check: %s%s%s", str_eq(result, "not_verified") ? "not verified" : result, refused ? " — " : "",
		    refused ? refused : "");
		return 0;
	}
	char buf[1024];
	strbuf sb;
	sb_init(&sb, buf, sizeof buf);
	omng_env_open(&sb, "unit_env_calgate", UE_VERSION, (s32)getpid());
	sb_puts(&sb, ",\"unit_env_calgate\":{\"version\":1,\"verb\":");
	omng_json_str(&sb, verb);
	sb_puts(&sb, ",\"state\":");
	omng_json_str(&sb, ue_gate_state_name(g->state));
	sb_puts(&sb, ",\"valid\":");
	omng_json_bool(&sb, valid);
	sb_puts(&sb, ",\"refused\":");
	jstr_or_null(&sb, refused);
	sb_puts(&sb, ",\"result\":");
	omng_json_str(&sb, result);
	sb_putc(&sb, '}');
	omng_env_close(&sb, 0, (u32)(mono_ms() / 1000u));
	if (!sb_ok(&sb)) return -ENOBUFS;
	io_write_all(1, buf, sb.len);
	return 0;
}

/* the calibration in the env, checked to unpack; NULL with *refused set otherwise */
static const char *cg_env_goi(const char **refused)
{
	const char *goi = env_get("goi_config");
	*refused = NULL;
	if (!goi || !goi[0]) { *refused = "calibration_missing"; return NULL; }
	struct co_goi *cg = malloc(sizeof *cg);
	char wb[120];
	strbuf why;
	sb_init(&why, wb, sizeof wb);
	bool ok = cg && !co_goi_unpack(cg, goi, &why);
	if (cg) explicit_bzero(cg, sizeof *cg);
	free(cg);
	if (!ok) { *refused = "calibration_invalid"; return NULL; }
	return goi;
}

static int do_calgate(const char *verb, const char *arg, const char *out)
{
	struct ue_gate g;
	char boot[40];
	const char *refused = NULL;
	boot_id(boot, sizeof boot);
	gate_load(&g);
	if (str_eq(verb, "clear")) {
		int r = unlink(UE_GATE_PATH) && errno != ENOENT ? -errno : 0;
		memset(&g, 0, sizeof g);
		cg_emit(verb, &g, r ? "cannot_remove" : NULL, r ? "failed" : "cleared", false);
		return r ? 1 : 0;
	}
	int er = env_read();
	if (er) {
		cg_emit(verb, &g, "env_unreadable", "refused", false);
		return 1;
	}
	const char *goi = cg_env_goi(&refused);
	int rc = 0;
	if (str_eq(verb, "status")) {
		const char *c = ue_gate_check(&g, boot, env_get("goi_config"));
		cg_emit(verb, &g, c, c ? "not_verified" : "verified", !c);
	} else if (str_eq(verb, "download")) {
		if (!goi || !boot[0]) {
			cg_emit(verb, &g, refused ? refused : "no_boot_id", "refused", false);
			rc = 1;
			goto out;
		}
		struct ue_gate n;
		memset(&n, 0, sizeof n);
		n.state = UE_GATE_DOWNLOADED;
		strlcpy(n.boot, boot, sizeof n.boot);
		n.time = (u32)time(NULL);
		u32 len = (u32)strlen(goi);
		if (io_random(n.salt, sizeof n.salt)) { cg_emit(verb, &g, "no_random", "failed", false); rc = 1; goto out; }
		ue_gate_hash(n.salt, goi, len, n.hash);
		/* the file first, the gate state after: a state "downloaded" never exists without the copy having been handed out */
		if (out) {
			int fd = open(out, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
			int w = fd < 0 ? -errno : 0;
			if (!w && (io_write_all(fd, goi, len) != (long)len || io_write_all(fd, "\n", 1) != 1)) w = -EIO;
			if (fd >= 0 && close(fd) && !w) w = -errno;
			if (w) { cg_emit(verb, &g, "cannot_write", "failed", false); rc = 1; goto out; }
		} else if (io_write_all(1, goi, len) != (long)len || io_write_all(1, "\n", 1) != 1) {
			rc = 1;
			goto out;
		}
		if (gate_store(&n)) {
			if (out) cg_emit(verb, &g, "cannot_store", "failed", false);
			rc = 1;
			goto out;
		}
		if (out) cg_emit(verb, &n, NULL, "downloaded", false);
	} else {                                             /* verify FILE|- */
		char *up = malloc(UE_UPLOAD_MAX + 1);
		long n = -ENOMEM;
		if (up) {
			int fd = str_eq(arg, "-") ? 0 : open(arg, O_RDONLY | O_CLOEXEC);
			if (fd < 0) n = -errno;
			else {
				n = io_read_full(fd, up, UE_UPLOAD_MAX + 1);
				if (fd) close(fd);
			}
		}
		if (n < 0 || n > (long)UE_UPLOAD_MAX) {
			cg_emit(verb, &g, n < 0 ? "upload_unreadable" : "upload_too_big", "refused", false);
			rc = 1;
		} else {
			u8 before = g.state;
			const char *v = ue_gate_verify(&g, boot, env_get("goi_config"), up, (u32)n);
			if (g.state != before || !v) {
				if (!v) g.time = (u32)time(NULL);
				if (gate_store(&g)) v = v ? v : "cannot_store", g.state = before;
			}
			cg_emit(verb, &g, v, v ? "refused" : "verified", !v);
			rc = v ? 1 : 0;
			if (v) slog(LOG_NOTICE, "The calibration backup check was refused (%s).", v);
			else slog(LOG_NOTICE, "The calibration backup was uploaded back and matches this module's calibration.");
		}
		if (up) explicit_bzero(up, UE_UPLOAD_MAX + 1);
		free(up);
	}
out:
	if (g_env) explicit_bzero(g_env, g_envlen);
	free(g_env);
	g_env = NULL;
	return rc;
}

/* ---------------------------------------------------------------------------------------------- the device */
struct etdev {
	char path[96];
	bool chr;
	int fd;
	u32 size, es;
};

static int dev_erase(struct etdev *d, u32 off, bool half)
{
	if (d->chr) return mtd_erase(d->fd, off, d->es, true);  /* the test writes the area next: left unlocked */
	/* a regular file stands for NOR flash (the tests): an erase sets every bit */
	u8 *b = malloc(d->es);
	if (!b) return -ENOMEM;
	memset(b, 0xff, d->es);
#ifdef UE_TEST_HOOKS
	if (half) {                                              /* this erase is the cut: the block left half erased */
		io_pwrite_all(d->fd, b, d->es / 2, off);
		dprintf(1, "cut inside the erase at 0x%x\n", off);
		_exit(99);
	}
	const char *stuck = getenv("UE_ET_STUCK");               /* $UE_ET_STUCK=N: block N keeps one bit programmed */
	if (stuck && strtoul(stuck, NULL, 10) == off / d->es) b[d->es / 3] = 0x7f;
#else
	(void)half;
#endif
	long w = io_pwrite_all(d->fd, b, d->es, off);
	free(b);
	return w == (long)d->es ? 0 : -EIO;
}

/* program: NOR clears bits only — a regular file is read, ANDed and written back, so a pattern programmed over a block that was
 * not erased reads back wrong in the tests as it would on the flash */
static int dev_program(struct etdev *d, u32 off, const u8 *buf, u32 n, bool half)
{
	if (d->chr) return io_pwrite_all(d->fd, buf, n, off) == (long)n ? 0 : -EIO;
	u8 *cur = malloc(n);
	if (!cur) return -ENOMEM;
	int r = io_pread_full(d->fd, cur, n, off) == (long)n ? 0 : -EIO;
	for (u32 i = 0; !r && i < n; i++) cur[i] &= buf[i];
#ifdef UE_TEST_HOOKS
	const char *np = getenv("UE_ET_NOPROG");                 /* $UE_ET_NOPROG=N: one byte of block N does not program */
	if (!r && np && strtoul(np, NULL, 10) == off / d->es) cur[n / 5] = 0xff;
	if (!r && half) {                                        /* this program is the cut: half of it landed */
		io_pwrite_all(d->fd, cur, n / 2, off);
		dprintf(1, "cut inside the program at 0x%x\n", off);
		_exit(99);
	}
#else
	(void)half;
#endif
	if (!r && io_pwrite_all(d->fd, cur, n, off) != (long)n) r = -EIO;
#ifdef UE_TEST_HOOKS
	/* $UE_ET_ALIAS=N: a program of block N also lands (16 bytes, NOR-ANDed) at the start of block N+1 — a stuck address line */
	const char *al = getenv("UE_ET_ALIAS");
	if (!r && al && strtoul(al, NULL, 10) == off / d->es && d->size / d->es > 1) {
		u32 o2 = (off / d->es + 1) % (d->size / d->es) * d->es;
		u8 x[16];
		if (io_pread_full(d->fd, x, 16, o2) == 16) {
			for (u32 i = 0; i < 16; i++) x[i] &= buf[i];
			io_pwrite_all(d->fd, x, 16, o2);
		}
	}
#endif
	free(cur);
	return r;
}

static int dev_read(struct etdev *d, u32 off, u8 *buf, u32 n)
{
	return io_pread_full(d->fd, buf, n, off) == (long)n ? 0 : -EIO;
}

/* ---------------------------------------------------------------------------------------------- the run */
struct etblk {
	const char *result;                    /* "pending" "ok" "failed" "skipped" */
	const char *why;
	u32 erase_ms, program_ms, patterns;
	bool slow;
};
struct et {
	bool test, full, go;
	const char *verb;
	struct ue_et_geo g;
	struct etdev d;
	bool redundant_bool;                   /* the BOOLEAN flag scheme (NOR; the cut build's UE_FORCE_BOOLEAN files) */
	bool valid[2];
	u8 flag[2];
	int sel;                               /* the copy both readers boot now (-1 none / they disagree) */
	struct ue_rebuild rb;
	struct ue_gate gate;
	const char *gate_refused;
	bool unused_data[UE_ET_BLOCKS_MAX];    /* an unused block that does not read blank */
	struct etblk blk[UE_ET_BLOCKS_MAX];
	u32 writes;
	int err;
	char why[200];
	const char *refused;
	const char *result;
	u8 pats[UE_PAT_N];
	u32 npats, seed;
	char boot[40];
};

static void et_emit(const struct et *t, bool to_file)
{
	char *buf = malloc(16 * 1024);
	if (!buf) return;
	strbuf sb;
	sb_init(&sb, buf, 16 * 1024);
	omng_env_open(&sb, "unit_env_envtest", UE_VERSION, (s32)getpid());
	sb_puts(&sb, ",\"unit_env_envtest\":{\"version\":1,\"verb\":");
	omng_json_str(&sb, t->verb);
	sb_puts(&sb, ",\"mode\":");
	omng_json_str(&sb, t->test ? "test" : "rebuild");
	sb_puts(&sb, ",\"patterns\":[");
	for (u32 i = 0; i < t->npats; i++) {
		if (i) sb_putc(&sb, ',');
		omng_json_str(&sb, ue_pat_name(t->pats[i]));
	}
	sb_puts(&sb, "],\"gate\":{\"state\":");
	omng_json_str(&sb, ue_gate_state_name(t->gate.state));
	sb_puts(&sb, ",\"ok\":");
	omng_json_bool(&sb, !t->gate_refused);
	sb_puts(&sb, ",\"refused\":");
	jstr_or_null(&sb, t->gate_refused);
	sb_printf(&sb, "},\"device\":{\"blocks\":%u,\"block_size\":%u,\"booted\":", t->g.nblocks, t->g.es);
	jint_or_null(&sb, t->sel);
	sb_puts(&sb, ",\"copies\":[");
	for (int c = 0; c < 2; c++) {
		if (c) sb_putc(&sb, ',');
		sb_printf(&sb, "{\"copy\":%d,\"block\":%u,\"valid\":", c, t->g.es ? (u32)(t->g.off[c] / t->g.es) : 0);
		omng_json_bool(&sb, t->valid[c]);
		sb_printf(&sb, ",\"flag\":%u}", t->flag[c]);
	}
	sb_printf(&sb, "]},\"rebuild\":{\"vars\":%u,\"used\":%u,\"residue\":%u,\"refused\":", t->rb.vars, t->rb.used, t->rb.residue);
	jstr_or_null(&sb, t->rb.refused);
	sb_puts(&sb, "},\"blocks\":[");
	for (u32 b = 0; b < t->g.nblocks; b++) {
		const struct etblk *k = &t->blk[b];
		if (b) sb_putc(&sb, ',');
		sb_printf(&sb, "{\"block\":%u,\"role\":", b);
		omng_json_str(&sb, ue_et_role_name(t->g.role[b]));
		sb_puts(&sb, ",\"holds_data\":");
		omng_json_bool(&sb, t->unused_data[b]);
		sb_puts(&sb, ",\"result\":");
		omng_json_str(&sb, k->result ? k->result : "pending");
		sb_printf(&sb, ",\"patterns\":%u,\"erase_ms\":%u,\"program_ms\":%u,\"slow\":", k->patterns, k->erase_ms, k->program_ms);
		omng_json_bool(&sb, k->slow);
		sb_puts(&sb, ",\"why\":");
		jstr_or_null(&sb, k->why);
		sb_putc(&sb, '}');
	}
	sb_printf(&sb, "],\"env_write\":{\"writes\":%u,\"error\":", t->writes);
	if (t->err) sb_printf(&sb, "%d", t->err);
	else sb_puts(&sb, "null");
	sb_puts(&sb, ",\"why\":");
	jstr_or_null(&sb, t->why[0] ? t->why : NULL);
	sb_puts(&sb, "},\"refused\":");
	jstr_or_null(&sb, t->refused);
	sb_puts(&sb, ",\"result\":");
	omng_json_str(&sb, t->result);
	sb_putc(&sb, '}');
	omng_env_close(&sb, 0, (u32)(mono_ms() / 1000u));
	if (sb_ok(&sb)) {
		if (to_file) {
			mkdir("/var/run/omci-ng", 0755);
			io_replace_file(UE_ET_REPORT, buf, sb.len, 0644);
		}
		if (g_json && !to_file) io_write_all(1, buf, sb.len);
	}
	free(buf);
}

static void et_human(const struct et *t)
{
	if (g_json) return;
	say("boot loader settings %s: %s", t->test ? "test" : "rebuild", t->result);
	if (t->refused) say("refused: %s", t->refused);
	say("calibration backup check: %s%s%s", ue_gate_state_name(t->gate.state), t->gate_refused ? " — " : "",
	    t->gate_refused ? t->gate_refused : "");
	say("copies: 0 %s, 1 %s; the boot loader starts from copy %d", t->valid[0] ? "valid" : "invalid", t->valid[1] ? "valid" : "invalid",
	    t->sel);
	if (str_eq(t->result, "planned"))
		say("the rewrite keeps all %u settings as they are and clears %u stale bytes left behind them", t->rb.vars, t->rb.residue);
	else if (str_eq(t->result, "done"))
		say("both copies rewritten: all %u settings kept as they were", t->rb.vars);
	for (u32 b = 0; b < t->g.nblocks; b++)
		if (t->blk[b].result && !str_eq(t->blk[b].result, "pending"))
			say("block %u (%s): %s%s%s", b, ue_et_role_name(t->g.role[b]), t->blk[b].result, t->blk[b].why ? " — " : "",
			    t->blk[b].why ? t->blk[b].why : "");
	if (t->err) say("not done: %s", t->why);
}

/* the copies as the media holds them NOW, read through d (the env lock held): validity, flags, and the copy BOTH readers boot */
static int et_readers(struct et *t, u8 *im0, u8 *im1)
{
	u8 *im[2] = { im0, im1 };
	for (int c = 0; c < 2; c++) {
		if (dev_read(&t->d, (u32)t->g.off[c], im[c], t->g.envsize)) return -EIO;
		u32 stored = (u32)im[c][0] << 24 | (u32)im[c][1] << 16 | (u32)im[c][2] << 8 | im[c][3];
		t->valid[c] = crc32_ieee(0, im[c] + 5, t->g.envsize - 5) == stored;
		t->flag[c] = im[c][4];
	}
	int a = uenv_select(im0, im1, t->g.envsize, t->redundant_bool ? UENV_FLAG_BOOLEAN : UENV_FLAG_INCREMENTAL, NULL);
	if (a >= 0 && t->redundant_bool && uenv_select_uboot(im0, im1, t->g.envsize) != a) a = -1;
	t->sel = a < 0 ? -1 : a;
	return 0;
}

static u32 g_et_ops;                   /* erase / program operations of this run (the cut build's step counter) */

/* the cut build: is the NEXT step the cut, and a partial one? (then that operation is left half done, and the step is counted) */
static bool cut_half_next(void)
{
#ifdef UE_TEST_HOOKS
	if (g_cut_partial && g_cut_at && g_steps + 1 == g_cut_at) {
		g_steps++;
		return true;
	}
#endif
	return false;
}

/* one block: erase and read back blank; per pattern program, read back, every OTHER block unchanged; erase again (blank) —
 * THE BLOCK RULE re-checked from the media before every erase and program. 0 ok; -EPERM the rule refused; -EIO a fault (why) */
static int et_block(struct et *t, u32 b, u8 *im0, u8 *im1)
{
	struct etblk *k = &t->blk[b];
	u32 es = t->g.es, off = b * es;
	u8 *pat = malloc(es), *rb = malloc(es);
	u8 (*hs)[32] = malloc(UE_ET_BLOCKS_MAX * 32);
	int r = 0;
	if (!pat || !rb || !hs) { r = -ENOMEM; goto out; }
	for (u32 o = 0; o < t->g.nblocks; o++) {              /* every other block as it is now */
		if (o == b) continue;
		if (dev_read(&t->d, o * es, rb, es)) { r = -EIO; k->why = "read_failed"; goto out; }
		struct sha256 c;
		sha256_init(&c);
		sha256_update(&c, rb, es);
		sha256_final(&c, hs[o]);
	}
	u32 env_sized = t->g.role[b] == UE_ET_UNUSED ? 0 : t->g.envsize;
	for (u32 step = 0; step <= t->npats; step++) {
		/* the rule, from the media */
		if (et_readers(t, im0, im1)) { r = -EIO; k->why = "read_failed"; goto out; }
		if (!ue_et_block_ok(&t->g, b, t->sel)) { r = -EPERM; k->why = "rule"; goto out; }
		g_et_ops++;
		bool half = cut_half_next();
		if (!half) cut("et_erase");
		u64 t0 = mono_ms();
		r = dev_erase(&t->d, off, half);
		u32 ms = (u32)(mono_ms() - t0);
		if (ms > k->erase_ms) k->erase_ms = ms;
		if (ms > UE_ET_SLOW_MS) k->slow = true;
		if (r) { k->why = "erase_failed"; goto out; }
		if (dev_read(&t->d, off, rb, es)) { r = -EIO; k->why = "read_failed"; goto out; }
		for (u32 i = 0; i < es; i++)
			if (rb[i] != 0xff) { r = -EIO; k->why = "erase_incomplete"; goto out; }
		if (step == t->npats) break;                    /* the last erase: the block is left blank */
		ue_pattern(pat, es, t->pats[step], off, t->seed, env_sized);
		if (et_readers(t, im0, im1)) { r = -EIO; k->why = "read_failed"; goto out; }
		if (!ue_et_block_ok(&t->g, b, t->sel)) { r = -EPERM; k->why = "rule"; goto out; }
		g_et_ops++;
		half = cut_half_next();
		if (!half) cut("et_program");
		t0 = mono_ms();
		r = dev_program(&t->d, off, pat, es, half);
		ms = (u32)(mono_ms() - t0);
		if (ms > k->program_ms) k->program_ms = ms;
		if (r) { k->why = "program_failed"; goto out; }
		if (dev_read(&t->d, off, rb, es)) { r = -EIO; k->why = "read_failed"; goto out; }
		if (memcmp(rb, pat, es)) { r = -EIO; k->why = "pattern_mismatch"; goto out; }
#ifdef UE_TEST_HOOKS
		/* $UE_ET_DECAY: the copy every reader boots loses a byte while the other copy's block is tested (the hashes taken before
		 * are refreshed, so only THE BLOCK RULE — re-read from the media before the next operation — can stop the run) */
		if (env_sized && step == 0 && getenv("UE_ET_DECAY")) {
			u32 oo = (u32)t->g.off[t->g.role[b] == UE_ET_COPY0 ? 1 : 0] + 100;
			u8 z = 0;
			io_pwrite_all(t->d.fd, &z, 1, oo);
			for (u32 o = 0; o < t->g.nblocks; o++) {
				if (o == b || dev_read(&t->d, o * es, rb, es)) continue;
				struct sha256 c;
				sha256_init(&c);
				sha256_update(&c, rb, es);
				sha256_final(&c, hs[o]);
			}
		}
#endif
		for (u32 o = 0; o < t->g.nblocks; o++) {         /* the write landed here and nowhere else */
			if (o == b) continue;
			u8 h[32];
			struct sha256 c;
			if (dev_read(&t->d, o * es, rb, es)) { r = -EIO; k->why = "read_failed"; goto out; }
			sha256_init(&c);
			sha256_update(&c, rb, es);
			sha256_final(&c, h);
			if (memcmp(h, hs[o], 32)) { r = -EIO; k->why = "other_block_changed"; goto out; }
		}
		k->patterns++;
	}
out:
	free(pat);
	free(rb);
	free(hs);
	return r;
}

static int et_lock(void)
{
	mkdir("/var/lock", 0755);
	int fd = open(UE_ENV_LOCK, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
	if (fd < 0) return -errno;
	u32 ms = UE_ET_LOCK_MS;
#ifdef UE_TEST_HOOKS
	if (getenv("UE_ET_LOCK_MS")) ms = (u32)strtoul(getenv("UE_ET_LOCK_MS"), NULL, 10);
#endif
	int r = io_flock_timeout(fd, LOCK_EX, ms);
	if (r) { close(fd); return r; }
	return fd;
}

static void et_unlock(int fd)
{
	if (fd < 0) return;
	flock(fd, LOCK_UN);
	close(fd);
}

/* open the env WITHOUT uenv's own lock (the step holds it): x->e = the media now */
static int et_env_open(bool writer)
{
	return omng_uenv_open(&g_x, NULL, NULL, uenv_flags() | UENV_NO_LOCK, writer, OMNG_UENV_RT_LOCK, "unit_env");
}

/* ONE copy: (if t is the booted copy, the rebuilt area first goes into the other one) the test of t's block, then the rebuilt area
 * into t. Holds the env lock throughout. 0, or -errno with t->why */
static int et_copy(struct et *t, int c, u8 *im0, u8 *im1, u8 *area)
{
	int lk = et_lock();
	if (lk < 0) { snprintf(t->why, sizeof t->why, "the boot loader settings are locked by another program"); return lk; }
	int r = 0;
	for (int pass = 0; pass < 2; pass++) {
		r = et_env_open(true);
		if (r) { snprintf(t->why, sizeof t->why, "the boot loader settings cannot be read"); goto out; }
		for (u32 i = 0; i < g_x.e.cfg.ndev; i++) {        /* the MTD guard on each env device, as every env writer of omng */
			const struct uenv_dev *d = &g_x.e.cfg.dev[i];
			if (omng_mtd_guard_dev(d->path, d->is_chr, UNIT_ENV_MTD_WRITE, false, NULL) != OMNG_MTD_OK) {
				r = -EPERM;
				snprintf(t->why, sizeof t->why, "the boot loader settings on %s may not be written by this program", d->path);
				goto out;
			}
		}
		char w[200];
		if (omng_uenv_safety(&g_x, w, sizeof w) != OMNG_ENVSAFE_OK) {
			r = -EPROTO;
			snprintf(t->why, sizeof t->why, "%s", w);
			goto out;
		}
		if (et_readers(t, im0, im1)) { r = -EIO; snprintf(t->why, sizeof t->why, "the copies cannot be read"); goto out; }
		if (t->sel < 0) { r = -EPROTO; snprintf(t->why, sizeof t->why, "the two copies do not agree"); goto out; }
		u32 hdr = 5;
		const u8 *booted = g_x.e.img[t->sel] + hdr;
		u32 dl = g_x.e.envsize - hdr;
		/* the gate, under the lock, against the env as it is now */
		struct ue_gate gg;
		gate_load(&gg);
		const char *gv = ue_gate_check(&gg, t->boot, uenv_get(booted, dl, "goi_config"));
		if (gv) { r = -EPERM; t->gate_refused = gv; snprintf(t->why, sizeof t->why, "%s", gv); goto out; }
		if (ue_rebuild_area(booted, dl, area, dl, &t->rb) || !ue_rebuild_check(booted, dl, area, dl)) {
			r = -EPROTO;
			snprintf(t->why, sizeof t->why, "the settings cannot be rebuilt: %s", t->rb.refused ? t->rb.refused : "check");
			goto out;
		}
		if (pass == 0 && t->sel == c) {
			/* a writer between two steps made c the booted copy: the rebuilt area into the other one first, so c is not */
			bool wr = false;
			cut("et_env_first");
			r = omng_uenv_setimage(&g_x, area, dl, true, &wr, w, sizeof w);
			t->writes += wr;
			if (r) { snprintf(t->why, sizeof t->why, "%s", r == -EPROTO ? w : "the write failed"); goto out; }
			omng_uenv_unlock(&g_x);
			continue;
		}
		break;
	}
	if (t->sel != !c) { r = -EPROTO; snprintf(t->why, sizeof t->why, "copy %d is still the one the boot loader uses", c); goto out; }
	omng_uenv_unlock(&g_x);                               /* the images stay mapped; the lock is the step's (lk) */
	u32 b = (u32)(t->g.off[c] / t->g.es);
	if (t->test) {
		t->blk[b].result = "running";
		et_emit(t, true);
		r = et_block(t, b, im0, im1);
		t->blk[b].result = r ? "failed" : "ok";
		if (r) {
			/* the copy's block failed: NOTHING more is written to it — the settings are never moved onto a block that failed
			 * (a write could even read back right and make it the copy every reader boots). The other copy stays the one both
			 * readers boot (re-checked below); the run stops, so the other copy is never touched either. Every later env write
			 * goes to this block (uenv writes the copy not booted) and is refused by its own read-back: the settings can no
			 * longer be changed safely — the report says so. */
			if (r == -EPERM) snprintf(t->why, sizeof t->why, "copy %d's block may not be written now", c);
			else snprintf(t->why, sizeof t->why, "copy %d's block failed the test (%s); the module keeps starting from the other "
				      "copy, and the boot loader settings cannot be changed safely any more", c,
				      t->blk[b].why ? t->blk[b].why : "failed");
			u8 *i0 = im0, *i1 = im1;
			if (!et_readers(t, i0, i1) && t->sel != !c) snprintf(t->why, sizeof t->why, "copy %d's block failed the test and the "
									      "copies no longer agree", c);
			goto out;
		}
	}
	r = et_env_open(true);
	if (r) { snprintf(t->why, sizeof t->why, "the boot loader settings cannot be read"); goto out; }
	{
		char w[200];
		bool wr = false;
		u32 dl = g_x.e.envsize - 5;
		if (et_readers(t, im0, im1) || t->sel != !c || g_x.e.current != !c) {
			r = -EPROTO;
			snprintf(t->why, sizeof t->why, "the copies changed during the step");
			goto out;
		}
		/* the area again from the booted copy (it is the same bytes: the lock was held) */
		const u8 *booted = g_x.e.img[!c] + 5;
		if (ue_rebuild_area(booted, dl, area, dl, &t->rb) || !ue_rebuild_check(booted, dl, area, dl)) {
			r = -EPROTO;
			snprintf(t->why, sizeof t->why, "the settings cannot be rebuilt");
			goto out;
		}
		if (!t->test) t->blk[b].result = "running";
		cut("et_env");
		r = omng_uenv_setimage(&g_x, area, dl, true, &wr, w, sizeof w);
		t->writes += wr;
		if (r) {
			snprintf(t->why, sizeof t->why, "%s", r == -EPROTO ? w : "the write failed (the other copy is in use)");
			t->blk[b].result = "failed", t->blk[b].why = "write_failed";
			goto out;
		}
		/* read back from the media: both readers boot c, and it holds exactly the rebuilt area */
		if (et_readers(t, im0, im1) || t->sel != c || memcmp((c ? im1 : im0) + 5, area, dl)) {
			r = -EIO;
			snprintf(t->why, sizeof t->why, "the read-back of copy %d differs", c);
			t->blk[b].result = "failed", t->blk[b].why = "readback";
			goto out;
		}
		cut("et_env_done");
		if (!t->test) t->blk[b].result = "ok";
	}
out:
	omng_uenv_release(&g_x);
	et_unlock(lk);
	return r;
}

/* the facts and refusals (plan and go): 0, or 1 with t->refused */
static int et_prepare(struct et *t)
{
	t->sel = -1;
	t->result = "planned";
	boot_id(t->boot, sizeof t->boot);
	gate_load(&t->gate);
	int r = omng_uenv_open(&g_x, NULL, NULL, uenv_flags(), false, OMNG_UENV_RT_LOCK, "unit_env");
	if (r) { t->refused = "env_unreadable"; return 1; }
	const struct uenv *e = &g_x.e;
	char w[200];
	if (!e->redundant) { t->refused = "single_copy"; goto refuse; }
	const struct uenv_dev *a = &e->cfg.dev[0], *b2 = &e->cfg.dev[1];
	if (!str_eq(a->path, b2->path) || a->id_fmt != b2->id_fmt || a->id_rdev != b2->id_rdev || a->id_ino != b2->id_ino ||
	    a->id_dev != b2->id_dev) { t->refused = "geometry_devices"; goto refuse; }
	t->redundant_bool = e->scheme == UENV_FLAG_BOOLEAN;
	strlcpy(t->d.path, a->path, sizeof t->d.path);
	t->d.chr = a->is_chr;
	if (omng_uenv_safety(&g_x, w, sizeof w) != OMNG_ENVSAFE_OK) { t->refused = "env_unsafe"; strlcpy(t->why, w, sizeof t->why); goto refuse; }
	omng_uenv_release(&g_x);
	/* the device: its size and erase size */
	t->d.fd = open(t->d.path, O_RDONLY | O_CLOEXEC);
	if (t->d.fd < 0) { t->refused = "device_unreadable"; return 1; }
	struct stat st;
	if (fstat(t->d.fd, &st)) { t->refused = "device_unreadable"; return 1; }
	if (t->d.chr) {
		struct mtdio_info mi;
		if (ioctl(t->d.fd, MTDIO_GETINFO, &mi)) { t->refused = "device_unreadable"; return 1; }
		t->d.size = mi.size, t->d.es = mi.erasesize;
	} else {
		t->d.size = (u32)st.st_size, t->d.es = a->erasesize ? a->erasesize : 0x10000;
	}
	if (ue_et_geometry(&t->g, t->d.size, t->d.es, a->envsize, (u64)a->offset, (u64)b2->offset)) { t->refused = t->g.refused; return 1; }
	u8 *im0 = malloc(t->g.envsize), *im1 = malloc(t->g.envsize), *area = malloc(t->g.envsize), *blk = malloc(t->g.es);
	int rc = 0;
	if (!im0 || !im1 || !area || !blk) { t->refused = "no_memory"; rc = 1; goto done; }
	if (et_readers(t, im0, im1)) { t->refused = "device_unreadable"; rc = 1; goto done; }
	if (t->sel < 0) { t->refused = "copies_disagree"; rc = 1; goto done; }
	const u8 *booted = (t->sel ? im1 : im0) + 5;
	u32 dl = t->g.envsize - 5;
	if (ue_rebuild_area(booted, dl, area, dl, &t->rb)) { t->refused = t->rb.refused; rc = 1; goto done; }
	t->gate_refused = ue_gate_check(&t->gate, t->boot, uenv_get(booted, dl, "goi_config"));
	for (u32 b2i = 0; b2i < t->g.nblocks; b2i++) {
		t->blk[b2i].result = "pending";
		if (t->g.role[b2i] != UE_ET_UNUSED) continue;
		if (!t->test) t->blk[b2i].result = "skipped";
		if (dev_read(&t->d, b2i * t->g.es, blk, t->g.es)) { t->refused = "device_unreadable"; rc = 1; goto done; }
		for (u32 i = 0; i < t->g.es; i++)
			if (blk[i] != 0xff) { t->unused_data[b2i] = true; break; }
	}
	if (t->go && t->gate_refused) { t->refused = t->gate_refused; rc = 1; }
done:
	free(im0);
	free(im1);
	free(area);
	free(blk);
	return rc;
refuse:
	omng_uenv_release(&g_x);
	return 1;
}

static int et_run(struct et *t)
{
	/* the device for writing: the MTD guard by name (only /usr/sbin/omng, only the mtd /proc/mtd names "uboot_env") */
	close(t->d.fd);
	t->d.fd = open(t->d.path, O_RDWR | O_CLOEXEC);
	if (t->d.fd < 0 || omng_mtd_guard_named(t->d.path, t->d.chr, UNIT_ENV_MTD_WRITE, false, NULL, "uboot_env") != OMNG_MTD_OK) {
		t->err = -EPERM;
		snprintf(t->why, sizeof t->why, "the boot loader settings on %s may not be written by this program", t->d.path);
		t->result = "failed";
		return 1;
	}
	u8 *im0 = malloc(t->g.envsize), *im1 = malloc(t->g.envsize), *area = malloc(t->g.envsize);
	int rc = 1;
	if (!im0 || !im1 || !area) { t->result = "failed"; goto out; }
	t->result = "running";
	et_emit(t, true);
	/* 1. the unused blocks */
	for (u32 b = 0; t->test && b < t->g.nblocks; b++) {
		if (t->g.role[b] != UE_ET_UNUSED) continue;
		int lk = et_lock();
		if (lk < 0) { t->err = lk; snprintf(t->why, sizeof t->why, "the boot loader settings are locked by another program"); goto fail; }
		t->blk[b].result = "running";
		et_emit(t, true);
		int r = et_block(t, b, im0, im1);
		et_unlock(lk);
		t->blk[b].result = r ? "failed" : "ok";
		if (r) {
			t->err = r;
			snprintf(t->why, sizeof t->why, "block %u %s; the two copies were not touched", b, t->blk[b].why ? t->blk[b].why : "failed");
			goto fail;
		}
		et_emit(t, true);
	}
	/* 2. the copies: the one not booted first, then the other */
	int first = !t->sel;
	for (int i = 0; i < 2; i++) {
		int c = i ? !first : first;
#ifdef UE_TEST_HOOKS
		/* $UE_ET_WRITER: another env writer between the two copy steps (one variable set through the normal writer path, which
		 * writes the copy not booted — the one the next step tests): the run must keep its change and still test that copy */
		if (i == 1 && getenv("UE_ET_WRITER")) {
			static const char *wn[1] = { "zz_concurrent" }, *wv[1] = { "1" };
			if (str_eq(getenv("UE_ET_WRITER"), "goi"))       /* an import of another calibration meanwhile */
				wn[0] = "goi_config", wv[0] = "begin-base64 644 goi_config@Y2hhbmdlZA==@====@";
			bool wr = false;
			char w[200];
			if (!omng_uenv_open(&g_x, NULL, NULL, uenv_flags(), true, OMNG_UENV_RT_LOCK, "test")) {
				omng_uenv_setvars(&g_x, wn, wv, 1, &wr, w, sizeof w);
				omng_uenv_release(&g_x);
			}
		}
#endif
		int r = et_copy(t, c, im0, im1, area);
		et_emit(t, true);
		if (r) { t->err = r; goto fail; }
	}
	t->result = "done";
	rc = 0;
	slog(LOG_NOTICE, "The boot loader settings were %s: both copies rewritten, %u settings kept as they were.",
	     t->test ? "tested block by block" : "rebuilt", t->rb.vars);
	goto out;
fail:
	t->result = "failed";
	slog(LOG_WARNING, "The boot loader settings %s did not complete: %s. The module starts from the copy that is valid.",
	     t->test ? "test" : "rebuild", t->why);
out:
	et_emit(t, true);
	free(im0);
	free(im1);
	free(area);
	return rc;
}

/* envtest / rebuild --plan | --go [--full] [--detach] */
static int do_envtest(bool test, bool go, bool full, bool detach)
{
	static struct et t;
	memset(&t, 0, sizeof t);
	t.d.fd = -1;
	t.test = test, t.go = go, t.full = full;
	t.verb = go ? "go" : "plan";
	if (test) {
		t.pats[t.npats++] = UE_PAT_00;
		if (full) t.pats[t.npats++] = UE_PAT_55, t.pats[t.npats++] = UE_PAT_AA, t.pats[t.npats++] = UE_PAT_ADDR,
			  t.pats[t.npats++] = UE_PAT_PRNG;
	}
	if (io_random(&t.seed, sizeof t.seed)) t.seed = (u32)mono_ms();
	int runfd = -1;
	if (go) {
		mkdir("/var/lock", 0755);
		runfd = open(UE_RUN_LOCK, O_WRONLY | O_CREAT | O_CLOEXEC, 0600);
		if (runfd < 0 || io_flock_timeout(runfd, LOCK_EX, 0)) {
			t.refused = "busy";
			t.result = "refused";
			et_emit(&t, false);
			et_human(&t);
			return 1;
		}
	}
	int rc = et_prepare(&t);
	if (rc) {
		t.result = "refused";
		et_emit(&t, false);
		et_human(&t);
		if (t.d.fd >= 0) close(t.d.fd);
		if (runfd >= 0) close(runfd);
		return 1;
	}
	if (!go) {
		et_emit(&t, false);
		et_human(&t);
		if (t.d.fd >= 0) close(t.d.fd);
		return 0;
	}
	if (detach) {
		t.result = "started";
		et_emit(&t, true);
		int pid = fork();
		if (pid == 0) {
			int gp = fork();
			if (gp) _exit(gp < 0 ? 1 : 0);                    /* the run belongs to init; no run: the parent says so */
			setsid();
			int nul = open("/dev/null", O_RDWR | O_CLOEXEC);
			if (nul >= 0) { dup2(nul, 0); dup2(nul, 1); dup2(nul, 2); if (nul > 2) close(nul); }
			g_json = false;
			g_quiet = true;
			rc = et_run(&t);
			_exit(rc);
		}
		int st = pid > 0 ? proc_wait(pid, 10000) : -1;
		close(runfd);                                            /* the run lock stays with the detached process */
		close(t.d.fd);
		bool started = st >= 0 && WIFEXITED(st) && WEXITSTATUS(st) == 0;
		if (!started) {
			t.result = "failed";
			snprintf(t.why, sizeof t.why, "the background run could not be started");
			if (pid < 0 || st >= 0) et_emit(&t, true);       /* no run (a wait that timed out: a run may exist and writes it) */
		}
		et_emit(&t, false);
		et_human(&t);
		if (!started && !g_json) say("not done: %s", t.why);
		return started ? 0 : 1;
	}
	rc = et_run(&t);
	et_emit(&t, false);
	et_human(&t);
	close(t.d.fd);
	close(runfd);
	return rc;
}

int main(int argc, char **argv, char **envp)
{
	(void)envp;
	if (argc < 2) return bad("a command is needed", NULL);
	if (str_eq(argv[1], "--help") || str_eq(argv[1], "-h") || str_eq(argv[1], "help")) {
		usage_fd(1);
		return 0;
	}
	/* `omng unit_env version`: the probe platform.sh's platform_restore_backup runs before it hands a restore over (an omng
	 * without this applet answers 127) */
	if (argc == 2 && str_eq(argv[1], "version")) {
		dprintf(1, UE_VERSION "\n");
		return 0;
	}
	const char *verb = argv[1], *archive = NULL;
	if (str_eq(verb, "envtest") || str_eq(verb, "rebuild")) {
		/* envtest --plan|--go [--full] [--detach] [--json] · rebuild --plan|--go [--detach] [--json] */
		slog_open("unit_env", SLOG_PID, LOG_DAEMON);
		bool test = str_eq(verb, "envtest");
		int mode = 0;                     /* 1 plan 2 go */
		bool full = false, detach = false;
		for (int i = 2; i < argc; i++) {
			const char *a = argv[i];
			if (str_eq(a, "--plan") || str_eq(a, "--go")) {
				if (mode) return bad("give --plan or --go, not both; also given", a);
				mode = str_eq(a, "--plan") ? 1 : 2;
			} else if (str_eq(a, "--full") && test) full = true;
			else if (str_eq(a, "--detach")) detach = true;
			else if (str_eq(a, "--json")) g_json = true;
			else return bad("unknown argument", a);
		}
		if (!mode) return bad("give --plan or --go", NULL);
		if (mode == 1 && detach) return bad("--detach goes with --go, not", "--plan");
#ifdef UE_TEST_HOOKS
		const char *ca = getenv("UE_CUT_AT");
		g_cut_at = ca ? (u32)strtoul(ca, NULL, 10) : 0;
		g_cut_partial = getenv("UE_CUT_PARTIAL") != NULL;
		omng_unitsnap_install_hook();
#endif
		return do_envtest(test, mode == 2, full, detach);
	}
	if (str_eq(verb, "calgate")) {
		/* calgate download [--out FILE] [--json] · verify FILE|- [--json] · status [--json] · clear [--json] */
		slog_open("unit_env", SLOG_PID, LOG_DAEMON);
		if (argc < 3) return bad("calgate needs download, verify, status or clear", NULL);
		const char *sub = argv[2], *arg = NULL, *out = NULL;
		int i = 3;
		if (str_eq(sub, "verify")) {
			if (argc < 4 || !argv[3][0]) return bad("calgate verify needs a FILE (or - for standard input)", NULL);
			arg = argv[3];
			i = 4;
		} else if (!str_eq(sub, "download") && !str_eq(sub, "status") && !str_eq(sub, "clear"))
			return bad("calgate takes download, verify, status or clear, not", sub);
		for (; i < argc; i++) {
			if (str_eq(argv[i], "--json")) g_json = true;
			else if (str_eq(argv[i], "--out") && str_eq(sub, "download") && i + 1 < argc && argv[i + 1][0]) out = argv[++i];
			else return bad("unknown argument", argv[i]);
		}
		/* the value itself goes to standard output only without --out, and then nothing else does */
		if (str_eq(sub, "download") && !out && g_json) return bad("calgate download --json needs --out FILE", NULL);
#ifdef UE_TEST_HOOKS
		omng_unitsnap_install_hook();
#endif
		return do_calgate(sub, arg, out);
	}
	if (str_eq(verb, "reset")) {
		slog_open("unit_env", SLOG_PID, LOG_DAEMON);
		/* reset --plan | --go | --cancel | --preinit (the preinit hook), [--other-slot] [--reboot] [--json] */
		int mode = 0;                     /* 1 plan 2 go 3 cancel 4 preinit */
		bool other = UE_RESET_OTHER_SLOT_DEFAULT, reboot = false;
		for (int i = 2; i < argc; i++) {
			const char *a = argv[i];
			int m = str_eq(a, "--plan") ? 1 : str_eq(a, "--go") ? 2 : str_eq(a, "--cancel") ? 3 : str_eq(a, "--preinit") ? 4 : 0;
			if (m) {
				if (mode) return bad("give one of --plan --go --cancel; also given", a);
				mode = m;
			} else if (str_eq(a, "--other-slot")) other = true;
			else if (str_eq(a, "--reboot")) reboot = true;
			else if (str_eq(a, "--json")) g_json = true;
			else return bad("unknown argument", a);
		}
		if (!mode) return bad("reset needs --plan, --go or --cancel", NULL);
		if (((mode == 3 || mode == 4) && (other || reboot)) || (mode == 1 && reboot) || (mode == 4 && g_json))
			return bad("these options do not go together here (see the usage)", NULL);
#ifdef UE_TEST_HOOKS
		const char *ca = getenv("UE_CUT_AT");
		g_cut_at = ca ? (u32)strtoul(ca, NULL, 10) : 0;
		g_cut_partial = getenv("UE_CUT_PARTIAL") != NULL;
		omng_unitsnap_install_hook();
#endif
		return mode == 4 ? do_reset_preinit() : mode == 3 ? do_reset_cancel() : do_reset(mode == 2, other, reboot);
	}
	for (int i = 2; i < argc; i++) {
		const char *a = argv[i];
		if (str_eq(a, "--archive") && i + 1 < argc && argv[i + 1][0]) archive = argv[++i];
		else if (str_eq(a, "--json")) g_json = true;
		else if (str_eq(a, "--quiet")) g_quiet = true;
		else return bad("unknown argument", a);
	}
	slog_open("unit_env", SLOG_PID, LOG_DAEMON);
#ifdef UE_TEST_HOOKS
	const char *ca = getenv("UE_CUT_AT");
	g_cut_at = ca ? (u32)strtoul(ca, NULL, 10) : 0;
	g_cut_partial = getenv("UE_CUT_PARTIAL") != NULL;
	omng_unitsnap_install_hook();                     /* what /usr/sbin/omng's main does for every applet */
#endif
	if (str_eq(verb, "snapshot"))
		return archive || g_json ? bad("snapshot takes only --quiet", NULL) : do_snapshot();
	if (str_eq(verb, "plan")) {
		if (g_quiet) return bad("plan takes no", "--quiet");
		return archive ? do_restore(archive, true) : do_inventory();
	}
	if (str_eq(verb, "restore"))
		return archive && !g_quiet ? do_restore(archive, false) : bad("restore needs --archive FILE (and no --quiet)", NULL);
	return bad(verb[0] == '-' ? "a command first, not" : "unknown command", verb);
}
