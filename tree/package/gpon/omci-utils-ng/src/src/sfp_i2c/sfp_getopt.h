/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef SFP_GETOPT_H
#define SFP_GETOPT_H

#include "base/base.h"

struct sfp_option { const char *name; int has_arg; int val; };   /* has_arg: 0 no, 1 required, 2 optional */
struct sfp_getopt {
	int optind;
	char *optarg;
	char *nextchar;
	int first_nonopt, last_nonopt;
	bool require_order, posixly;
	void (*err)(void *ctx, const char *msg, u32 len);                /* stderr writer (NULL = silent) */
	void *ctx;
};
void sfp_getopt_init(struct sfp_getopt *g, bool posixly_correct);
int sfp_getopt_long(struct sfp_getopt *g, int argc, char **argv, const char *optstring,
		    const struct sfp_option *longopts);

#endif
