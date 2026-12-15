/* SPDX-License-Identifier: GPL-2.0-only */
#ifndef SFP_I2C_SW_JOIN_H
#define SFP_I2C_SW_JOIN_H

#define JOIN_WILD	2
#define JOIN_MORE	(-1)	/* feed another symbol */
#define JOIN_NOMATCH	(-4)
#define JOIN_AMBIG	(-5)

#ifndef JOIN_CONST
#define JOIN_CONST const
#endif
static JOIN_CONST unsigned char JP[9] = { 0, 1, 0, 1, 0, 0, 0, JOIN_WILD, JOIN_WILD };

struct join {
	unsigned char obs[10];
	unsigned int n, own, late;	/* own / late: bitmasks of alignments still consistent */
	unsigned int bits;
};

static unsigned short jt_own[10][2], jt_late[10][2];
static unsigned char jt_pref[10];	/* jt_pref[s] = JP[1..s-1] as bits: the part of the address byte alignment s never saw */

static inline void join_tables(void)
{
	unsigned int i, v, s;

	for (i = 0; i < 10; i++)
		for (v = 0; v < 2; v++) {
			unsigned short o = 0, l = 0;

			for (s = 0; s <= 8; s++) {
				if (s + i < 9 && (JP[s + i] == JOIN_WILD || JP[s + i] == v)) {
					o |= (unsigned short)(1u << s);
					l |= (unsigned short)(1u << s);
				} else if (s + i == 9 && v == 1) {
					l |= (unsigned short)(1u << s);	/* late: the unanswered ACK slot reads 1 */
				}
			}
			jt_own[i][v] = o;
			jt_late[i][v] = l;
		}
	for (s = 0; s < 10; s++) {
		unsigned int pf = 0;

		for (i = 1; i < s && i <= 8; i++)
			pf = (pf << 1) | (JP[i] == JOIN_WILD ? 0 : JP[i]);
		jt_pref[s] = (unsigned char)pf;
	}
}

static inline void join_take(struct join *j, int sym)
{
	unsigned int i = j->n, v = sym ? 1 : 0;

	j->obs[j->n++] = (unsigned char)v;
	j->bits = (j->bits << 1) | v;
	if (i < 10) {
		j->own &= jt_own[i][v];
		j->late &= jt_late[i][v];
	} else {
		j->own = j->late = 0;
	}
}

/* after join_init and after each fed symbol: the address byte, JOIN_MORE, or a refusal (the masks are already filtered) */
static inline int join_decide(struct join *j)
{
	unsigned int done, s;

	if (!j->own)
		return JOIN_NOMATCH;
	done = j->n <= 9 ? j->own & (1u << (9 - j->n)) : 0;	/* the alignment that has seen its whole byte now */
	if (!done)
		return j->n >= 9 ? JOIN_AMBIG : JOIN_MORE;
	if (j->own != done || j->late)
		return JOIN_AMBIG;
	s = 9 - j->n;			/* bits 1..8 of the byte: JP's prefix the alignment never saw, then the symbols seen */
	if (!s)
		return (int)(j->bits & 0xFF);
	return (int)(((unsigned int)jt_pref[s] << (9 - s)) | (j->bits & ((1u << (9 - s)) - 1)));
}

static inline int join_feed(struct join *j, int sym)
{
	join_take(j, sym);
	return join_decide(j);
}

/* entry_high: entry inside a high phase (sym = its SDA level); otherwise a low phase (sym ignored) */
static inline void join_init(struct join *j, int entry_high, int sym)
{
	j->n = 0;
	j->bits = 0;
	j->late = 0x1FCu;			/* t = 2..8 */
	if (entry_high) {
		j->own = sym ? 1u << 1 : 1u << 0;
		join_take(j, sym);
	} else {
		j->own = 1u << 1;
	}
}


#endif
