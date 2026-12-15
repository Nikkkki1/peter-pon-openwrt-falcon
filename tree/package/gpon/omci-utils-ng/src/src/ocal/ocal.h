/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OCAL_H
#define OCAL_H

#include "base/base.h"
#include "str/str.h"
#include "slog/slog.h"
#include <stdio.h>
#include <stdarg.h>

void oc_err(strbuf *out, int err);              /* "errorcode=%d " */
void oc_u(strbuf *out, const char *name, u32 v); /* "name=%u " */
void oc_d(strbuf *out, const char *name, s32 v); /* "name=%d " */
void oc_end(strbuf *out);                       /* "\n" */

int oc_iocmd(int fd, u32 req, void *data, u32 len);

enum { OC_MSG = 0, OC_WRN = 1, OC_ERR = 2 };
/* helpers shared by ocal_cli.c / ocal_cal.c / ocal_table.c, each with the vendor's own error prints */
int oc_cfg_get(const char *name, char *oname, u32 ocap, char *oval, u32 vcap);
int oc_cfg_value_get(const char *name, const char *fmt, void *out);
int oc_bert_enable(int fd);
int oc_bert_disable(int fd);
extern int oc_dbg_lvl;
u32 oc_fixuns(double x);
void oc_dbg(int lvl, const char *fmt, ...) __attribute__((format(printf, 2, 3)));

#define OG_NB 67
#define OG_DEFAULTS "/etc/config/goi_defaults"
#define OG_CONFIG   "/etc/config/goi_config"
struct og_ent { char *key, *val; struct og_ent *next; };
struct og_tab { struct og_ent *b[OG_NB]; };
void og_err(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void og_out(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int og_parse(const char *path, struct og_tab *t, bool ordered);
int og_load(struct og_tab *t, int flag);
const char *og_get(const struct og_tab *t, const char *key);
void og_free(struct og_tab *t);
char *og_load_get(const char *key);
int og_sanitize(bool *calibrated, int *ver_n, u32 ver[3]);
/* uClibc printf's "%.3f" (ocal_table.c): an exact tie rounds away from zero */
void oc_f3(char *b, u32 cap, double v);

/* ---- cli_sscanf (ocal_sscanf.c): lib_cli's non-standard sscanf. Specifiers %b (8) %h (16) %l/%ll
 * (32/64) size prefixes; %d/%i/%u base 0, %x base 16; %f float; %Ns / %s string; %N[array] arrays. Returns the
 * number of fields scanned (like lib_cli). ---- */
int oc_sscanf(const char *buf, const char *fmt, ...);
/* true iff p_cmd begins with a help token ("-h","--help","/h","-?") standalone (lib_cli cmd_check_help). */
bool oc_is_help(const char *p_cmd);

/* ---- a verb: short form, long form, handler, usage string (printed on -h and on a parse reject). ---- */
typedef int (*oc_fn)(int fd, const char *args, strbuf *out);
struct oc_verb { const char *sh, *lo; oc_fn fn; const char *usage; };

/* help-check shared by every handler: if args is a help token, emit `usage` and return true (handler returns 0). */
bool oc_help(const char *args, const char *usage, strbuf *out);

int h_css(int fd, const char *a, strbuf *out);

/* ---- the %f verbs (ocal_cal.c: C double + libc %f + libm). Declared here, defined there. ocf_f appends one
 * "name=%f " field. The handlers below have the oc_fn signature and are wired into OC_VERBS. ---- */
void ocf_f(strbuf *out, const char *name, double v);
int h_racg(int fd, const char *a, strbuf *o);
int h_acg(int fd, const char *a, strbuf *o);
int h_alg(int fd, const char *a, strbuf *o);
int h_aisg(int fd, const char *a, strbuf *o);
int h_grg(int fd, const char *a, strbuf *o);
int h_lcg(int fd, const char *a, strbuf *o);
int h_clkg(int fd, const char *a, strbuf *o);
int h_cs(int fd, const char *a, strbuf *o);
int h_mof(int fd, const char *a, strbuf *o);
int h_mgf(int fd, const char *a, strbuf *o);
int h_tlg(int fd, const char *a, strbuf *o);
int h_cfrg(int fd, const char *a, strbuf *o);
int h_lcs(int fd, const char *a, strbuf *o);
int h_adg(int fd, const char *a, strbuf *o);
int h_abg(int fd, const char *a, strbuf *o);
int h_lg(int fd, const char *a, strbuf *o);
int h_ltg(int fd, const char *a, strbuf *o);
int h_mcg(int fd, const char *a, strbuf *o);
int h_trg(int fd, const char *a, strbuf *o);

int h_lts(int fd, const char *a, strbuf *o);
int h_vts(int fd, const char *a, strbuf *o);
int h_lti(int fd, const char *a, strbuf *o);
int h_vti(int fd, const char *a, strbuf *o);
int h_ltei(int fd, const char *a, strbuf *o);
int h_ltew(int fd, const char *a, strbuf *o);
int h_vtew(int fd, const char *a, strbuf *o);
int h_lter(int fd, const char *a, strbuf *o);
int h_vter(int fd, const char *a, strbuf *o);
int h_lted(int fd, const char *a, strbuf *o);
int h_vted(int fd, const char *a, strbuf *o);
int h_ltr(int fd, const char *a, strbuf *o);
int h_vtr(int fd, const char *a, strbuf *o);
int h_ttr(int fd, const char *a, strbuf *o);
int h_ftr(int fd, const char *a, strbuf *o);
int h_ltw(int fd, const char *a, strbuf *o);
int h_vtw(int fd, const char *a, strbuf *o);
int h_ttw(int fd, const char *a, strbuf *o);
int h_ftw(int fd, const char *a, strbuf *o);

/* ---- the server (ocal_server.c): create /tmp/pipe + the 12 FIFOs, serve the three cmd pipes (one thread each),
 * dispatch each request line through oc_dispatch. Blocks (the vendor cli_dummy_if_start) until a client sends `quit`
 * (oc_server_quit: every pipe loop ends, then it returns 0); SIGTERM ends the process that hosts it. ---- */
int oc_server_run(int optic_fd, const char *name, int npipes);
void oc_server_quit(void);
/* the server as a module of omci_ngd (src/omci_ngd/ngd_mod.h): open /dev/optic0, serve. Returns 1 on a
 * failed open ("Can't open …" on its console), 0 after `quit` (the handle closed: where the vendor's process ended) */
int ocal_module_run(int ctl);
/* the console: C stdio, or the module's log lines in omci_ngd (slog_console_logs) */
void oc_vout(FILE *f, const char *fmt, va_list ap);
void oc_out(FILE *f, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
/* dispatch ONE request buffer (may hold several '\n'-separated command lines) to the ack string builder. */
void oc_dispatch(int fd, char *reqbuf, strbuf *out);

#endif
