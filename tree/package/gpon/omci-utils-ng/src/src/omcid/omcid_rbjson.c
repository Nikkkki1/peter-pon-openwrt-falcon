/* SPDX-License-Identifier: GPL-2.0-only */
/* omcid_rbjson.c — struct omcid_rb_ops as compact JSON text (omcid_rbjson.h). */
#include "omcid_rbjson.h"
#include "omng_status.h"
#include <string.h>

char omcid_doc_scratch[OMCID_DOC_SCRATCH_MAX];

static void sep(struct omcid_rbjson *j, const char *name)
{
	if (!j->first[j->depth])
		sb_putc(j->sb, ',');
	j->first[j->depth] = false;
	if (name && !j->array[j->depth])
		omng_json_key(j->sb, name);
}

static void open_(void *u, const char *name, bool arr)
{
	struct omcid_rbjson *j = u;
	sep(j, name);
	sb_putc(j->sb, arr ? '[' : '{');
	if (j->depth + 1u >= OMCID_RBJSON_DEPTH) {
		j->sb->overflow = true;          /* deeper than any document of ours: refused, never a corrupt text */
		return;
	}
	j->depth++;
	j->first[j->depth] = true;
	j->array[j->depth] = arr;
}

static void close_(void *u)
{
	struct omcid_rbjson *j = u;
	sb_putc(j->sb, j->array[j->depth] ? ']' : '}');
	if (j->depth)
		j->depth--;
}

static void table_open(void *u, const char *n) { open_(u, n, false); }
static void array_open(void *u, const char *n) { open_(u, n, true); }

static void v_u32(void *u, const char *n, uint32_t v)
{
	sep(u, n);
	sb_putu(((struct omcid_rbjson *)u)->sb, v);
}

static void v_s32(void *u, const char *n, int32_t v)
{
	sep(u, n);
	sb_printf(((struct omcid_rbjson *)u)->sb, "%d", (int)v);
}

static void v_u64(void *u, const char *n, uint64_t v)
{
	sep(u, n);
	sb_putu64(((struct omcid_rbjson *)u)->sb, v);
}

static void v_bool(void *u, const char *n, bool v)
{
	sep(u, n);
	sb_puts(((struct omcid_rbjson *)u)->sb, v ? "true" : "false");
}

static void v_str(void *u, const char *n, const char *s)
{
	sep(u, n);
	omng_json_str(((struct omcid_rbjson *)u)->sb, s ? s : "");
}

static void v_hex(void *u, const char *n, const uint8_t *p, uint32_t len)
{
	static const char d[] = "0123456789abcdef";
	strbuf *sb = ((struct omcid_rbjson *)u)->sb;
	sep(u, n);
	sb_putc(sb, '"');
	for (uint32_t i = 0; i < len; i++) {
		sb_putc(sb, d[p[i] >> 4]);
		sb_putc(sb, d[p[i] & 15u]);
	}
	sb_putc(sb, '"');
}

static void v_null(void *u, const char *n)
{
	sep(u, n);
	sb_puts(((struct omcid_rbjson *)u)->sb, "null");
}

static uint32_t v_size(void *u) { return ((struct omcid_rbjson *)u)->sb->len; }

static void v_mark(void *u, struct omcid_rb_mark *m)
{
	struct omcid_rbjson *j = u;
	m->len = j->sb->len;
	m->depth = j->depth;
	m->first = j->first[j->depth];
}

static void v_rewind(void *u, const struct omcid_rb_mark *m)
{
	struct omcid_rbjson *j = u;
	if (m->len <= j->sb->len) {
		j->sb->len = m->len;
		if (j->sb->cap)
			j->sb->buf[m->len < j->sb->cap ? m->len : j->sb->cap - 1u] = 0;
	}
	j->depth = m->depth < OMCID_RBJSON_DEPTH ? m->depth : 0u;
	j->first[j->depth] = m->first != 0;
}

const struct omcid_rb_ops *omcid_rbjson_init(struct omcid_rbjson *j, strbuf *sb, bool after_member)
{
	memset(j, 0, sizeof *j);
	j->sb = sb;
	j->first[0] = !after_member;
	j->ops.u = j;
	j->ops.table_open = table_open;
	j->ops.table_close = close_;
	j->ops.array_open = array_open;
	j->ops.array_close = close_;
	j->ops.u32 = v_u32;
	j->ops.s32 = v_s32;
	j->ops.u64 = v_u64;
	j->ops.boolean = v_bool;
	j->ops.str = v_str;
	j->ops.hex = v_hex;
	j->ops.null = v_null;
	j->ops.size = v_size;
	j->ops.mark = v_mark;
	j->ops.rewind = v_rewind;
	return &j->ops;
}
