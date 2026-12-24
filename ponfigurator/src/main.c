// SPDX-License-Identifier: GPL-2.0-only
/*
 * ponfigurator: the console face. Started with a verb it is a console tool; started with none (a double click) it serves its
 * pages on 127.0.0.1 and opens the browser. Both call the same engine (engine.h).
 */
#include "engine.h"
#include "bar.h"
#include "setup.h"
#include "install.h"
#include "tr.h"
#include "json/json.h"
#include "omng_status.h"
#include "about.h"
#include <stdlib.h>
#include <string.h>
#include <mbedtls/version.h>
#include <zlib.h>
#include <lzma.h>
#ifdef _WIN32
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#endif

static void usage(FILE *o)
{
	fprintf(o,
		"usage: " PONF_NAME " VERB ...   (with no verb: the pages, in the browser)\n"
		"\n"
		"  detect ADDRESS               what the module at ADDRESS (host, host:port or [v6]:port) is: board, flash, firmware,\n"
		"                               images, whether its identity values are set, and what this program can do. Only reads.\n"
		"  backup ADDRESS BACKUP_FOLDER every flash partition into BACKUP_FOLDER (new or empty), each verified by the md5 the\n"
		"                               module computes. Only reads the module. The backup folder holds the module's identity\n"
		"                               and laser calibration: keep it, and never share it.\n"
		"      --release RELEASE        a Nokia G-010S-A or a Zyxel PMG3000-D20B on its own layout: the backup the release's\n"
		"                               conversion makes and checks (required there)\n"
		"  install ADDRESS RELEASE      put the release (.7z, .zip or its unpacked folder) on the module: the upgrade of\n"
		"                               Peter-Pon, the unused-image install, or a board's conversion. The plan is shown, every\n"
		"                               write in order, and nothing is written before you confirm it once.\n"
		"      --backup BACKUP_FOLDER   the backup made first (required where the module's firmware is replaced)\n"
		"      --where other            on two images: the image that is not running (the default on another firmware)\n"
		"      --where inplace          Peter-Pon: the image that runs, settings kept (the default there)\n"
		"      --where both             both images: the installation, then the firmware's own copy into the other image\n"
		"      --start new|keep         with --where other: start the new image next (the default), or keep the one that ran\n"
		"      --no-carry               Peter-Pon, --where other: start the new image with its own defaults\n"
		"      --language CODE|none     the language of the module's pages (ru, zh-cn, pt, ms, tr, ar, it; none: English).\n"
		"                               Without it, the language the module is set to is put back\n"
		"      --dry-run                the plan only\n"
		"      --yes                    confirm the plan without asking\n"
		"  images ADDRESS               the module's firmware images: what each holds, which runs, which starts next. Only reads.\n"
		"  start ADDRESS IMAGE          Peter-Pon on two images: make IMAGE (image0 or image1, the one that does not run) start\n"
		"                               next, by the image switch; its plan is shown and confirmed once. The module is not\n"
		"                               restarted.\n"
		"      --yes                    confirm the plan without asking\n"
		"  language ADDRESS RELEASE CODE|none\n"
		"                               a module that runs this release of Peter-Pon: add a language to its pages and use it\n"
		"                               (none: English; nothing is removed)\n"
		"      --yes                    do it without asking\n"
		"  setup ADDRESS                Peter-Pon: its address, module password and GPON identity, checked by the module's own\n"
		"                               check before anything is stored, then applied and read back. Each value is asked for\n"
		"                               (Enter keeps it, '-' removes it).\n"
		"      --from FILE              the values from FILE instead (below)\n"
		"      --show                   show the identity values the module holds (else set / not set)\n"
		"  about                        what the program is, the libraries it is built with and their licences, and the links\n"
		"  gui                          the pages on this computer only (127.0.0.1); the address to open is printed\n"
		"      --no-browser             do not open the browser\n"
		"      --port N                 the port to serve on\n"
		"  --version | --help\n"
		"\n"
		"  --login USER                 the login of the firmware the module runs (default root; Nokia's own firmware: ONTUSER)\n"
		"  --json                       machine-readable JSON output instead of the summary; while it runs, the progress as\n"
		"                               JSON lines on the error output (\"document\":\"progress\")\n"
		"  The password is asked for, or read from the environment variable " PONF_PASSWORD_ENV "; --empty-password\n"
		"  says the login has none (Peter-Pon's root at first: on Windows a variable cannot be set empty). A module set up\n"
		"  with SSH keys: name the private key file in " PONF_KEY_ENV " instead: an ed25519 key (OpenSSH's form, its .pub\n"
		"  beside it) or an RSA key in PEM form (ssh-keygen -m PEM).\n"
		"  The module's SSH host key is shown and accepted for this session; it is never stored.\n"
		"\n"
		"  THE --from FILE of setup: one KEY=VALUE per line, '#' starts a comment; a key left out is left as it is, KEY= with\n"
		"  nothing after it removes the setting (not address or netmask). The keys:\n"
		"    address  netmask  gateway  dns (one or more IPv4 addresses, blank- or comma-separated)   the management address\n"
		"    root_password                                                                            the module password\n"
		"    serial  ploam_password  ploam_password_format (text | hex)  loid  loid_password  mac  model (a name of the\n"
		"    firmware's list, auto or generic)                                                         the GPON identity\n"
		"  Values are never taken from the command line.\n"
		"\n"
		"exit: 0 done · 1 failed (the message says the state the module is in) · 2 refused, nothing written · 3 usage\n");
}

struct args {
	const char *pos[3];
	int npos;
	const char *login, *from, *release, *backup, *where, *start, *lang;
	bool json, show, dry, yes, no_carry, empty_pw;
};

/* the common options; want = how many positional arguments the verb takes */
static int parse(const char *verb, int argc, char **argv, int want, bool from_ok, struct args *a)
{
	memset(a, 0, sizeof *a);
	a->login = "root";
	for (int i = 0; i < argc; i++) {
		if (!strcmp(argv[i], "--login") && i + 1 < argc)
			a->login = argv[++i];
		else if (!strcmp(argv[i], "--json"))
			a->json = true;
		else if (!strcmp(argv[i], "--empty-password"))
			a->empty_pw = true;
		else if (from_ok && !strcmp(argv[i], "--from") && i + 1 < argc)
			a->from = argv[++i];
		else if (from_ok && !strcmp(argv[i], "--show"))
			a->show = true;
		else if (!strcmp(verb, "backup") && !strcmp(argv[i], "--release") && i + 1 < argc)
			a->release = argv[++i];
		else if (!strcmp(verb, "install") && !strcmp(argv[i], "--backup") && i + 1 < argc)
			a->backup = argv[++i];
		else if (!strcmp(verb, "install") && !strcmp(argv[i], "--dry-run"))
			a->dry = true;
		else if (!strcmp(verb, "install") && !strcmp(argv[i], "--language") && i + 1 < argc)
			a->lang = argv[++i];
		else if ((!strcmp(verb, "install") || !strcmp(verb, "start") || !strcmp(verb, "language")) && !strcmp(argv[i], "--yes"))
			a->yes = true;
		else if (!strcmp(verb, "install") && !strcmp(argv[i], "--where") && i + 1 < argc)
			a->where = argv[++i];
		else if (!strcmp(verb, "install") && !strcmp(argv[i], "--start") && i + 1 < argc)
			a->start = argv[++i];
		else if (!strcmp(verb, "install") && !strcmp(argv[i], "--no-carry"))
			a->no_carry = true;
		else if (argv[i][0] == '-' && argv[i][1]) {
			say("%s: unknown option %s (or it needs a value)", verb, argv[i]);
			return RC_USAGE;
		} else if (a->npos < want)
			a->pos[a->npos++] = argv[i];
		else {
			say("%s: one argument too many (%s)", verb, argv[i]);
			return RC_USAGE;
		}
	}
	if (a->npos != want) {
		say("%s needs %s", verb, want == 1 ? "the module's address" : !strcmp(verb, "install") ? "the module's address and the "
		    "release" : !strcmp(verb, "language") ? "the module's address, the release and the language's code (or none)" :
		    !strcmp(verb, "start") ? "the module's address and the image (image0 or image1)" :
		    "the module's address and a backup folder");
		usage(stderr);
		return RC_USAGE;
	}
	return RC_OK;
}

static char *password_for(const char *address, const char *login, bool empty, int *rc)
{
	*rc = RC_OK;
	const char *key = getenv(PONF_KEY_ENV);
	if (!strncmp(address, "sim:", 4) || (key && *key))
		return NULL;
	if (empty)                  /* --empty-password: the login has none (a fresh Peter-Pon's root); nothing asked, nothing read */
		return xstrdup("");
	char prompt[400];
	snprintf(prompt, sizeof prompt, "Password of %s on %s: ", login, address);
	char *pw = ask_password(prompt);
	if (!pw) {
		say("no password: there is no terminal to ask on and %s is not set (a login without one: --empty-password)",
		    PONF_PASSWORD_ENV);
		*rc = RC_USAGE;
	}
	return pw;
}

static void wipe_free(char *s)
{
	if (!s)
		return;
	volatile char *v = s;
	for (size_t i = 0; v[i]; i++)
		v[i] = 0;
	free(s);
}

static void console_line(void *ctx, const char *line)
{
	bar_say(line);
}

static int cmd_detect(int argc, char **argv)
{
	struct args a;
	int rc = parse("detect", argc, argv, 1, false, &a);
	if (rc)
		return rc;
	tested_host_note();
	char *pw = password_for(a.pos[0], a.login, a.empty_pw, &rc);
	if (rc)
		return rc;
	struct buf j = { 0 }, t = { 0 };
	char err[700];
	rc = engine_detect(a.pos[0], a.login, pw, &j, &t, err, sizeof err);
	wipe_free(pw);
	if (rc != RC_OK)
		say("%s", err);
	else
		fwrite(a.json ? j.p : t.p, 1, a.json ? j.n : t.n, stdout);
	buf_free(&j);
	buf_free(&t);
	return rc;
}

static int cmd_backup(int argc, char **argv)
{
	struct args a;
	int rc = parse("backup", argc, argv, 2, false, &a);
	if (rc)
		return rc;
	tested_host_note();
	char *pw = password_for(a.pos[0], a.login, a.empty_pw, &rc);
	if (rc)
		return rc;
	struct buf j = { 0 };
	char err[1200];
	struct progress p = { console_line, NULL, NULL };
	bar_console(a.json);
	bar_start(BAR_READING, a.release ? "Opening the release" : "Reading the module");
	rc = a.release ? engine_backup_release(a.pos[0], a.login, pw, a.pos[1], a.release, &p, &j, err, sizeof err)
		       : engine_backup(a.pos[0], a.login, pw, a.pos[1], &p, &j, err, sizeof err);
	bar_end(rc == RC_OK);
	wipe_free(pw);
	if (rc != RC_OK)
		say("%s", err);
	if (a.json && j.n)
		fwrite(j.p, 1, j.n, stdout);
	buf_free(&j);
	return rc;
}

static void show_state(const struct su_state *s)
{
	fprintf(stderr, "What the module holds now:\n");
	for (int i = 0; i < SU_N; i++) {
		const char *st = s->set[i] < 0 ? "unknown" : s->set[i] ? "set" : "unset";
		if (s->value[i] && s->set[i] == 1)
			fprintf(stderr, "  %-24s %s\n", su_items[i].key, s->value[i]);
		else
			fprintf(stderr, "  %-24s (%s)\n", su_items[i].key, st);
	}
}

/* the prompts: each value with what is there now; Enter keeps it, '-' removes it */
static int ask_values(const struct su_state *s, struct su_values *v)
{
	/* the firmware's ONT models, by the names the model setting takes */
	if (s->models_known && s->models.n > 2) {
		struct jv list = jv_at(buf_str(&s->models), buf_str(&s->models) + s->models.n), m;
		struct jit it;
		fprintf(stderr, "The firmware's ONT models (model = one of these names): auto, generic");
		if (jit_start(list, &it))
			while (jit_next(&it, NULL, &m)) {
				char name[80] = "";
				if (jv_get_str(m, "name", name, sizeof name) && name[0])
					fprintf(stderr, ", %s", name);
			}
		fprintf(stderr, "\n");
	}
	for (int i = 0; i < SU_N; i++) {
		char prompt[300];
		const char *now = s->value[i] && s->set[i] == 1 ? s->value[i] : s->set[i] == 1 ? "set" : s->set[i] == 0 ? "unset" : "unknown";
		snprintf(prompt, sizeof prompt, "%s [now: %s] (Enter keeps it%s): ", su_items[i].label, now,
			 su_items[i].removable ? ", '-' removes it" : "");
		char *line = ask_line(prompt, su_items[i].hidden);
		if (!line) {
			say("no terminal to ask on: give the values with --from FILE");
			return RC_USAGE;
		}
		if (line[0]) {
			char err[400];
			const char *val = !strcmp(line, "-") ? "" : line;
			if (su_set(v, su_items[i].key, val, err, sizeof err)) {
				say("%s", err);
				wipe_free(line);
				i--;                              /* the same question again */
				continue;
			}
			if (su_items[i].hidden && val[0]) {
				char *again = ask_line("  once more: ", true);
				bool same = again && !strcmp(again, line);
				wipe_free(again);
				if (!same) {
					say("the two entries differ: %s asked again", su_items[i].label);
					wipe_free(v->v[i]);
					v->v[i] = NULL;
					v->given[i] = false;
					wipe_free(line);
					i--;
					continue;
				}
			}
		}
		wipe_free(line);
	}
	return RC_OK;
}

static int cmd_setup(int argc, char **argv)
{
	struct args a;
	int rc = parse("setup", argc, argv, 1, true, &a);
	if (rc)
		return rc;
	tested_host_note();
	static struct su_values v;
	char err[1200];
	if (a.from && su_parse_file(a.from, &v, err, sizeof err)) {
		say("%s", err);
		return RC_USAGE;
	}
	char *pw = password_for(a.pos[0], a.login, a.empty_pw, &rc);
	if (rc) {
		su_values_free(&v);
		return rc;
	}
	struct progress p = { console_line, NULL, NULL };
	struct buf j = { 0 };
	bar_console(a.json);
	if (a.from) {
		bar_start(BAR_READING, "Reading the module");
		rc = engine_setup(a.pos[0], a.login, pw, &v, a.show, &p, &j, err, sizeof err);
		bar_end(rc == RC_OK);
	} else {
		/* the prompts need the state first: read it, ask, then apply on the same connection */
		struct transport t;
		char rev[32];
		static struct su_state s;
		rc = su_open(&t, a.pos[0], a.login, pw, rev, sizeof rev, err, sizeof err);
		if (!rc) {
			fprintf(stderr, "The module runs Peter-Pon %s.\n", rev);
			rc = su_state_read(&t, a.show, &s, err, sizeof err);
			if (!rc) {
				show_state(&s);
				rc = ask_values(&s, &v);
			}
			if (!rc) {
				char *yes = ask_line("Check, store and apply these changes now? [y/N] ", false);
				bool go = yes && (yes[0] == 'y' || yes[0] == 'Y');
				free(yes);
				if (!go) {
					snprintf(err, sizeof err, "nothing was changed");
					rc = RC_REFUSED;
				}
			}
			if (!rc) {
				bar_start(BAR_READING, "Reading the settings");
				rc = su_apply(&t, a.pos[0], a.login, pw, &v, &p, &j, err, sizeof err);
				if (rc && bar_stopping())
					stopped_words(NULL, false, err, sizeof err);
				bar_end(rc == RC_OK);
			}
			tr_close(&t);
			su_state_free(&s);
		}
	}
	wipe_free(pw);
	su_values_free(&v);
	if (rc != RC_OK)
		say("%s", err);
	else
		fprintf(stderr, "Set-up done: the module holds and applies every value given.\n");
	if (a.json && j.n)
		fwrite(j.p, 1, j.n, stdout);
	else if (!rc && j.n)
		fprintf(stderr, "(the JSON output: --json)\n");
	buf_free(&j);
	return rc;
}

/* images ADDRESS: the detect document's images as a table (--json: its "slots" member as it is) */
static int cmd_images(int argc, char **argv)
{
	struct args a;
	int rc = parse("images", argc, argv, 1, false, &a);
	if (rc)
		return rc;
	tested_host_note();
	char *pw = password_for(a.pos[0], a.login, a.empty_pw, &rc);
	if (rc)
		return rc;
	struct buf j = { 0 }, t = { 0 };
	char err[700];
	rc = engine_detect(a.pos[0], a.login, pw, &j, &t, err, sizeof err);
	wipe_free(pw);
	if (rc != RC_OK)
		say("%s", err);
	else if (a.json) {
		struct jv s;
		if (jv_get(jv_at(buf_str(&j), buf_str(&j) + j.n), "slots", &s))
			printf("%.*s\n", (int)s.n, s.p);
	} else {
		struct jv imgs, x, b;
		struct jit it;
		printf("%-8s %-46s %12s  %s\n", "image", "holds", "bytes", "state");
		if (jv_get(jv_at(buf_str(&j), buf_str(&j) + j.n), "slots.images", &imgs) && jit_start(imgs, &it))
			while (jit_next(&it, NULL, &x)) {
				char name[16] = "", holds[16] = "", rel[32] = "", h[64];
				bool runs = false, next = false;
				jv_get_str(x, "name", name, sizeof name);
				jv_get_str(x, "holds", holds, sizeof holds);
				jv_get_str(x, "release", rel, sizeof rel);
				if (jv_get(x, "runs", &b))
					jv_bool(b, &runs);
				if (jv_get(x, "starts_next", &b))
					jv_bool(b, &next);
				if (!strcmp(holds, "peterpon"))
					snprintf(h, sizeof h, "Peter-Pon %s", rel);
				else
					snprintf(h, sizeof h, "%s", !strcmp(holds, "other") ? "vendor or community firmware"
						 : !strcmp(holds, "none") ? "no firmware image" : "not read");
				printf("%-8s %-46s %12lld  %s%s%s\n", name, h, (long long)jv_get_s64(x, "bytes", 0), runs ? "runs now" : "",
				       runs && next ? " · " : "", next ? "starts next" : "");
			}
	}
	buf_free(&j);
	buf_free(&t);
	return rc;
}

static int cmd_install(int argc, char **argv)
{
	struct args a;
	bool sw = argc > 0 && !strcmp(argv[0], "\001start");    /* (the start verb, by its own entry below) */
	int rc = sw ? parse("start", argc - 1, argv + 1, 2, false, &a) : parse("install", argc, argv, 2, false, &a);
	if (rc)
		return rc;
	if (sw && strcmp(a.pos[1], "image0") && strcmp(a.pos[1], "image1")) {
		say("start: the image is image0 or image1");
		return RC_USAGE;
	}
	tested_host_note();
	char *pw = password_for(a.pos[0], a.login, a.empty_pw, &rc);
	if (rc)
		return rc;
	static struct inst in;
	struct install_opts o = { sw ? NULL : a.pos[1], a.backup, a.dry, a.where, a.start, a.no_carry, a.lang, sw ? a.pos[1] : NULL };
	struct progress p = { console_line, NULL, NULL };
	struct buf doc = { 0 };
	char err[2400];
	bar_console(a.json);
	bar_start(BAR_READING, sw ? "Reading the module" : "Opening the release");
	rc = install_plan(&in, a.pos[0], a.login, pw, &o, &p, &doc, err, sizeof err);
	bar_end(rc == RC_OK);
	if (!rc) {
		fprintf(stderr, "%s", buf_str(&in.text));
		if (!sw && in.untested[0] && !in.experimental) /* a board not yet run on as a real unit (tested.h); an experimental
							      installation's notice carries it already */
			fprintf(stderr, "%s Tell us how it went: %s.\n", in.untested, in.untested_link);
		if (a.dry) {
			fprintf(stderr, "Dry run: nothing was written.\n");
		} else {
			bool go = a.yes;
			if (!go) {
				char *yes = ask_line("Write this to the module now? [y/N] ", false);
				go = yes && (yes[0] == 'y' || yes[0] == 'Y');
				if (!yes)
					snprintf(err, sizeof err, "no terminal to confirm the plan on: confirm it with --yes (nothing was written)");
				else if (!go)
					snprintf(err, sizeof err, "nothing was written: the plan was not confirmed");
				free(yes);
			}
			if (!go) {
				inst_unsend(&in);
				rc = RC_REFUSED;
			} else {
				install_bar(&in);
				rc = install_run(&in, &p, &doc, err, sizeof err);
				bar_end(rc == RC_OK);
			}
		}
	}
	wipe_free(pw);
	install_free(&in);
	if (rc)
		say("%s", err);
	if (a.json && doc.n)
		fwrite(doc.p, 1, doc.n, stdout);
	buf_free(&doc);
	return rc;
}

/* language ADDRESS RELEASE CODE|none: on the module that runs this release */
static int cmd_language(int argc, char **argv)
{
	struct args a;
	int rc = parse("language", argc, argv, 3, false, &a);
	if (rc)
		return rc;
	if (strcmp(a.pos[2], "none") && (!strcmp(a.pos[2], PAGES_ENGLISH) || !lang_name(a.pos[2]))) {
		say("language: '%s' is not one of ru, zh-cn, pt, ms, tr, ar, it or none", a.pos[2]);
		return RC_USAGE;
	}
	tested_host_note();
	char *pw = password_for(a.pos[0], a.login, a.empty_pw, &rc);
	if (rc)
		return rc;
	static struct lang_verb v;
	char err[2400] = "";
	rc = lang_verb_open(&v, a.pos[0], a.login, pw, a.pos[1], a.pos[2], err, sizeof err);
	wipe_free(pw);
	if (!rc && !a.yes) {
		char q[200];
		snprintf(q, sizeof q, strcmp(v.code, PAGES_ENGLISH) ? "Add %s to the module's pages and use it now? [y/N] "
			 : "Set the module's pages to %s now? [y/N] ", lang_name(v.code));
		char *yes = ask_line(q, false);
		if (!yes || (yes[0] != 'y' && yes[0] != 'Y')) {
			snprintf(err, sizeof err, yes ? "nothing was changed" : "no terminal to confirm on: --yes (nothing was written)");
			rc = RC_REFUSED;
		}
		free(yes);
	}
	if (!rc)
		rc = lang_add(&v.t, &v.rel, v.code, true, err, sizeof err) ? RC_FAIL : RC_OK;
	if (a.json) {
		char e[5000];
		strbuf sb;
		sb_init(&sb, e, sizeof e);
		omng_json_str(&sb, err);
		printf("{\"schema\":\"" PONF_SCHEMA "\",\"document\":\"language\",\"language\":\"%s\",\"rc\":%d,\"text\":%.*s}\n", v.code, rc,
		       (int)sb.len, e);
	}
	lang_verb_close(&v);
	say("%s", err);
	return rc;
}

static int cmd_gui(int argc, char **argv, bool open)
{
	unsigned port = 0;
	for (int i = 0; i < argc; i++) {
		if (!strcmp(argv[i], "--no-browser"))
			open = false;
		else if (!strcmp(argv[i], "--port") && i + 1 < argc) {
			char *e;
			port = (unsigned)strtoul(argv[++i], &e, 10);
			if (*e || port > 65535) {
				say("gui: --port takes a number up to 65535");
				return RC_USAGE;
			}
		} else {
			say("gui: unknown option %s", argv[i]);
			return RC_USAGE;
		}
	}
	return gui_serve((unsigned short)port, open);
}

int main(int argc, char **argv)
{
	bar_init();
#ifdef _WIN32
	SetConsoleOutputCP(CP_UTF8);
	_setmode(_fileno(stdout), _O_BINARY);           /* the document's bytes as they are */
#endif
	if (argc < 2)
		return cmd_gui(0, NULL, true);
	const char *v = argv[1];
	if (!strcmp(v, "--help") || !strcmp(v, "-h") || !strcmp(v, "help")) {
		usage(stdout);
		return RC_OK;
	}
	if (!strcmp(v, "--version")) {
		printf(PONF_NAME " " PONF_VERSION "\n%s, mbedTLS %s, zlib %s, liblzma %s; the identification library of omci-utils-ng\n",
		       tr_ssh_version(), MBEDTLS_VERSION_STRING, zlibVersion(), lzma_version_string());
		return RC_OK;
	}
	if (!strcmp(v, "about"))
		return cmd_about(argc - 2, argv + 2);
	if (!strcmp(v, "detect"))
		return cmd_detect(argc - 2, argv + 2);
	if (!strcmp(v, "backup"))
		return cmd_backup(argc - 2, argv + 2);
	if (!strcmp(v, "install"))
		return cmd_install(argc - 2, argv + 2);
	if (!strcmp(v, "images"))
		return cmd_images(argc - 2, argv + 2);
	if (!strcmp(v, "start")) {
		argv[1] = (char *)"\001start";
		return cmd_install(argc - 1, argv + 1);
	}
	if (!strcmp(v, "language"))
		return cmd_language(argc - 2, argv + 2);
	if (!strcmp(v, "setup"))
		return cmd_setup(argc - 2, argv + 2);
	if (!strcmp(v, "gui"))
		return cmd_gui(argc - 2, argv + 2, true);
	say("unknown verb '%s'", v);
	usage(stderr);
	return RC_USAGE;
}
