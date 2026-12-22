// SPDX-License-Identifier: GPL-2.0-only
/*
 * ponfigurator: the pages' jobs — a backup or a set-up runs in a thread of its own while the page polls its progress
 * (GET /api/job?id=N). ONE job at a time: the engine keeps its working state in static buffers, and a module is only ever spoken
 * to by one call; a second request while one runs is answered "busy" (and so is a detect, which runs on the server's thread).
 * A job's progress is the engine's own lines (never a value); its result the engine's document. The finished job stays until
 * the next one starts, so a page that reloads still finds it. The password and the set-up values are wiped when the job ends.
 * THE INSTALL is two jobs: the plan (install_plan: the backup, the files sent, the script's dry run) and, after the user read
 * the plan, its confirmation (install_run on the SAME session: the connection the plan was made on, kept in memory between the
 * two — never a file). Any other job started in between ends that session; a confirmation then finds no plan to confirm.
 * WHILE A JOB RUNS its status carries "live": the script's step records so far (the run's progress, as the script states it)
 * and, while the module is waited for after a restart, the wait {address, elapsed_s, limit_s}.
 */
#include "jobs.h"
#include "setup.h"
#include "install.h"
#include "omng_status.h"
#include "json/json.h"
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
typedef CRITICAL_SECTION mutex_t;
#define mutex_init(m) InitializeCriticalSection(m)
#define mutex_lock(m) EnterCriticalSection(m)
#define mutex_unlock(m) LeaveCriticalSection(m)
#else
#include <pthread.h>
typedef pthread_mutex_t mutex_t;
#define mutex_init(m) pthread_mutex_init(m, NULL)
#define mutex_lock(m) pthread_mutex_lock(m)
#define mutex_unlock(m) pthread_mutex_unlock(m)
#endif

struct job {
	int id, kind;
	bool running;
	int rc;
	struct buf progress;      /* a JSON array's members: one string per line */
	struct buf result;
	char err[2400];
	char *address, *login, *password, *folder, *release;
	bool dry_run;
	char where[8], start[8], switch_to[16];   /* the install's choices; switch_to: the switch alone */
	bool no_carry;
	struct su_values v;
	bool with_values, show;
	struct buf steps;         /* the step records so far, a JSON array's members */
	bool waiting;
	char wait_addr[300];
	unsigned wait_limit;
	uint64_t wait_since;
};

static mutex_t g_mu;
static struct inst g_inst;            /* the install session between its plan and its confirmation */
static int g_inst_plan;               /* the plan job whose session g_inst is (0 = none) */
static bool g_inited;
static struct job g_job;
static int g_next = 1;

static void init(void)
{
	if (!g_inited) {
		mutex_init(&g_mu);
		g_inited = true;
	}
}

bool jobs_busy(void)
{
	init();
	mutex_lock(&g_mu);
	bool b = g_job.running;
	mutex_unlock(&g_mu);
	return b;
}

static void line(void *ctx, const char *s)
{
	char tmp[2200];
	strbuf sb;
	sb_init(&sb, tmp, sizeof tmp);
	omng_json_str(&sb, s);
	mutex_lock(&g_mu);
	if (g_job.progress.n)
		buf_adds(&g_job.progress, ",");
	buf_add(&g_job.progress, tmp, sb_ok(&sb) ? sb.len : 0);
	mutex_unlock(&g_mu);
}

static void event(void *ctx, const char *kind, const char *json)
{
	mutex_lock(&g_mu);
	if (!strcmp(kind, "step") && json) {
		if (g_job.steps.n)
			buf_adds(&g_job.steps, ",");
		buf_adds(&g_job.steps, json);
	} else if (!strcmp(kind, "wait")) {
		g_job.waiting = json != NULL;
		if (json) {
			struct jv d = jv_at(json, json + strlen(json));
			g_job.wait_addr[0] = 0;
			jv_get_str(d, "address", g_job.wait_addr, sizeof g_job.wait_addr);
			g_job.wait_limit = (unsigned)jv_get_s64(d, "limit_s", 0);
			g_job.wait_since = now_ms();
		}
	}
	mutex_unlock(&g_mu);
}

static void wipe(char **s)
{
	if (*s) {
		volatile char *v = *s;
		for (size_t i = 0; v[i]; i++)
			v[i] = 0;
		free(*s);
		*s = NULL;
	}
}

static void run(struct job *j)
{
	struct progress p = { line, NULL, event };
	struct buf res = { 0 };
	char err[2400] = "";
	int rc;
	if (j->kind == JOB_BACKUP)
		rc = j->release ? engine_backup_release(j->address, j->login, j->password, j->folder, j->release, &p, &res, err, sizeof err)
				: engine_backup(j->address, j->login, j->password, j->folder, &p, &res, err, sizeof err);
	else if (j->kind == JOB_SETUP)
		rc = engine_setup(j->address, j->login, j->password, j->with_values ? &j->v : NULL, j->show, &p, &res, err, sizeof err);
	else if (j->kind == JOB_INSTALL_PLAN) {
		struct install_opts o = { j->release, j->folder, j->dry_run, j->where[0] ? j->where : NULL, j->start[0] ? j->start : NULL,
					  j->no_carry, j->switch_to[0] ? j->switch_to : NULL };
		rc = install_plan(&g_inst, j->address, j->login, j->password, &o, &p, &res, err, sizeof err);
		mutex_lock(&g_mu);
		if (rc || j->dry_run)
			install_free(&g_inst);
		else
			g_inst_plan = j->id;
		mutex_unlock(&g_mu);
	} else {
		rc = install_run(&g_inst, &p, &res, err, sizeof err);
		mutex_lock(&g_mu);
		install_free(&g_inst);
		g_inst_plan = 0;
		mutex_unlock(&g_mu);
	}
	mutex_lock(&g_mu);
	buf_free(&j->result);
	j->result = res;
	snprintf(j->err, sizeof j->err, "%s", err);
	j->rc = rc;
	wipe(&j->password);
	su_values_free(&j->v);
	j->running = false;
	mutex_unlock(&g_mu);
}

#ifdef _WIN32
static DWORD WINAPI thread_main(LPVOID a)
{
	run(a);
	return 0;
}
#else
static void *thread_main(void *a)
{
	run(a);
	return NULL;
}
#endif

static struct job *job_new(int kind)
{
	struct job *j = &g_job;
	buf_free(&j->progress);
	buf_free(&j->result);
	buf_free(&j->steps);
	free(j->address);
	free(j->login);
	free(j->folder);
	free(j->release);
	wipe(&j->password);
	su_values_free(&j->v);
	memset(j, 0, sizeof *j);
	j->id = g_next++;
	j->kind = kind;
	j->running = true;
	return j;
}

static bool job_thread(struct job *j)
{
#ifdef _WIN32
	HANDLE h = CreateThread(NULL, 0, thread_main, j, 0, NULL);
	bool ok = h != NULL;
	if (h)
		CloseHandle(h);
#else
	pthread_t th;
	bool ok = !pthread_create(&th, NULL, thread_main, j) && !pthread_detach(th);
#endif
	if (!ok) {
		mutex_lock(&g_mu);
		j->running = false;
		j->rc = RC_FAIL;
		snprintf(j->err, sizeof j->err, "the job could not be started");
		mutex_unlock(&g_mu);
	}
	return ok;
}

int jobs_install_plan(const char *address, const char *login, const char *password, const char *release, const char *backup,
		      bool dry_run, const char *where, const char *start, bool no_carry, const char *switch_to)
{
	init();
	mutex_lock(&g_mu);
	if (g_job.running) {
		mutex_unlock(&g_mu);
		return -1;
	}
	if (g_inst_plan) {
		install_free(&g_inst);
		g_inst_plan = 0;
	}
	struct job *j = job_new(JOB_INSTALL_PLAN);
	j->address = xstrdup(address);
	j->login = xstrdup(login);
	j->password = xstrdup(password ? password : "");
	j->release = xstrdup(release ? release : "");
	j->folder = backup && *backup ? xstrdup(backup) : NULL;
	j->dry_run = dry_run;
	snprintf(j->where, sizeof j->where, "%s", where ? where : "");
	snprintf(j->start, sizeof j->start, "%s", start ? start : "");
	snprintf(j->switch_to, sizeof j->switch_to, "%s", switch_to ? switch_to : "");
	j->no_carry = no_carry;
	int id = j->id;
	mutex_unlock(&g_mu);
	job_thread(j);
	return id;
}

int jobs_install_confirm(int plan)
{
	init();
	mutex_lock(&g_mu);
	if (g_job.running) {
		mutex_unlock(&g_mu);
		return -1;
	}
	if (!g_inst_plan || g_inst_plan != plan) {
		mutex_unlock(&g_mu);
		return -2;
	}
	struct job *j = job_new(JOB_INSTALL_RUN);
	int id = j->id;
	mutex_unlock(&g_mu);
	job_thread(j);
	return id;
}

int jobs_start(int kind, const char *address, const char *login, const char *password, const char *folder,
	       const char *release, const struct su_values *v, bool show)
{
	init();
	mutex_lock(&g_mu);
	if (g_job.running) {
		mutex_unlock(&g_mu);
		return -1;
	}
	if (g_inst_plan) {                          /* another job ends a plan's session */
		install_free(&g_inst);
		g_inst_plan = 0;
	}
	struct job *j = &g_job;
	buf_free(&j->progress);
	buf_free(&j->result);
	buf_free(&j->steps);
	free(j->address);
	free(j->login);
	free(j->folder);
	free(j->release);
	wipe(&j->password);
	su_values_free(&j->v);
	memset(j, 0, sizeof *j);
	j->id = g_next++;
	j->kind = kind;
	j->running = true;
	j->address = xstrdup(address);
	j->login = xstrdup(login);
	j->password = xstrdup(password ? password : "");
	j->folder = folder ? xstrdup(folder) : NULL;
	j->release = release && *release ? xstrdup(release) : NULL;
	if (v) {
		j->v = *v;                          /* the values move into the job */
		j->with_values = true;
	}
	j->show = show;
	int id = j->id;
	mutex_unlock(&g_mu);
	job_thread(j);
	return id;
}

int jobs_status(int id, struct buf *out)
{
	init();
	mutex_lock(&g_mu);
	struct job *j = &g_job;
	if (!j->id || j->id != id) {
		mutex_unlock(&g_mu);
		return -1;
	}
	char e[5000];
	strbuf sb;
	sb_init(&sb, e, sizeof e);
	omng_json_str(&sb, j->err);
	buf_reset(out);
	buf_printf(out, "{\"id\":%d,\"kind\":\"%s\",\"state\":\"%s\",\"rc\":", j->id, j->kind == JOB_BACKUP ? "backup"
		   : j->kind == JOB_SETUP ? "setup" : j->kind == JOB_INSTALL_PLAN ? "install_plan" : "install",
		   j->running ? "running" : "done");
	if (j->running)
		buf_adds(out, "null");
	else
		buf_printf(out, "%d", j->rc);
	buf_adds(out, ",\"error\":");
	if (!j->running && j->err[0] && sb_ok(&sb))
		buf_add(out, e, sb.len);
	else
		buf_adds(out, "null");
	buf_adds(out, ",\"live\":{\"steps\":[");
	buf_add(out, j->steps.p, j->steps.n);
	buf_adds(out, "],\"wait\":");
	if (j->running && j->waiting) {
		char a[700];
		strbuf sb2;
		sb_init(&sb2, a, sizeof a);
		omng_json_str(&sb2, j->wait_addr);
		buf_printf(out, "{\"address\":%.*s,\"elapsed_s\":%llu,\"limit_s\":%u}", sb_ok(&sb2) ? (int)sb2.len : 4,
			   sb_ok(&sb2) ? a : "null", (unsigned long long)((now_ms() - j->wait_since) / 1000), j->wait_limit);
	} else
		buf_adds(out, "null");
	buf_adds(out, "},\"progress\":[");
	buf_add(out, j->progress.p, j->progress.n);
	buf_printf(out, "],\"confirmable\":%s,\"result\":", !j->running && j->kind == JOB_INSTALL_PLAN && g_inst_plan == j->id
		   ? "true" : "false");
	size_t rn = j->result.n;
	while (rn && j->result.p[rn - 1] == '\n')
		rn--;
	if (!j->running && rn)
		buf_add(out, j->result.p, rn);
	else
		buf_adds(out, "null");
	buf_adds(out, "}\n");
	mutex_unlock(&g_mu);
	return 0;
}
