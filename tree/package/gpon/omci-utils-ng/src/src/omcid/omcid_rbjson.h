/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef OMCID_RBJSON_H
#define OMCID_RBJSON_H
#include "base/base.h"
#include "str/str.h"
#include "sysglue/omcid_rb.h"

#define OMCID_RBJSON_DEPTH 24u

struct omcid_rbjson {
	strbuf *sb;
	u32 depth;
	bool first[OMCID_RBJSON_DEPTH];
	bool array[OMCID_RBJSON_DEPTH];
	struct omcid_rb_ops ops;      /* .u = this */
};

/* start a builder on sb at its end: `after_member` = sb already holds a member of the enclosing object (the next one starts
 * with a comma), else the first value written is the first member. The members written go straight into the enclosing object
 * (the caller writes its braces, or opens a table). Returns &j->ops. */
const struct omcid_rb_ops *omcid_rbjson_init(struct omcid_rbjson *j, strbuf *sb, bool after_member);

/* The one array the daemon renders its status files into: omcid.json, persona.json and owner.json (in turn), the Service Map,
 * the TV document and the OLT ledger. Each writer renders into it up to ITS OWN document's bound (and checks at compile time
 * that the bound fits) and has written or refused its file before it returns. The writers all run from the main loop, one at a
 * time: none is called from inside another's render, its write or its log line, and no signal handler writes a document. */
#define OMCID_DOC_SCRATCH_MAX 155648u
extern char omcid_doc_scratch[OMCID_DOC_SCRATCH_MAX];

#endif
