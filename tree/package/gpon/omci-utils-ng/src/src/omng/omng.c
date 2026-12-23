/* SPDX-License-Identifier: GPL-2.0-only */
#define _GNU_SOURCE            /* program_invocation_name / _short_name (<errno.h>) */
#include <errno.h>
#include "base/base.h"
#include "str/str.h"
#include <string.h>
#include <stdio.h>

#define X(n) int omng_##n##_main(int argc, char **argv, char **envp);
OMNG_APPLETS
#undef X

static const struct applet {
	const char *name;
	int (*main)(int argc, char **argv, char **envp);
} applets[] = {
#define X(n) { #n, omng_##n##_main },
	OMNG_APPLETS
#undef X
};

static const struct applet *find(const char *name)
{
	for (u32 i = 0; i < ARRAY_LEN(applets); i++)
		if (str_eq(applets[i].name, name)) return &applets[i];
	return NULL;
}

static const char *base(const char *p)
{
	const char *s = p ? strrchr(p, '/') : NULL;
	return s ? s + 1 : p ? p : "";
}

/* every env write of this program refreshes the unit snapshot /etc/omci-ng/unit_env.snapshot (the copy
 * of the U-Boot environment a configuration backup carries) — src/common/omng_unitsnap.h, installed into omng_env.c's
 * omng_env_written_hook for whichever applet runs */
void omng_unitsnap_install_hook(void);
void omng_envdoc_install_hook(void);     /* … and renews /var/run/omci-ng/uboot_env.json (src/common/omng_envdoc.h) */

int main(int argc, char **argv, char **envp);
int main(int argc, char **argv, char **envp)
{
	omng_envdoc_install_hook();
	omng_unitsnap_install_hook();
	const struct applet *a = find(base(argv[0]));
	if (!a && argc > 1 && str_eq(base(argv[0]), OMNG_NAME) && (a = find(argv[1]))) {
		argc--;
		argv++;
		program_invocation_name = argv[0];          /* the applet's name is its program name (__progname, e.g. config_onu's log) */
		program_invocation_short_name = argv[0];
	}
	if (a) return a->main(argc, argv, envp);
	/* `omng --help` / `-h` / `--list`: the usage and the applet list on stdout, rc 0; `omng` alone, an unknown applet
	 * (named), or a link name that is no applet: on stderr, rc 2 (it was 127 for every one of them — busybox's code for a
	 * missing applet; platform.sh's probe `omng unit_env version` tests success only) */
	bool help = argc == 2 && str_eq(base(argv[0]), OMNG_NAME) &&
		    (str_eq(argv[1], "--help") || str_eq(argv[1], "-h") || str_eq(argv[1], "--list"));
	int fd = help ? 1 : 2;
	if (!help && argc > 1 && str_eq(base(argv[0]), OMNG_NAME))
		dprintf(2, OMNG_NAME ": unknown applet '%s'\n", argv[1]);
	else if (!help && !str_eq(base(argv[0]), OMNG_NAME))
		dprintf(2, OMNG_NAME ": '%s' is not an applet name\n", base(argv[0]));
	dprintf(fd, "usage: " OMNG_NAME " <applet> [args...]   (or call it by an applet's name; <applet> --help for its own)\n"
		    "applets:");
	for (u32 i = 0; i < ARRAY_LEN(applets); i++) dprintf(fd, " %s", applets[i].name);
	dprintf(fd, "\n");
	return help ? 0 : 2;
}
