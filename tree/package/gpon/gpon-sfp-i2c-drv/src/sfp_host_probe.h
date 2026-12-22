/* SPDX-License-Identifier: GPL-2.0-only OR BSD-2-Clause */
#ifndef SFP_HOST_PROBE_H
#define SFP_HOST_PROBE_H

#define HP_IDLE_US	1000u	/* both lines high this long before a START (interrupts on) */
#define HP_CONFIRM_US	50u	/* ... then this long more with interrupts off, and the START at once */
#define HP_IDLE_MAX_US	200000u	/* give up waiting for an idle bus after this (one try) */
#define HP_GAP_US	10000u	/* between tries */
#define HP_TRIES	8	/* census tries at most */
#define HP_NEED_NAK	3	/* clean NAKs for "free" */
#define HP_NEED_ACK	2	/* ACKs for "occupied" */
#define HP_A0_TRIES	3	/* attempts at reading an occupied 0x50's bytes 0-255 */
#define HP_HALF_US	5u	/* half an SCL period: ~100 kHz at most */
#define HP_STRETCH_US	1000u
#define HP_HOLD_MAX_US	25000u	/* a clock held past HP_STRETCH_US is waited for this long more (SMBus's 25 ms clock-low limit) */

enum hp_verdict { HP_UNKNOWN = 0, HP_FREE, HP_OCCUPIED };

struct hp_result {
	int ran;			/* the census ran (the module sets it) */
	unsigned char verdict[2];	/* enum hp_verdict, [0] = 0x50, [1] = 0x51 */
	unsigned char acks[2], naks[2];	/* the answers counted */
	unsigned char tries;		/* census tries used */
	unsigned char lost;		/* tries that lost arbitration */
	unsigned char busy;		/* tries that found no idle bus */
	unsigned char stuck;		/* a device held SCL: the census stopped */
	unsigned char holds;		/* holds of SCL past HP_STRETCH_US (the one that stopped the census included) */
	unsigned char hold_open;	/* the longest hold was still on when the census stopped waiting for it */
	unsigned char hold_sda_low;	/* SDA read low when a hold was found (a device drives SDA as well as the clock) */
	unsigned long hold_us;		/* the longest hold, from our release of SCL (at least this long when hold_open) */
	unsigned char nodrive;
	unsigned char a0_read;		/* 1: a0[] holds the device at 0x50's bytes 0-255 */
	unsigned char a0[256];
};

enum { HP_OK = 0, HP_E_LOST = -1, HP_E_STUCK = -2, HP_E_BUSY = -3, HP_E_NODRIVE = -4 };

static inline const char *hp_verdict_name(int v)
{
	return v == HP_FREE ? "free" : v == HP_OCCUPIED ? "occupied" : "unknown";
}

/* one clock with our SDA already set: SCL released and seen high, SDA judged AT ONCE (bit_rel: we released it, so low = another
 * master), then held high HP_HALF_US — SCL falling early is another master's clock. *sda_out = SDA as first seen high. */
static int hp_clock(void *c, int bit_rel, int *sda_out)
{
	unsigned long t0 = HP_NOW(c);
	int sd;

	HP_SCL(c, 1);
	while (!HP_GET_SCL(c))
		if (HP_NOW(c) - t0 > HP_STRETCH_US)
			return HP_E_STUCK;
	sd = !!HP_GET_SDA(c);
	if (bit_rel && !sd)
		return HP_E_LOST;
	t0 = HP_NOW(c);
	while (HP_NOW(c) - t0 < HP_HALF_US) {
		if (!HP_GET_SCL(c))
			return HP_E_LOST;
		if (bit_rel && !HP_GET_SDA(c))
			return HP_E_LOST;
	}
	if (sda_out)
		*sda_out = sd;
	return HP_OK;
}

static int hp_scl_high(void *c)
{
	unsigned long t0 = HP_NOW(c);

	HP_SCL(c, 1);
	while (!HP_GET_SCL(c))
		if (HP_NOW(c) - t0 > HP_STRETCH_US)
			return HP_E_STUCK;
	HP_DELAY(c, HP_HALF_US);
	return HP_OK;
}

static void hp_release(void *c)
{
	HP_SDA(c, 1);
	HP_SCL(c, 1);
}

/* both lines high for HP_IDLE_US without a break, then HP_CONFIRM_US more with interrupts OFF, within HP_IDLE_MAX_US. HP_OK
 * returns with interrupts OFF: the caller's START follows at once (hp_begin) */
static int hp_wait_idle(void *c)
{
	unsigned long t0 = HP_NOW(c), since = t0, off_at = 0;
	int fresh = 0, off = 0;

	for (;;) {
		unsigned long t = HP_NOW(c);

		if (!HP_GET_SDA(c) || !HP_GET_SCL(c)) {
			if (off) {
				HP_IRQ_ON(c);
				off = 0;
			}
			if (t - t0 > HP_IDLE_MAX_US)
				return HP_E_BUSY;
			HP_DELAY(c, 1000);	/* not idle: look again in a millisecond, asleep meanwhile */
			fresh = 1;
			continue;
		}
		if (fresh) {			/* idle counts from this look on, never across the sleep */
			since = t;
			fresh = 0;
		}
		if (!off && t - since >= HP_IDLE_US) {
			HP_IRQ_OFF(c);		/* the confirmation and the START are one piece */
			off = 1;
			off_at = HP_NOW(c);
			continue;
		}
		if (off && t - off_at >= HP_CONFIRM_US)
			return HP_OK;		/* interrupts still off */
		if (!off && t - t0 > HP_IDLE_MAX_US)
			return HP_E_BUSY;
		HP_DELAY(c, 1);
	}
}

/* a repeated START (entered with SCL low, inside our own transaction) */
static int hp_rstart(void *c)
{
	int r;

	HP_SDA(c, 1);
	HP_DELAY(c, HP_HALF_US);
	r = hp_scl_high(c);
	if (r)
		return r;
	if (!HP_GET_SDA(c))
		return HP_E_LOST;	/* someone else holds SDA */
	HP_SDA(c, 0);
	HP_DELAY(c, HP_HALF_US);
	HP_SCL(c, 0);
	HP_DELAY(c, HP_HALF_US);
	return HP_OK;
}

/* a transaction's beginning: its own idle wait, then the START from inside the wait's interrupts-off confirmation;
 * interrupts back on once SCL is low. Then the START is read back at the pad — SDA low under a high SCL, then SCL low */
static __attribute__((__noinline__)) int hp_begin(void *c)	/* never inlined: its interrupt mask keeps its own name */
{
	int r = hp_wait_idle(c);

	if (r)
		return r;
	HP_SDA(c, 0);
	HP_DELAY(c, HP_HALF_US);
	r = HP_GET_SDA(c) ? HP_E_NODRIVE : HP_OK;	/* SDA high while we drive it low: the drive did not arrive */
	HP_SCL(c, 0);
	HP_IRQ_ON(c);
	HP_DELAY(c, HP_HALF_US);
	if (!r && HP_GET_SCL(c))
		r = HP_E_NODRIVE;	/* our drive did not reach the wires: nothing this census reads would be evidence */
	return r;
}

/* one bit out (SCL low on entry and exit); a released 1 read back low = arbitration lost */
static int hp_tx_bit(void *c, int bit)
{
	int r;

	HP_SDA(c, bit);
	HP_DELAY(c, HP_HALF_US);
	r = hp_clock(c, bit, NULL);	/* judged as SCL rises, and through our high time */
	if (r)
		return r;
	HP_SCL(c, 0);
	return HP_OK;
}

/* one bit in (SDA released; SCL low on entry and exit) */
static int hp_rx_bit(void *c, int *bit)
{
	int r;

	HP_SDA(c, 1);
	HP_DELAY(c, HP_HALF_US);
	r = hp_clock(c, 0, bit);	/* the slave's bit as SCL rises; SCL falling early = another master */
	if (r)
		return r;
	HP_SCL(c, 0);
	return HP_OK;
}

/* a byte out, then the ACK clock: *ack = 1 when the slave pulled SDA low */
static int hp_tx_byte(void *c, unsigned int v, int *ack)
{
	int i, r, b = 1;

	for (i = 7; i >= 0; i--) {
		r = hp_tx_bit(c, (v >> i) & 1);
		if (r)
			return r;
	}
	r = hp_rx_bit(c, &b);
	*ack = !b;
	return r;
}

/* a byte in, then our ACK (more = 1) or NACK */
static int hp_rx_byte(void *c, unsigned char *v, int more)
{
	int i, r, b = 1;
	unsigned int x = 0;

	for (i = 0; i < 8; i++) {
		r = hp_rx_bit(c, &b);
		if (r)
			return r;
		x = (x << 1) | (unsigned int)b;
	}
	*v = (unsigned char)x;
	return hp_tx_bit(c, !more);
}

/* STOP (entered with SCL low): SDA low, SCL high, SDA high — SDA must then read high */
static int hp_stop(void *c)
{
	int r;

	HP_SDA(c, 0);
	HP_DELAY(c, HP_HALF_US);
	r = hp_scl_high(c);
	if (r)
		return r;
	HP_SDA(c, 1);
	HP_DELAY(c, HP_HALF_US);
	return HP_GET_SDA(c) ? HP_OK : HP_E_LOST;
}

/* the census question for one address: address+R, one byte, NACK, STOP; *ack = it answered */
static int hp_addr(void *c, unsigned int a, int *ack)
{
	unsigned char dummy;
	int r;

	*ack = 0;
	r = hp_begin(c);
	if (!r)
		r = hp_tx_byte(c, (a << 1) | 1, ack);
	if (!r && *ack)
		r = hp_rx_byte(c, &dummy, 0);
	if (r)
		return r;
	return hp_stop(c);
}

/* 32 bytes from offset `off` at 0x50 by a random read; *ok = all of it answered */
static int hp_read32(void *c, unsigned int off, unsigned char *buf, int *ok)
{
	int r, k = 0, i;

	*ok = 0;
	r = hp_begin(c);
	if (!r)
		r = hp_tx_byte(c, 0x50 << 1, &k);
	if (!r && k)
		r = hp_tx_byte(c, off, &k);	/* the offset: sets the pointer, programs nothing */
	if (!r && k)
		r = hp_rstart(c);
	if (!r && k)
		r = hp_tx_byte(c, (0x50 << 1) | 1, &k);
	for (i = 0; !r && k && i < 32; i++)
		r = hp_rx_byte(c, &buf[i], i < 31);
	if (r)
		return r;
	*ok = k;
	return hp_stop(c);
}

static void hp_decide(struct hp_result *res, int n)
{
	if (res->acks[n] >= HP_NEED_ACK)
		res->verdict[n] = HP_OCCUPIED;
	else if (!res->acks[n] && res->naks[n] >= HP_NEED_NAK)
		res->verdict[n] = HP_FREE;
}

/* a clock held past HP_STRETCH_US (HP_E_STUCK; both our lines already released): wait up to HP_HOLD_MAX_US more for SCL, and
 * record the hold -> 1 let go (another device's stretch), 0 still held (the census stops) */
static int hp_hold(void *c, struct hp_result *res)
{
	unsigned long t0 = HP_NOW(c), held;
	int open = 0;

	if (!HP_GET_SDA(c))
		res->hold_sda_low = 1;
	while (!HP_GET_SCL(c)) {
		if (HP_NOW(c) - t0 >= HP_HOLD_MAX_US) {
			open = 1;
			break;
		}
		HP_DELAY(c, 1000);	/* interrupts on: asleep between looks */
	}
	held = HP_STRETCH_US + (HP_NOW(c) - t0);
	if (res->holds < 255)
		res->holds++;
	if (held > res->hold_us) {
		res->hold_us = held;
		res->hold_open = (unsigned char)open;
	}
	return !open;
}

/* the whole measurement */
static void hp_probe(void *c, struct hp_result *res)
{
	int t, n;

	res->verdict[0] = res->verdict[1] = HP_UNKNOWN;
	res->acks[0] = res->acks[1] = res->naks[0] = res->naks[1] = 0;
	res->tries = res->lost = res->busy = res->stuck = res->nodrive = res->a0_read = 0;
	res->holds = res->hold_open = res->hold_sda_low = 0;
	res->hold_us = 0;
	hp_release(c);
	for (t = 0; t < HP_TRIES && (res->verdict[0] == HP_UNKNOWN || res->verdict[1] == HP_UNKNOWN); t++) {
		int r = HP_OK;

		if (t)
			HP_DELAY(c, HP_GAP_US);	/* longer than a 24Cxx write cycle */
		res->tries++;
		{
			int ack[2] = { 0, 0 }, asked[2] = { 0, 0 };

			for (n = 0; n < 2 && !r; n++) {
				if (res->verdict[n] != HP_UNKNOWN)
					continue;
				r = hp_addr(c, 0x50 + n, &ack[n]);	/* each question after its own idle wait */
				asked[n] = !r;
			}
			hp_release(c);
			if (r == HP_E_STUCK) {
				if (hp_hold(c, res))
					continue;	/* let go: this try counts for nothing */
				res->stuck = 1;
				return;
			}
			if (r == HP_E_NODRIVE) {	/* not measured — every verdict unknown, the answers counted dropped */
				res->nodrive = 1;
				res->verdict[0] = res->verdict[1] = HP_UNKNOWN;
				return;
			}
			if (r == HP_E_BUSY) {		/* never idle: this try counts for nothing */
				res->busy++;
				continue;
			}
			if (r) {			/* another master: this try counts for nothing */
				res->lost++;
				continue;
			}
			for (n = 0; n < 2; n++)
				if (asked[n]) {
					if (ack[n])
						res->acks[n]++;
					else
						res->naks[n]++;
					hp_decide(res, n);
				}
		}
	}
	if (res->verdict[0] != HP_OCCUPIED)
		return;
	for (t = 0; t < HP_A0_TRIES && !res->a0_read; t++) {
		int r = HP_OK, ok = 1;
		unsigned int off;

		HP_DELAY(c, HP_GAP_US);
		for (off = 0; off < 256 && !r && ok; off += 32)
			r = hp_read32(c, off, &res->a0[off], &ok);	/* each read after its own idle wait */
		hp_release(c);
		if (r == HP_E_STUCK) {
			if (hp_hold(c, res))
				continue;	/* let go: this attempt read nothing */
			res->stuck = 1;
			return;
		}
		if (r == HP_E_NODRIVE) {
			res->nodrive = 1;
			return;
		}
		res->a0_read = !r && ok;
	}
}

#ifdef HP_WP

#define HP_W_PAGE	8u	/* the chip's write page: 8 bytes, aligned */
#define HP_W_PAGES_MAX	11	/* pages per call at most (the six vendor fields, byte 12 and both checksums need 11) */
#define HP_W_TRIES	8	/* attempts per page, the first included */
#define HP_W_READY_US	20000u	/* the chip's write cycle at most: asked this long after a page before giving up */
#define HP_AWAY_US	15u	/* a gap between two looks of one clock-high phase longer than this: this thread was away */

enum { HP_E_AWAY = -5, HP_E_DATA_NAK = -6, HP_E_ABSENT = -7, HP_E_NOT_READY = -8, HP_E_WP = -9 };

enum hp_w_code {
	HP_W_OK = 0,		/* written, read back equal to the target */
	HP_W_SAME,		/* nothing to write (no transaction) */
	HP_W_MASK,		/* refused: a byte outside `allow` differs (no transaction) */
	HP_W_TOO_MANY,		/* refused: more than HP_W_PAGES_MAX pages differ (no transaction) */
	HP_W_WP_OFF,		/* the write-protect input did not follow to "allowed" */
	HP_W_ABSENT,		/* nothing answered 0x50 for HP_W_READY_US */
	HP_W_NOT_READY,		/* the chip answered, then not again within HP_W_READY_US of a page */
	HP_W_DATA_NAK,		/* the chip did not acknowledge the offset or a data byte */
	HP_W_LOST,		/* HP_W_TRIES attempts at one page all lost to another master or to this thread being away */
	HP_W_BUSY,		/* the bus never idle for HP_IDLE_MAX_US */
	HP_W_STUCK,		/* a device held the clock */
	HP_W_NODRIVE,		/* our START did not reach the wires */
	HP_W_UNCHANGED,		/* sent and acknowledged, but the chip still holds `old`: nothing was stored */
	HP_W_VERIFY,		/* sent, but the chip holds bytes other than the target */
	HP_W_UNREAD,		/* sent, but the chip could not be read back */
	HP_W_WP_ON,		/* the write-protect input did not follow back to "refused" */
	HP_W_NCODES
};

struct hp_w_result {
	int code;			/* enum hp_w_code */
	int bad_page;			/* the first page that failed (chip offset / 8), or -1 */
	unsigned char ok;		/* 1: the chip holds the target (HP_W_OK, or HP_W_SAME) */
	unsigned char pages;		/* pages written: sent, and the chip answered again after storing them */
	unsigned char retries;		/* page attempts made again after a loss */
	unsigned char lost;		/* losses to another master while writing (each one raised write protection) */
	unsigned char away;		/* losses because this thread was away in a clock-high phase (idem) */
	unsigned char rd_lost;		/* losses during the read-back (write protection already on) */
	unsigned short polls;		/* readiness polls sent after a page's STOP */
	unsigned char read_ok;		/* 1: chip[] holds the chip's bytes 0-255 as read back */
	unsigned char chip[256];
};

/* the one line a user reads for each result */
static inline const char *hp_w_reason(int code)
{
	static const char *const s[HP_W_NCODES] = {
		[HP_W_OK] = "written: the module's memory chip now holds the new values",
		[HP_W_SAME] = "nothing to write: the module's memory chip already holds these values",
		[HP_W_MASK] = "not written: the change includes bytes that may not be edited",
		[HP_W_TOO_MANY] = "not written: too many changes at once",
		[HP_W_WP_OFF] = "not written: the memory chip's write protection could not be switched off",
		[HP_W_ABSENT] = "not written: no memory chip answered",
		[HP_W_NOT_READY] = "stopped: the memory chip did not answer again after storing a part",
		[HP_W_DATA_NAK] = "stopped: the memory chip refused the new values",
		[HP_W_LOST] = "stopped: the router kept using the connection at the same time; try again",
		[HP_W_BUSY] = "stopped: the connection to the router never became quiet; try again",
		[HP_W_STUCK] = "stopped: something is holding the connection to the router",
		[HP_W_NODRIVE] = "stopped: the module could not drive the connection to the memory chip",
		[HP_W_UNCHANGED] = "not stored: the memory chip kept its old values (it may be write-protected)",
		[HP_W_VERIFY] = "failed: the memory chip holds different values than the ones written",
		[HP_W_UNREAD] = "unknown: the memory chip could not be read back after the write",
		[HP_W_WP_ON] = "warning: the memory chip's write protection could not be switched back on",
	};

	return code >= 0 && code < HP_W_NCODES ? s[code] : "unknown result";
}

struct hp_w {
	void *c;
	struct hp_w_result *res;
	unsigned long last;		/* the previous look's time stamp */
	int acked;			/* the chip has answered its address in this call */
	int began;			/* a transaction has begun: the read-back runs */
	int wp_fail;			/* write protection did not come on after a loss */
};

/* a look's time stamp, taken after the lines are read: nonzero = more than HP_AWAY_US since the previous look */
static int hp_w_tick(struct hp_w *w)
{
	unsigned long t = HP_NOW(w->c);
	int away = t - w->last > HP_AWAY_US;

	w->last = t;
	return away;
}

static int hp_w_high(struct hp_w *w, int judge, int *sda)
{
	void *c = w->c;
	unsigned long t0;
	int scl, sd;

	w->last = t0 = HP_NOW(c);
	HP_SCL(c, 1);
	for (;;) {
		scl = !!HP_GET_SCL(c);
		sd = !!HP_GET_SDA(c);
		if (hp_w_tick(w))
			return HP_E_AWAY;
		if (scl)
			break;
		if (w->last - t0 > HP_STRETCH_US)
			return HP_E_STUCK;
	}
	if (judge && !sd)
		return HP_E_LOST;
	if (sda)
		*sda = sd;
	t0 = w->last;
	while (w->last - t0 < HP_HALF_US) {
		scl = !!HP_GET_SCL(c);
		sd = !!HP_GET_SDA(c);
		if (hp_w_tick(w))
			return HP_E_AWAY;
		if (!scl || (judge && !sd))
			return HP_E_LOST;
	}
	return HP_OK;
}

/* one clock with our SDA already set; the edge that ends the high phase follows the last look at once, and a late edge (this
 * thread away between that look and the edge) is a loss: it may have landed inside another master's transfer */
static int hp_w_clock(struct hp_w *w, int bit_rel, int *sda)
{
	int r = hp_w_high(w, bit_rel, sda);

	if (r)
		return r;
	HP_SCL(w->c, 0);
	return hp_w_tick(w) ? HP_E_AWAY : HP_OK;
}

/* a byte out (SCL low on entry and exit), then the ACK clock: *ack = 1 when the chip pulled SDA low */
static int hp_w_tx_byte(struct hp_w *w, unsigned int v, int *ack)
{
	int i, r, b = 1;

	for (i = 7; i >= 0; i--) {
		HP_SDA(w->c, (v >> i) & 1);	/* our clock is low: SDA is ours to change */
		HP_DELAY(w->c, HP_HALF_US);
		r = hp_w_clock(w, (v >> i) & 1, NULL);
		if (r)
			return r;
	}
	HP_SDA(w->c, 1);
	HP_DELAY(w->c, HP_HALF_US);
	r = hp_w_clock(w, 0, &b);
	*ack = !b;
	return r;
}

/* THE STOP'S RELEASE, with interrupts off from its last look to the release — the write half's one interrupt mask. Our SDA is
 * held low under a high clock, so a master that does not check the bus can clock bits into the chip unseen while this thread is
 * away, and the release is the STOP that would store them. Look (the gap since the previous look, SCL still high) and release are
 * one piece, so the thread cannot be away between them; a gap that came before the mask is seen by this look and is a loss
 * (write protection then goes on before the release: hp_w_lost). The span: one pad read, one time stamp, one line release.
 * Never inlined: the mask keeps this function's own name */
static __attribute__((__noinline__)) int hp_stop_masked(struct hp_w *w)
{
	int scl, away;

	HP_IRQ_OFF(w->c);
	scl = !!HP_GET_SCL(w->c);
	away = hp_w_tick(w);
	if (away || !scl) {
		HP_IRQ_ON(w->c);
		return away ? HP_E_AWAY : HP_E_LOST;
	}
	HP_SDA(w->c, 1);
	HP_IRQ_ON(w->c);
	return HP_OK;
}

/* STOP (entered with SCL low): SDA low, the clock high and held, SDA released in hp_stop_masked. It was a STOP only if both
 * lines then read high at every look for HP_HALF_US: while we hold SDA low another master can pull it low unseen and then take
 * the clock, and SDA read high later on (its next 1) proves nothing — the chip would still be in our transfer, taking that
 * master's bits into the page */
static int hp_w_stop(struct hp_w *w)
{
	unsigned long t0;
	int r, scl, sda;

	HP_SDA(w->c, 0);
	HP_DELAY(w->c, HP_HALF_US);
	r = hp_w_high(w, 0, NULL);
	if (r)
		return r;
	r = hp_stop_masked(w);		/* the last look and the SDA release: one piece */
	if (r)
		return r;
	t0 = w->last;
	do {
		scl = !!HP_GET_SCL(w->c);
		sda = !!HP_GET_SDA(w->c);
		if (hp_w_tick(w))
			return HP_E_AWAY;
		if (!scl || !sda)
			return HP_E_LOST;
	} while (w->last - t0 < HP_HALF_US);
	return HP_OK;
}

/* a loss: write protection on, then both lines released at once — no STOP, no further edge */
static void hp_w_lost(struct hp_w *w, int r)
{
	if (HP_WP(w->c, 1))
		w->wp_fail = 1;
	hp_release(w->c);
	if (r == HP_E_AWAY)
		w->res->away++;
	else
		w->res->lost++;
}

/* with write protection on (after a loss, or for the read-back): both lines high for HP_IDLE_US without a break, so any other
 * master's transfer is over. A gap between looks restarts the count. A chip left holding SDA low — its ACK, or a 0 it was
 * sending, when a transfer was abandoned under a high clock — holds it until the clock falls, and no master moves a clock it
 * does not own: once SDA has been low under a high, motionless SCL for HP_IDLE_US, up to nine clock pulses let it go (the chip
 * stores nothing of what they clock in: protection is on). No interrupt mask: hp_begin follows, with its own idle wait */
static int hp_w_quiet(void *c)
{
	unsigned long t0 = HP_NOW(c), prev = t0, since = t0, held = t0;
	int fresh = 1, hfresh = 1, k, r;

	for (;;) {
		int sda = !!HP_GET_SDA(c), scl = !!HP_GET_SCL(c);
		unsigned long t = HP_NOW(c);
		int gap = t - prev > HP_AWAY_US;

		prev = t;
		if (t - t0 > HP_IDLE_MAX_US)
			return HP_E_BUSY;
		if (sda && scl && !gap) {
			hfresh = 1;
			if (fresh) {
				since = t;
				fresh = 0;
			}
			if (t - since >= HP_IDLE_US)
				return HP_OK;
			HP_DELAY(c, 1);
			continue;
		}
		fresh = 1;
		if (!sda && scl && !gap) {		/* SDA held under a high clock: is anything moving? */
			if (hfresh) {
				held = t;
				hfresh = 0;
			}
			if (t - held >= HP_IDLE_US) {	/* nothing for HP_IDLE_US: a chip holds it — clock it free */
				for (k = 0; k < 9 && !HP_GET_SDA(c); k++) {
					HP_SCL(c, 0);
					HP_DELAY(c, HP_HALF_US);
					r = hp_scl_high(c);
					if (r)
						return r;
				}
				hfresh = 1;
				prev = HP_NOW(c);
				continue;
			}
			HP_DELAY(c, 1);
			continue;
		}
		hfresh = 1;
		HP_DELAY(c, 1000);			/* busy: look again in a millisecond, asleep meanwhile */
		prev = HP_NOW(c);
	}
}

/* a byte in from the chip, then our NACK (SDA released, so low there = another master); SCL low on entry and exit */
static int hp_w_rx_nack(struct hp_w *w)
{
	int i, r, b;

	HP_SDA(w->c, 1);
	for (i = 0; i < 9; i++) {
		HP_DELAY(w->c, HP_HALF_US);
		r = hp_w_clock(w, i == 8, &b);
		if (r)
			return r;
	}
	return HP_OK;
}

/* START (after the census's idle wait) and the chip's address, repeated while nothing answers — the chip is busy storing a page —
 * for at most HP_W_READY_US. HP_OK = the chip answered; our transfer is open, SCL low.
 * poll = the readiness poll: the address with READ, then one byte and NACK. A chip that answered a WRITE address takes whatever
 * follows as an offset and data, and a STOP then stores it — so a poll never leaves the chip in a write: had another master
 * clocked bits in just before our STOP (our thread away between the last look and the STOP), they would land in any page */
static int hp_w_open(struct hp_w *w, int poll)
{
	void *c = w->c;
	unsigned long t0 = HP_NOW(c);
	int r, ack = 0;

	for (;;) {
		if (poll)
			w->res->polls++;
		r = hp_begin(c);
		if (r != HP_E_BUSY)
			w->began = 1;
		if (r)
			return r;
		r = hp_w_tx_byte(w, (0x50 << 1) | (poll ? 1 : 0), &ack);
		if (!r && ack && poll)
			r = hp_w_rx_nack(w);
		if (r)
			return r;
		if (ack) {
			w->acked = 1;
			return HP_OK;
		}
		r = hp_w_stop(w);
		if (r)
			return r;
		if (HP_NOW(c) - t0 > HP_W_READY_US)
			return w->acked ? HP_E_NOT_READY : HP_E_ABSENT;
	}
}

/* one attempt at the page at `off`: its 8 bytes in one transaction, then the chip polled until it answers again */
static int hp_w_page(struct hp_w *w, unsigned int off, const unsigned char *b)
{
	int r, i, ack = 0;

	r = hp_w_open(w, 0);
	if (r)
		return r;
	r = hp_w_tx_byte(w, off, &ack);
	for (i = 0; !r && ack && i < (int)HP_W_PAGE; i++)
		r = hp_w_tx_byte(w, b[i], &ack);
	if (r)
		return r;
	if (!ack)
		return HP_E_DATA_NAK;	/* no STOP: the caller handles it as a loss first (hp_chip_write) */
	r = hp_w_stop(w);
	if (r)
		return r;
	r = hp_w_open(w, 1);	/* the readiness poll: the chip answers again once the page is stored */
	if (r)
		return r;
	return hp_w_stop(w);
}

static int hp_w_code_of(int r)
{
	switch (r) {
	case HP_E_WP:		return HP_W_WP_OFF;
	case HP_E_ABSENT:	return HP_W_ABSENT;
	case HP_E_NOT_READY:	return HP_W_NOT_READY;
	case HP_E_DATA_NAK:	return HP_W_DATA_NAK;
	case HP_E_BUSY:		return HP_W_BUSY;
	case HP_E_STUCK:	return HP_W_STUCK;
	case HP_E_NODRIVE:	return HP_W_NODRIVE;
	default:		return HP_W_LOST;
	}
}

/* all 256 bytes read back with the census's reader (write protection on), and judged against the target */
static int hp_w_readback(struct hp_w *w, const unsigned char *old, const unsigned char *target, int code)
{
	struct hp_w_result *res = w->res;
	int t, i, same_t = 1, same_o = 1;

	for (t = 0; t < HP_A0_TRIES && !res->read_ok; t++) {
		int r = HP_OK, ok = 1;
		unsigned int off;

		if (t)
			HP_DELAY(w->c, HP_GAP_US);
		r = hp_w_quiet(w->c);		/* a chip left holding SDA by a lost transfer is let go first */
		if (r == HP_E_STUCK)
			break;
		r = HP_OK;
		for (off = 0; off < 256 && !r && ok; off += 32)
			r = hp_read32(w->c, off, &res->chip[off], &ok);
		hp_release(w->c);
		if (r == HP_E_LOST)
			res->rd_lost++;
		if (r == HP_E_STUCK || r == HP_E_NODRIVE)
			break;
		res->read_ok = !r && ok;
	}
	if (!res->read_ok)
		return code == HP_W_OK ? HP_W_UNREAD : code;
	for (i = 0; i < 256; i++) {
		same_t &= res->chip[i] == target[i];
		same_o &= res->chip[i] == old[i];
	}
	if (code != HP_W_OK || same_t)
		return code;
	return same_o ? HP_W_UNCHANGED : HP_W_VERIFY;
}

static int hp_chip_write(void *c, const unsigned char *old, const unsigned char *target, const unsigned char *allow,
			 struct hp_w_result *res)
{
	struct hp_w w;
	unsigned int todo = 0, p;
	int i, n = 0, code = HP_W_OK;

	w.c = c;
	w.res = res;
	w.last = 0;
	w.acked = w.began = w.wp_fail = 0;
	res->bad_page = -1;
	res->ok = res->pages = res->retries = res->lost = res->away = res->rd_lost = res->read_ok = 0;
	res->polls = 0;
	/* the refusals: before any bit */
	for (i = 0; i < 256; i++) {
		if (old[i] == target[i])
			continue;
		if (!(allow[i >> 3] & (1u << (i & 7)))) {
			code = HP_W_MASK;
			res->bad_page = i / HP_W_PAGE;
			goto out;
		}
		todo |= 1u << (i / HP_W_PAGE);
	}
	for (p = 0; p < 256 / HP_W_PAGE; p++)
		n += (todo >> p) & 1;
	if (n > HP_W_PAGES_MAX) {
		code = HP_W_TOO_MANY;
		goto out;
	}
	if (!n) {
		code = HP_W_SAME;
		goto out;
	}
	hp_release(c);
	for (p = 0; p < 256 / HP_W_PAGE && code == HP_W_OK; p++) {
		int t, r = HP_OK, nak = 0;

		if (!((todo >> p) & 1))
			continue;
		for (t = 0; t < HP_W_TRIES; t++) {
			if (t) {
				res->retries++;
				r = hp_w_quiet(c);	/* the other transfer over before protection comes off */
				if (r)
					break;
			}
			if (HP_WP(c, 0)) {
				r = HP_E_WP;
				break;
			}
			r = hp_w_page(&w, p * HP_W_PAGE, target + p * HP_W_PAGE);
			if (r == HP_E_DATA_NAK && !nak++)
				r = HP_E_LOST;	/* a chip that answered its address does not refuse a byte unless protected — or
						 * another master's bits were mixed into ours: the first NAK of a page is a loss */
			if (r != HP_E_LOST && r != HP_E_AWAY)
				break;
			hp_w_lost(&w, r);
			if (w.wp_fail)
				break;
		}
		if (r == HP_OK) {
			res->pages++;
			continue;
		}
		hp_release(c);
		code = w.wp_fail ? HP_W_WP_ON : hp_w_code_of(r);
		res->bad_page = (int)p;
	}
out:
	if (HP_WP(c, 1))		/* exactly once on every path */
		code = HP_W_WP_ON;
	if (w.began)
		code = hp_w_readback(&w, old, target, code);
	res->code = code;
	res->ok = code == HP_W_OK || code == HP_W_SAME;
	return code;
}

#endif /* HP_WP */

#endif
