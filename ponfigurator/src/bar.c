// SPDX-License-Identifier: GPL-2.0-only
/*
 * ponfigurator: the run's progress (bar.h). One home for its words: the console and the pages show the same title, detail, note
 * and fixed line, made here from the same numbers.
 */
#include "bar.h"
#include "thr.h"
#include "omng_status.h"
#include <stdarg.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#else
#include <sys/ioctl.h>
#include <unistd.h>
#endif

#define NSTEPS 80
#define FULL 1000u                  /* the bar's length in the numbers given out */
#define NOT_YET 995u                /* as far as it goes before the run has ended well */
#define LINE_EVERY_MS 10000u        /* the console without a terminal: at most one line in this time within a step */

struct step {
	char id[48], text[160];
	uint64_t share;
};

static struct {
	bool on, ok;                /* a run is on; it ended well */
	bool stop;                  /* the user asked for its end while it only read */
	unsigned runs;
	enum bar_phase phase;
	char prepare[160];
	struct step s[NSTEPS];
	unsigned n, after;          /* the steps; the last `after` of them come after every bar_add */
	int cur;                    /* the running step, -1 before the first */
	bool over;                  /* the running step has ended (no other one runs yet) */
	enum bar_by by;
	uint64_t done, total;
	unsigned top;               /* the furthest the bar has been */
	uint64_t t_run, t_step, t_life, t_cmd, t_end;
	unsigned limit_ms, still_ms;                /* the running command's */
	unsigned wait_s, usual_s;                   /* a wait for the module itself */
} g;

static mutex_t g_mu;
static bool g_ready;
/* the console's */
static bool g_console, g_json, g_tty;
static uint64_t g_line_at;                          /* when the last line of the running step was printed */
static size_t g_drawn;                              /* the cells the drawn line takes, 0 none */
static bool g_noted;                                /* the running step's note was printed */

void bar_init(void)
{
	mutex_init(&g_mu);
	g_ready = true;
}

/* ---------------------------------------------------------------------------------------------------- the words */
struct view {
	const char *state;          /* running | done | stopped */
	unsigned step, steps, permille, run_s, step_s;
	int still_s;                /* -1: there was a sign of life */
	bool moving;                /* nothing to measure: only the time says that it runs */
	bool can_stop;
	uint64_t done, total;
	enum bar_by by;
	unsigned usual_s;
	char title[200], detail[200], note[260];
	const char *fixed;
};

static void clock_words(unsigned s, char *out, size_t cap)
{
	snprintf(out, cap, "%u:%02u", s / 60, s % 60);
}

/* "4.2 of 6.0 MB": what is done rounded down, so that it reaches the whole only with the last byte */
static void amount(uint64_t done, uint64_t total, char *out, size_t cap)
{
	bool mb = total >= 1048576;
	uint64_t unit = mb ? 1048576 : 1024, all = (total * 10 + unit / 2) / unit, d = done >= total ? all : done * 10 / unit;
	if (d > all)
		d = all;
	if (mb)
		snprintf(out, cap, "%llu.%llu of %llu.%llu MB", (unsigned long long)(d / 10), (unsigned long long)(d % 10),
			 (unsigned long long)(all / 10), (unsigned long long)(all % 10));
	else
		snprintf(out, cap, "%llu of %llu KB", (unsigned long long)(d / 10), (unsigned long long)((total + 1023) / 1024));
}

static void add_part(char *out, size_t cap, const char *part)
{
	size_t n = strlen(out);
	snprintf(out + n, cap - n, "%s%s", n ? " · " : "", part);
}

/* how far the steps are, of FULL; g_mu held */
static unsigned how_far(void)
{
	double all = 0, d = 0;
	for (unsigned i = 0; i < g.n; i++) {
		double w = (double)g.s[i].share;
		all += w;
		if ((int)i < g.cur || ((int)i == g.cur && g.over))
			d += w;
		else if ((int)i == g.cur && g.by != BAR_NONE && g.total)
			d += w * (double)(g.done < g.total ? g.done : g.total) / (double)g.total;
	}
	unsigned p = g.n ? (unsigned)(d * FULL / all) : 0;
	return p > NOT_YET ? NOT_YET : p;
}

/* the limit that is near, in words, with what happens then ("" none); g_mu held */
static void note_words(uint64_t now, char *out, size_t cap)
{
	char c[24];
	out[0] = 0;
	const char *writing = g.phase == BAR_WRITING ? " Do not unplug it." : "";
	if (g.wait_s) {
		uint64_t ms = g.wait_s * 1000ull, e = now - g.t_step;
		if (e >= ms || ms - e > ms / 4)
			return;
		clock_words((unsigned)((ms - e + 999) / 1000), c, sizeof c);
		snprintf(out, cap, "If the module does not answer in the next %s, the program stops waiting and says how to check it.%s", c, writing);
		return;
	}
	if (now - g.t_cmd < BAR_STILL_S * 1000u)
		return;
	uint64_t e = now - g.t_life, l = now - g.t_cmd;
	if (g.still_ms && e < g.still_ms && g.still_ms - e <= g.still_ms / 4) {
		clock_words((unsigned)((g.still_ms - e + 999) / 1000), c, sizeof c);
		snprintf(out, cap, "If nothing moves in the next %s, this stops%s.", c, g.phase == BAR_READING
			 ? ": nothing was written to the flash" : " and says what to do");
	} else if (g.limit_ms && l < g.limit_ms && g.limit_ms - l <= g.limit_ms / 4) {
		clock_words((unsigned)((g.limit_ms - l + 999) / 1000), c, sizeof c);
		snprintf(out, cap, "If the module has not finished in the next %s, %s", c, g.phase == BAR_WRITING
			 ? "the program stops waiting and writes nothing more. The module may still be working: do not unplug it."
			 : g.phase == BAR_READING ? "this stops: nothing was written to the flash." : "this stops and says what to do.");
	}
}

/* the run as it stands; g_mu held */
static void look(struct view *v)
{
	uint64_t now = g.on ? now_ms() : g.t_end;
	char w[80], c[24];
	memset(v, 0, sizeof *v);
	v->state = g.on ? "running" : g.ok ? "done" : "stopped";
	unsigned p = how_far();
	if (p > g.top)
		g.top = p;
	v->permille = !g.on && g.ok ? FULL : g.top;
	v->run_s = (unsigned)((now - g.t_run) / 1000);
	v->step_s = (unsigned)((now - g.t_step) / 1000);
	unsigned still = (unsigned)((now - g.t_life) / 1000);
	v->still_s = g.on && !g.wait_s && still >= BAR_STILL_S ? (int)still : -1;
	v->by = g.by;
	v->done = g.done;
	v->total = g.total;
	v->moving = g.on && (g.by == BAR_NONE || !g.total);
	v->usual_s = g.wait_s ? g.usual_s : 0;
	const char *text = g.cur < 0 ? g.prepare : g.s[g.cur].text;
	if (g.cur >= 0 && g.n > 1) {
		v->step = (unsigned)g.cur + 1;
		v->steps = g.n;
		snprintf(v->title, sizeof v->title, "Step %u of %u · %s", v->step, v->steps, text);
	} else
		snprintf(v->title, sizeof v->title, "%s", text);
	if (!g.on) {
		if (g.ok)
			snprintf(v->title, sizeof v->title, "Done");
		else
			snprintf(v->detail, sizeof v->detail, "Ended here");
		return;
	}
	if (g.stop) {
		snprintf(v->detail, sizeof v->detail, "Stopping");
		v->still_s = -1;
		v->moving = true;
		return;
	}
	v->can_stop = g.phase == BAR_READING;
	static const char *const FIXED[] = { [BAR_READING] = "Only reading. You can stop at any time.",
					     [BAR_WRITING] = "Writing to the module's flash. Do not restart or unplug it.",
					     [BAR_RESTARTING] = "The module is restarting. Do not unplug it.", [BAR_NO_PHASE] = NULL };
	v->fixed = FIXED[g.phase];
	if (g.wait_s) {
		clock_words(v->step_s, c, sizeof c);
		char l[24];
		clock_words(g.wait_s, l, sizeof l);
		snprintf(w, sizeof w, "%s of at most %s", c, l);
		add_part(v->detail, sizeof v->detail, w);
		if (g.usual_s) {
			snprintf(w, sizeof w, "usually about %u\u00a0s", g.usual_s);
			add_part(v->detail, sizeof v->detail, w);
		}
	} else {
		if (!v->moving) {
			if (g.by == BAR_COUNTED)
				snprintf(w, sizeof w, "%u\u00a0%%", (unsigned)(g.done * 100 / g.total));
			else
				amount(g.done, g.total, w, sizeof w);
			add_part(v->detail, sizeof v->detail, w);
		} else if (g.cur >= 0 && (v->still_s < 0 || v->step_s > (unsigned)v->still_s + 2)) {
			clock_words(v->step_s, c, sizeof c);
			snprintf(w, sizeof w, "%s in this step", c);
			add_part(v->detail, sizeof v->detail, w);
		}
		if (v->still_s >= 0) {
			clock_words((unsigned)v->still_s, c, sizeof c);
			snprintf(w, sizeof w, "waiting for the module, %s", c);
			add_part(v->detail, sizeof v->detail, w);
		}
	}
	note_words(now, v->note, sizeof v->note);
}

/* a member's text, or null when it has none */
static void put(struct buf *b, const char *key, const char *s)
{
	char t[1200];
	strbuf sb;
	sb_init(&sb, t, sizeof t);
	if (s && *s)
		omng_json_str(&sb, s);
	else
		sb_puts(&sb, "null");
	buf_printf(b, ",\"%s\":", key);
	buf_add(b, t, sb_ok(&sb) ? sb.len : 0);
}

static void put_number(struct buf *b, const char *key, bool known, unsigned long long n)
{
	if (known)
		buf_printf(b, ",\"%s\":%llu", key, n);
	else
		buf_printf(b, ",\"%s\":null", key);
}

static void view_json(const struct view *v, struct buf *b)
{
	static const char *const BY[] = { [BAR_NONE] = "", [BAR_SENT] = "sent", [BAR_GOT] = "read", [BAR_COUNTED] = "counted" };
	bool m = v->by != BAR_NONE && v->total;
	buf_printf(b, "\"state\":\"%s\"", v->state);
	put_number(b, "step", v->step, v->step);
	put_number(b, "steps", v->steps, v->steps);
	put(b, "title", v->title);
	put(b, "detail", v->detail);
	put(b, "note", v->note);
	put(b, "fixed", v->fixed);
	put_number(b, "permille", true, v->permille);
	buf_printf(b, ",\"moving\":%s,\"can_stop\":%s", v->moving ? "true" : "false", v->can_stop ? "true" : "false");
	put(b, "measured_by", m ? BY[v->by] : NULL);
	put_number(b, "done_bytes", m && v->by != BAR_COUNTED, v->done);
	put_number(b, "total_bytes", m && v->by != BAR_COUNTED, v->total);
	put_number(b, "elapsed_s", true, v->run_s);
	put_number(b, "step_s", true, v->step_s);
	put_number(b, "still_s", v->still_s >= 0, (unsigned long long)v->still_s);
	put_number(b, "usual_s", v->usual_s, v->usual_s);
}

void bar_json(struct buf *out)
{
	struct view v;
	if (!g_ready) {
		buf_adds(out, "null");
		return;
	}
	mutex_lock(&g_mu);
	bool any = g.runs > 0;
	if (any)
		look(&v);
	mutex_unlock(&g_mu);
	if (!any) {
		buf_adds(out, "null");
		return;
	}
	buf_adds(out, "{");
	view_json(&v, out);
	buf_adds(out, "}");
}

/* ---------------------------------------------------------------------------------------------------- the console */
static unsigned columns(void)
{
#ifdef _WIN32
	CONSOLE_SCREEN_BUFFER_INFO i;
	if (GetConsoleScreenBufferInfo(GetStdHandle(STD_ERROR_HANDLE), &i))
		return (unsigned)(i.srWindow.Right - i.srWindow.Left + 1);
#else
	struct winsize w;
	if (!ioctl(2, TIOCGWINSZ, &w) && w.ws_col)
		return w.ws_col;
#endif
	return 80;
}

/* the first `cells` characters of a UTF-8 text, in bytes; *n: how many it is */
static size_t cut(const char *s, size_t cells, size_t *n)
{
	size_t i = 0, k = 0;
	while (s[i]) {
		if (((unsigned char)s[i] & 0xC0) != 0x80) {
			if (k == cells)
				break;
			k++;
		}
		i++;
	}
	*n = k;
	return i;
}

/* the bar taken off the terminal's last line; g_mu held */
static void wipe_line(void)
{
	if (!g_drawn)
		return;
	fprintf(stderr, "\r%*s\r", (int)g_drawn, "");
	g_drawn = 0;
}

/* the bar on the terminal's last line, overwritten in place (no escape sequence: every console takes it); g_mu held */
static void draw(const struct view *v)
{
	char cells[21], line[700], c[24];
	unsigned cols = columns(), w = cols < 60 ? 10 : 20, full = v->permille * w / FULL;
	for (unsigned i = 0; i < w; i++)
		cells[i] = i < full ? '#' : '.';
	if (v->moving && full < w)
		cells[full + now_ms() / 200 % (w - full)] = '>';
	cells[w] = 0;
	clock_words(v->run_s, c, sizeof c);
	snprintf(line, sizeof line, "[%s] %s  %s%s%s", cells, c, v->title, v->detail[0] ? " · " : "", v->detail);
	size_t n, b = cut(line, cols > 1 ? cols - 1 : 1, &n);
	char out[1000];
	int pad = g_drawn > n ? (int)(g_drawn - n) : 0;
	snprintf(out, sizeof out, "\r%.*s%*s", (int)b, line, pad, "");
	fputs(out, stderr);
	g_drawn = n;
}

static void json_line(const struct view *v)
{
	struct buf b = { 0 };
	buf_adds(&b, "{\"schema\":\"" PONF_SCHEMA "\",\"document\":\"progress\",");
	view_json(v, &b);
	buf_adds(&b, "}\n");
	fputs(buf_str(&b), stderr);
	buf_free(&b);
}

/* what the console shows now. news: a step began or the run ended (the console without a terminal prints its line for it);
 * g_mu held */
static void show(bool news)
{
	struct view v;
	if (!g_console)
		return;
	uint64_t now = now_ms();
	look(&v);
	bool note = v.note[0] && !g_noted;
	if (g_tty) {
		if (note) {                         /* (it does not fit in the bar's line: said once, above it) */
			wipe_line();
			fprintf(stderr, "%s\n", v.note);
			g_noted = true;
		}
		draw(&v);
		return;
	}
	if (news ? g.cur < 0 && !g_json : now - g_line_at < LINE_EVERY_MS)
		return;                             /* (before the first step the run's own lines say what it does) */
	g_line_at = now;
	if (g_json) {
		json_line(&v);
		return;
	}
	char c[24];
	clock_words(v.run_s, c, sizeof c);
	if (news)
		fprintf(stderr, "%s\n", v.title);
	else
		fprintf(stderr, "%s%s%s · %s\n", v.title, v.detail[0] ? " · " : "", v.detail, c);
	if (note) {
		fprintf(stderr, "%s\n", v.note);
		g_noted = true;
	}
}

/* Ctrl-C on the console: the first is asked of the run (the ticker sees it), the next one ends the program as it always does */
static volatile sig_atomic_t g_int;

static void on_int(int sig)
{
	signal(sig, SIG_DFL);
	g_int = 1;
}

static void ticker(void *arg)
{
	for (;;) {
		sleep_ms(200);
		if (g_int) {
			g_int = 0;
			bar_say(bar_ask_stop() ? "Stopping." : "Not stopped: the module is being changed. Press Ctrl-C again to leave this program; the "
				"module may go on by itself: do not unplug it.");
		}
		mutex_lock(&g_mu);
		if (g.on)
			show(false);
		mutex_unlock(&g_mu);
	}
}

void bar_console(bool json)
{
	const char *term = getenv("TERM");
#ifdef _WIN32
	bool tty = _isatty(_fileno(stderr));
#else
	bool tty = isatty(2);
#endif
	g_json = json;
	g_tty = tty && !json && !(term && !strcmp(term, "dumb"));
	g_console = thread_start(ticker, NULL);
}

void bar_say(const char *line)
{
	if (g_ready)
		mutex_lock(&g_mu);
	wipe_line();
	fprintf(stderr, "%s\n", line);
	if (g_ready)
		mutex_unlock(&g_mu);
}

/* the phase's fixed line, printed once as it begins (on a terminal and in a log alike); g_mu held */
static void say_phase(void)
{
	struct view v;
	if (!g_console || g_json)
		return;
	look(&v);
	if (!v.fixed)
		return;
	wipe_line();
	fprintf(stderr, "%s\n", v.fixed);
}

/* ---------------------------------------------------------------------------------------------------- the run */
#define ENTER() do { if (!g_ready) return; mutex_lock(&g_mu); } while (0)
#define LEAVE() mutex_unlock(&g_mu)

void bar_start(enum bar_phase phase, const char *text)
{
	ENTER();
	unsigned runs = g.runs + 1;
	memset(&g, 0, sizeof g);
	g.runs = runs;
	g.on = true;
	g.cur = -1;
	g.phase = phase;
	g.t_run = g.t_step = g.t_life = g.t_cmd = now_ms();
	snprintf(g.prepare, sizeof g.prepare, "%s", text);
	g_noted = false;
	g_line_at = g.t_run;
	if (g_console)
		signal(SIGINT, on_int);
	say_phase();
	show(true);
	LEAVE();
}

void bar_prepare(const char *text)
{
	ENTER();
	if (g.on && g.cur < 0) {
		snprintf(g.prepare, sizeof g.prepare, "%s", text);
		show(true);
	}
	LEAVE();
}

/* a step into the list, before the ones that come after every bar_add (after: at its end); g_mu held */
static void insert(const char *id, uint64_t share, const char *text, bool after)
{
	if (!g.on || g.cur >= 0 || g.n == NSTEPS)
		return;
	unsigned at = after ? g.n : g.n - g.after;
	memmove(&g.s[at + 1], &g.s[at], (g.n - at) * sizeof g.s[0]);
	struct step *s = &g.s[at];
	snprintf(s->id, sizeof s->id, "%s", id);
	snprintf(s->text, sizeof s->text, "%s", text);
	s->share = share ? share : 1;
	g.n++;
	g.after += after;
}

void bar_add(const char *id, uint64_t share, const char *fmt, ...)
{
	char text[160];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(text, sizeof text, fmt, ap);
	va_end(ap);
	ENTER();
	insert(id, share, text, false);
	LEAVE();
}

void bar_after(const char *id, uint64_t share, const char *fmt, ...)
{
	char text[160];
	va_list ap;
	va_start(ap, fmt);
	vsnprintf(text, sizeof text, fmt, ap);
	va_end(ap);
	ENTER();
	insert(id, share, text, true);
	LEAVE();
}

static int find(const char *id)
{
	for (unsigned i = 0; i < g.n; i++)
		if (!strcmp(g.s[i].id, id))
			return (int)i;
	return -1;
}

void bar_drop(const char *id)
{
	ENTER();
	int i = find(id);
	if (i > g.cur) {
		if ((unsigned)i >= g.n - g.after)
			g.after--;
		memmove(&g.s[i], &g.s[i + 1], (g.n - (unsigned)i - 1) * sizeof g.s[0]);
		g.n--;
	}
	LEAVE();
}

void bar_step(const char *id)
{
	ENTER();
	int i = g.on ? find(id) : -1;
	g.t_life = now_ms();
	if (i > g.cur) {
		look(&(struct view){ 0 });          /* (how far the step before it came is kept) */
		g.cur = i;
		g.over = false;
		g.by = BAR_NONE;
		g.done = g.total = 0;
		g.wait_s = g.usual_s = 0;
		g.t_step = g.t_life;
		g_noted = false;
		show(true);
	}
	LEAVE();
}

void bar_done(const char *id)
{
	ENTER();
	int i = g.on ? find(id) : -1;
	g.t_life = now_ms();
	if (i >= 0 && i >= g.cur) {
		g.cur = i;
		g.over = true;
		g.by = BAR_NONE;
		g.total = 0;
	}
	LEAVE();
}

void bar_phase(enum bar_phase phase)
{
	ENTER();
	if (g.on && g.phase != phase) {
		g.phase = phase;
		say_phase();
	}
	LEAVE();
}

void bar_measure(enum bar_by by, uint64_t total)
{
	ENTER();
	g.by = total ? by : BAR_NONE;
	g.done = 0;
	g.total = total;
	g.t_life = now_ms();
	LEAVE();
}

void bar_count(uint64_t done)
{
	ENTER();
	if (g.by == BAR_COUNTED && done != g.done) {
		g.done = done;
		g.t_life = now_ms();
	}
	LEAVE();
}

void bar_wait(unsigned limit_s, unsigned usual_s)
{
	ENTER();
	g.wait_s = limit_s;
	g.usual_s = usual_s;
	g.t_step = now_ms();
	LEAVE();
}

void bar_command(unsigned limit_ms, unsigned still_ms)
{
	ENTER();
	g.t_cmd = g.t_life = now_ms();
	g.limit_ms = limit_ms;
	g.still_ms = still_ms;
	g_noted = false;
	LEAVE();
}

void bar_bytes(enum bar_by by, size_t n)
{
	ENTER();
	g.t_life = now_ms();
	if (by != BAR_NONE && by == g.by)
		g.done += n;
	LEAVE();
}

bool bar_ask_stop(void)
{
	bool taken = false;
	if (!g_ready)
		return false;
	mutex_lock(&g_mu);
	if (g.on && g.phase == BAR_READING)
		taken = g.stop = true;
	mutex_unlock(&g_mu);
	return taken;
}

bool bar_stopping(void)
{
	if (!g_ready)
		return false;
	mutex_lock(&g_mu);
	bool s = g.on && g.stop;
	mutex_unlock(&g_mu);
	return s;
}

void bar_end(bool ok)
{
	ENTER();
	if (g.on) {
		if (g_console)
			signal(SIGINT, SIG_DFL);
		look(&(struct view){ 0 });
		g.on = false;
		g.ok = ok;
		if (ok)
			g.by = BAR_NONE;
		g.t_end = now_ms();
		if (g_console && g_json)
			show(true);
		else if (g_console) {
			char c[24];
			struct view v;
			look(&v);
			clock_words(v.run_s, c, sizeof c);
			wipe_line();
			if (ok)
				fprintf(stderr, "Done in %s.\n", c);
			else if (g.cur >= 0)
				fprintf(stderr, "Ended after %s, in: %s.\n", c, v.title);
		}
	}
	LEAVE();
}
