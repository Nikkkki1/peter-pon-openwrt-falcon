/* SPDX-License-Identifier: GPL-2.0-only */
#include "ocal.h"
#include <stdlib.h>   /* strtol, strtoul, strtoll, strtoull, strtod */
#include <string.h>

static bool is_sp(char c) { return c == ' ' || c == '\t'; }

bool oc_is_help(const char *p_cmd)
{
	static const char *const help[] = { "-h", "--help", "/h", "-?", 0 };
	if (!p_cmd) return false;
	for (int i = 0; help[i]; i++) {
		const char *pos = strstr(p_cmd, help[i]);
		if (!pos) continue;
		if (pos > p_cmd) continue;                 /* only when it is the first argument */
		char after = pos[strlen(help[i])];
		if (after == ' ' || after == '\t' || after == '\n' || after == 0)
			return true;
	}
	return false;
}

int oc_sscanf(const char *buf, const char *fmt, ...)
{
	va_list ap;
	const char *p, *a;
	const char *s = buf;
	int ret = 0, mode = 32, base = 0, array_cnt = 0, i;
	long string_width = 0;

	va_start(ap, fmt);
	if (!s) { va_end(ap); return 0; }

	for (p = fmt; *p; p++) {
		if (*p != '%') continue;
		if (!s) break;
		while (*s == ' ' || *s == '\t') s++;
		if (*s == 0) break;

		if (p[1] >= '0' && p[1] <= '9') {
			char *ptr;
			if (*++p == '0') break;                /* lib_cli: a leading 0 width aborts */
			string_width = strtol(p, &ptr, 10);
			p = ptr;
			a = 0;
			array_cnt = 0;
		} else {
			switch (*++p) {
			case 0: goto done;
			case 'b': mode = 8;  p++; break;
			case 'h': mode = 16; p++; break;
			case 'l':
				mode = 32; p++;
				if (*p == 'l') { mode = 64; p++; }
				break;
			default: mode = 32; break;
			}
			switch (*p) {
			case 'd': case 'i': case 'u': base = 0; break;
			case 'x': base = 16; break;
			default: break;
			}
			a = p + 1;
			array_cnt = 1;
			if (*a == '[') {
				a++;
				if (*a) {
					array_cnt = (int)(char)strtol(a, 0, 10);
					if (array_cnt > 256) array_cnt = 0;
					while (*a && *a != ']') a++;
				}
			}
		}

		switch (*p) {
		case 0: goto done;
		case 's': {
			char *r = va_arg(ap, char *);
			if (r) {
				const char *q = s;
				while (*q && is_sp(*q)) q++;
				if (*q) {
					if (string_width == 0) string_width = (long)strlen(q);
					while (string_width > 0 && *q) {
						if (*q != ' ' && *q != '\t' && *q != '\n' && *q != '\r')
							*r++ = *q++;
						else
							break;
						string_width--;
					}
					s = q;
					*r = 0;
					ret++;
				}
			}
			break;
		}
		case '[': {
			/* lib_cli scanset %N[set] / %N[^set] (ocal's cfg_set uses "%64[^\n]" for a value up to the
			 * line end). Leading whitespace was already skipped above, as for every conversion. */
			const char *setp = p + 1;
			bool neg = false;
			if (*setp == '^') { neg = true; setp++; }
			const char *set_start = setp;
			while (*setp && *setp != ']') setp++;       /* setp -> ']' or NUL */
			char *r = va_arg(ap, char *);
			if (r) {
				const char *q = s;
				if (string_width == 0) string_width = (long)strlen(q);
				while (string_width > 0 && *q) {
					bool in = false;
					for (const char *x = set_start; x < setp; x++)
						if (*x == *q) { in = true; break; }
					if (neg == in) break;       /* ^set: stop on a set member; set: stop on a non-member */
					*r++ = *q++;
					string_width--;
				}
				s = q;
				*r = 0;
				ret++;
			}
			p = (*setp == ']') ? setp : setp - 1;       /* leave p at ']'; the for-loop p++ steps past it */
			break;
		}
		case 'f': {
			if (mode == 32) {
				float *f = va_arg(ap, float *);
				if (f) {
					for (i = 0; i < array_cnt; i++) {
						char *ptr = 0;
						f[i] = (float)strtod(s, &ptr);
						s = ptr;
					}
					ret++;
				}
			}
			break;
		}
		case 'd': case 'i': {
			if (mode == 8)  { char *v = va_arg(ap, char *);  if (v) { for (i=0;i<array_cnt;i++){char*e=0; v[i]=(char)strtol(s,&e,base); s=e;} ret++; } }
			else if (mode == 16) { short *v = va_arg(ap, short *); if (v) { for (i=0;i<array_cnt;i++){char*e=0; v[i]=(short)strtol(s,&e,base); s=e;} ret++; } }
			else if (mode == 32) { int *v = va_arg(ap, int *);     if (v) { for (i=0;i<array_cnt;i++){char*e=0; v[i]=(int)strtol(s,&e,base); s=e;} ret++; } }
			else                 { long long *v = va_arg(ap, long long *); if (v) { for (i=0;i<array_cnt;i++){char*e=0; v[i]=strtoll(s,&e,base); s=e;} ret++; } }
			break;
		}
		case 'u': case 'x': {
			if (mode == 8)  { unsigned char *v = va_arg(ap, unsigned char *);  if (v) { for (i=0;i<array_cnt;i++){char*e=0; v[i]=(unsigned char)strtoul(s,&e,base); s=e;} ret++; } }
			else if (mode == 16) { unsigned short *v = va_arg(ap, unsigned short *); if (v) { for (i=0;i<array_cnt;i++){char*e=0; v[i]=(unsigned short)strtoul(s,&e,base); s=e;} ret++; } }
			else if (mode == 32) { unsigned int *v = va_arg(ap, unsigned int *);     if (v) { for (i=0;i<array_cnt;i++){char*e=0; v[i]=(unsigned int)strtoul(s,&e,base); s=e;} ret++; } }
			else                 { unsigned long long *v = va_arg(ap, unsigned long long *); if (v) { for (i=0;i<array_cnt;i++){char*e=0; v[i]=strtoull(s,&e,base); s=e;} ret++; } }
			break;
		}
		default: break;
		}
		if (array_cnt > 1) p = a;
	}
done:
	va_end(ap);
	return ret;
}
