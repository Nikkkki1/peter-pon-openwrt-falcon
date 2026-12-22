/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef LIB_JSON_H
#define LIB_JSON_H

#include "base/base.h"
#include "str/str.h"

struct jv { const char *p; u32 n; };
/* the span of the value starting at p (whitespace skipped first); n 0 = not a value */
struct jv jv_at(const char *p, const char *end);
/* the value at a dotted path ("omcid.mib_state.gen", an array index as a number: "timeline.0.state"); false when absent */
bool jv_get(struct jv doc, const char *path, struct jv *out);
bool jv_is_null(struct jv v);
bool jv_is(struct jv v, char c);                 /* the value's first byte: '{' '[' '"' 't' 'f' 'n' or a digit / '-' */
/* a string value unescaped into out (every \uXXXX its character's UTF-8 bytes, a surrogate pair one four-byte character:
 * jv_esc_utf8); false when not a string (out untouched), too long, or an escape that is no character (a lone surrogate):
 * then out holds the characters before that point, terminated */
bool jv_str(struct jv v, char *out, u32 cap);
/* ONE reading of an escaped character, shared by every reader (jv_str, common/omng_ubus.c omng_json_member_str): p = the four
 * hex digits after "\u", end = where the text stops; the character's UTF-8 bytes into b -> their count (1-4), *used = the
 * characters read after the "\u" (4, or 10 for a surrogate pair); 0 = no character (a hex digit missing, a lone surrogate) */
u32 jv_esc_utf8(const char *p, const char *end, char b[4], u32 *used);
/* a string member that is BYTES carried as characters (every character below U+0100 is the byte of its number — the writer's
 * convention, src/sfp_i2c/sfp_daemon.c json_esc): its bytes into out (no NUL added; a NUL byte is a byte) -> their count, -1 =
 * not a string, a character at or above U+0100 (not a byte string), or more than cap bytes. TEXT is jv_str's */
long jv_bytes(struct jv v, u8 *out, u32 cap);
bool jv_s64(struct jv v, s64 *x);                /* an integer in the s64 range (a fraction / exponent is cut); other text false */
bool jv_bool(struct jv v, bool *b);
/* iteration over an array's elements or an object's members (key: the key's string span, quotes included) */
struct jit { const char *p, *end; bool obj, first; };
bool jit_start(struct jv v, struct jit *it);
bool jit_next(struct jit *it, struct jv *key, struct jv *val);
u32 jv_count(struct jv arr);
/* convenience: a value at path of doc as s64 / string / bool, with a default */
s64 jv_get_s64(struct jv doc, const char *path, s64 def);
bool jv_get_str(struct jv doc, const char *path, char *out, u32 cap);
/* append a value's raw text (it is JSON already) */
void jv_put(strbuf *sb, struct jv v);
/* p[0..n) is exactly ONE JSON text by RFC 8259 (blanks around it allowed; strict where jv_at is lax: UTF-8, escapes, numbers,
 * literals), nested at most maxdepth deep, and (container) an object or an array: *out = the value without the blanks */
bool jv_strict(const char *p, u32 n, u32 maxdepth, bool container, struct jv *out);

#endif
