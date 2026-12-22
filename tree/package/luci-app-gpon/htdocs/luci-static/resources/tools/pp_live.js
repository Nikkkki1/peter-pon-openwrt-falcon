// SPDX-License-Identifier: Apache-2.0
'use strict';
'require baseclass';
'require rpc';


const FAST_CAP = 300, SLOW_CAP = 1440, SLOW_PERIOD = 60000, BACKOFF_MAX = 30000;
const FAST_PERIOD_MAX = 10000;                 /* the longest period ever taken from an answer (a FAST one) */
const WINDOWS = { '5m': 300000, '1h': 3600000, '24h': 86400000 };

function Ring(cap) {
	this.cap = cap;
	this.clear();
}

Ring.prototype.clear = function() {
	this.seq = [];
	this.t = [];
	this.gap = [];
	this.m = {};
	this.last = null;
};

Ring.prototype.size = function() {
	return this.seq.length;
};

/* RAW mode: one document's text -> { tool, pid, s: its section } | null */
function rawSection(txt) {
	let d;
	try {
		d = JSON.parse(txt);
	}
	catch (e) {
		return null;
	}
	const s = d && d.schema === 'omci-ng/1' && typeof d.tool === 'string' ? d[d.tool] : null;
	return (s && typeof s.seq === 'number' && Array.isArray(s.t) && s.m && typeof s.m === 'object') ? { tool: d.tool, pid: d.pid, s: s } : null;
}

/* append the samples of section s with lo < seq < hi to out { seq0, t, m } (ids missing on either side are nulls) */
function rawPick(s, lo, hi, out) {
	const n = s.t.length, s0 = s.seq - n + 1, i0 = Math.max(0, lo - s0 + 1), i1 = Math.min(n, hi - s0);
	if (i0 >= i1)
		return;
	const had = out.t.length;
	if (out.seq0 === null)
		out.seq0 = s0 + i0;
	for (const id in s.m)
		if (!out.m[id])
			out.m[id] = new Array(had).fill(null);
	for (let i = i0; i < i1; i++)
		out.t.push(s.t[i]);
	for (const id in out.m) {
		const col = Array.isArray(s.m[id]) && s.m[id].length === n ? s.m[id] : null;
		for (let i = i0; i < i1; i++)
			out.m[id].push(col ? col[i] : null);
	}
}

function rawToObject(r, since, slowSince) {
	const fast = { seq0: null, t: [], m: {} };
	let slow = null, top = since, peak = null, sb = null, stop = slowSince;
	(r.docs || []).forEach(function(txt) {
		const d = typeof txt === 'string' ? rawSection(txt) : null;
		if (!d || (typeof r.pid === 'number' && d.pid !== r.pid))
			return;
		if (d.s.peak && Array.isArray(d.s.peak.id))
			peak = d.s.peak;                                /* the newest document's since-boot peaks win */
		if (d.tool === 'live') {
			rawPick(d.s, top, d.s.seq + 1, fast);           /* the ring first, then the tail: never an overlap */
			if (fast.seq0 !== null)
				top = fast.seq0 + fast.t.length - 1;
		}
		else if (d.tool === 'live_slow') {
			if (!sb)
				sb = { seq0: null, t: [], m: {} };
			rawPick(d.s, stop, d.s.seq + 1, sb);
			if (sb.seq0 !== null)
				stop = sb.seq0 + sb.t.length - 1;
			slow = { seq: Math.max(d.s.seq, slow ? slow.seq : d.s.seq), seq0: sb.seq0 === null ? d.s.seq + 1 : sb.seq0,
				period_ms: d.s.period_ms, t: sb.t, m: sb.m };
		}
	});
	if (fast.seq0 === null)
		fast.seq0 = (typeof r.seq === 'number' ? r.seq : 0) + 1;
	return { seq: r.seq, tier: r.tier, period_ms: r.period_ms, pid: r.pid, inv_seq: r.inv_seq, fast: fast, slow: slow, peak: peak,
		slowMore: r.slow_more === true };
}

/* block = { seq0, t: [...], m: { id: [...] } } -> { added, gap } */
Ring.prototype.merge = function(b) {
	const out = { added: 0, gap: false };
	if (!b || !Array.isArray(b.t) || b.t.length === 0 || typeof b.seq0 !== 'number')
		return out;
	const ids = Object.keys(b.m || {});
	for (let i = 0; i < b.t.length; i++) {
		const s = b.seq0 + i;
		if (this.last !== null && s <= this.last)
			continue;                                       /* overlap */
		const g = this.last !== null && s > this.last + 1;
		if (g)
			out.gap = true;
		const n = this.seq.length;
		this.seq.push(s);
		this.t.push(b.t[i]);
		this.gap.push(g);
		for (let k = 0; k < ids.length; k++) {
			if (!this.m[ids[k]]) {
				this.m[ids[k]] = [];
				for (let j = 0; j < n; j++)
					this.m[ids[k]].push(null);
			}
		}
		for (const id in this.m) {
			const a = b.m && b.m[id];
			const v = a ? a[i] : null;
			this.m[id].push(typeof v === 'number' && isFinite(v) ? v : null);
		}
		this.last = s;
		out.added++;
	}
	const over = this.seq.length - this.cap;
	if (over > 0) {
		this.seq.splice(0, over);
		this.t.splice(0, over);
		this.gap.splice(0, over);
		for (const id in this.m)
			this.m[id].splice(0, over);
	}
	return out;
};

function newest(b) {
	return (b && typeof b.seq0 === 'number' && Array.isArray(b.t) && b.t.length) ? b.seq0 + b.t.length - 1 : null;
}

function create(o) {
	o = o || {};
	const call = o.call;
	const callInventory = o.callInventory;
	const now = o.now || function() { return Date.now(); };
	const setTimer = o.setTimer || function(f, ms) { return window.setTimeout(f, ms); };
	const clearTimer = o.clearTimer || function(h) { window.clearTimeout(h); };
	const doc = o.doc || (typeof document !== 'undefined' ? document : null);
	const auto = o.auto !== false;
	const pageKey = typeof o.pageKey === 'function' ? o.pageKey : null;

	const fast = new Ring(FAST_CAP), slow = new Ring(SLOW_CAP);
	const subs = [];
	let timer = null, inflight = null, errors = 0, userPaused = false, lastSlowAt = null;
	let period = 1000, slowPeriod = SLOW_PERIOD, tier = null, offset = null, inv = null, invSeq = null, invBusy = false, pid = null, peaks = {};
	/* newestHeld: the FAST ring holds a newest-only answer's sample, not the daemon's ring; invSeen: an inv_seq a poll saw while
	 * no subscriber could read the inventory */
	let newestHeld = false, invSeen = null;
	/* inflightSlow: the request in flight reads SLOW; slowSoon: a subscriber needs SLOW now, the next request goes at once */
	let inflightSlow = false, slowSoon = false;
	const st = { requests: 0, errors: 0, resets: 0, slowRequests: 0, gaps: 0, newestRequests: 0, refills: 0, lastDelay: null, lastError: null };

	function hidden() {
		return !!(doc && doc.hidden);
	}

	function prune() {
		if (!pageKey)
			return;
		const k = pageKey();
		for (let i = subs.length - 1; i >= 0; i--)
			if (subs[i].page !== k)
				subs.splice(i, 1);
	}

	/* does a window of win ms read SLOW points? Longer than the FAST ring holds (ringFor), or a FAST ring that does not reach
	 * back far enough: history() takes the part older than its first sample from SLOW, SLOW_PERIOD / 2 apart from it. An empty
	 * FAST ring is decided at the next tick, when its first answer is in. */
	function needSlow(win) {
		const n = fast.size();
		if (win > FAST_CAP * period)
			return true;
		return n > 0 && fast.t[n - 1] - fast.t[0] < win - SLOW_PERIOD / 2;
	}

	function wants(s) {
		if (s.opts.slow)
			return true;
		const w = typeof s.opts.window === 'function' ? s.opts.window() : s.opts.window;
		return typeof w === 'number' && needSlow(w);
	}

	function wantSlow() {
		return subs.some(wants);
	}

	function slowDue() {
		return lastSlowAt === null || now() - lastSlowAt >= slowPeriod;
	}

	/* a subscriber needs SLOW now: ask at once (after the request in flight, if one is) -> true while a SLOW read is due or
	 * on its way */
	function askSlow() {
		if (!wantSlow())
			return false;
		if (inflight && inflightSlow)
			return true;
		if (!slowDue())
			return false;
		if (inflight)
			slowSoon = true;
		else if (auto && !userPaused && !hidden())
			tick();
		return true;
	}

	/* a subscriber that reads more than the newest sample (history, inventory) */
	function wantMore() {
		return subs.some(function(s) { return !s.opts.newest; });
	}

	function newestOnly() {
		return subs.length > 0 && !wantMore();
	}

	function pollEvery() {
		let m = null;
		for (let i = 0; i < subs.length; i++) {
			const e = +(subs[i].opts && subs[i].opts.every) || 0;
			m = (m === null) ? e : Math.min(m, e);
		}
		return Math.min(Math.max(period, m || 0), 8000);
	}

	function notify(ev) {
		prune();
		subs.slice().forEach(function(s) {
			try {
				s.cb(api, ev);
			}
			catch (e) {
				if (window.console) console.error(e);
			}
		});
	}

	function stop() {
		if (timer !== null) {
			clearTimer(timer);
			timer = null;
		}
	}

	function schedule(ms) {
		stop();
		st.lastDelay = ms;
		if (!auto || !subs.length || userPaused || hidden())
			return;
		timer = setTimer(function() { timer = null; tick(); }, ms);
	}

	function fail(err) {
		errors++;
		st.errors++;
		st.lastError = String(err && err.message || err);
		notify({ type: 'error', error: st.lastError, errors: errors });
		return Math.min(period * Math.pow(2, errors), BACKOFF_MAX);
	}

	function fetchInventory() {
		if (!callInventory || invBusy)
			return;
		invBusy = true;
		Promise.resolve().then(callInventory).then(function(r) {
			invBusy = false;
			if (r && typeof r === 'object' && !r.error) {
				inv = r;
				notify({ type: 'inventory', inventory: r });
			}
			else
				invSeq = null;                              /* try again at the next change or tick */
		}, function() {
			invBusy = false;
			invSeq = null;
		});
	}

	/* the FAST block of a good answer into the ring. q.newest: a newest-only answer — its sample REPLACES the ring (when newer
	 * than the one held), or nothing at all once a subscriber wants more (the caller asks again at once); q.refill: the ring
	 * asked again from scratch, which replaces the newest-only sample */
	function mergeFast(b, q) {
		if (q.newest) {
			if (wantMore() || newest(b) === null)
				return { added: 0, gap: false };
			fast.clear();
			newestHeld = true;
		}
		else if (q.refill) {
			fast.clear();
			newestHeld = false;
			st.refills++;
		}
		return fast.merge(b);
	}

	function handle(r, since, slowSince, q) {
		if (!r || typeof r !== 'object' || r.error)
			return fail(r && r.error ? r.error : 'no answer');
		if (!Array.isArray(r.docs))
			return fail('not a live answer');
		r = rawToObject(r, since, slowSince);
		prune();
		errors = 0;
		if (r.peak && Array.isArray(r.peak.id)) {
			const pk = {};
			r.peak.id.forEach(function(id, i) {
				pk[id] = { v: (r.peak.v || [])[i], t_ms: (r.peak.t_ms || [])[i], win_ms: (r.peak.win_ms || [])[i] };
			});
			peaks = pk;
		}
		if (r.tier === 'fast' && typeof r.period_ms === 'number' && r.period_ms >= 250 && r.period_ms <= FAST_PERIOD_MAX)
			period = r.period_ms;
		else if (period > FAST_PERIOD_MAX)
			period = 1000;
		tier = r.tier || tier;
		let reset = false, again = false;
		/* a seq below the newest held: omci_ngd restarted (its FAST numbering starts again) */
		const top = typeof r.seq === 'number' ? r.seq : newest(r.fast);
		const pidChanged = typeof r.pid === 'number' && pid !== null && r.pid !== pid;
		if (typeof r.pid === 'number')
			pid = r.pid;
		if ((fast.last !== null && top !== null && top < fast.last) || (pidChanged && fast.last !== null)) {
			fast.clear();
			offset = null;
			reset = true;
			again = true;           /* the answer was cut at the OLD since: ask again at once for everything the daemon has */
			st.resets++;
		}
		if (q.newest && wantMore())
			again = true;           /* asked for the newest sample only, and a subscriber now wants the ring: ask for it now */
		const f = again ? { added: 0, gap: false } : mergeFast(r.fast, q);
		let s = { added: 0, gap: false };
		if (r.slow && typeof r.slow === 'object') {
			const sn = typeof r.slow.seq === 'number' ? r.slow.seq : newest(r.slow);
			let slowAgain = false;
			if (slow.last !== null && sn !== null && sn < slow.last) {
				slow.clear();
				reset = true;
				slowAgain = again = true;
			}
			s = slow.merge(r.slow);
			/* an answer that ended inside the SLOW ring (rpcd's bounds, slow_more): the rest is asked at the next ordinary poll,
			 * from the newest SLOW sample now held — only while this one added samples, so a part that does not move waits the
			 * minute as before instead of asking at every poll */
			lastSlowAt = slowAgain || (r.slowMore && s.added > 0) ? null : now();
			if (typeof r.slow.period_ms === 'number' && r.slow.period_ms >= 1000)
				slowPeriod = r.slow.period_ms;
		}
		if (f.gap || s.gap)
			st.gaps++;
		const tn = fast.size() ? fast.t[fast.size() - 1] : (slow.size() ? slow.t[slow.size() - 1] : null);
		if (tn !== null && (f.added || (s.added && !fast.size()))) {
			const obs = now() - tn;
			offset = (offset === null || obs < offset) ? obs : offset;
		}
		if (typeof r.inv_seq === 'number' && r.inv_seq !== invSeq) {
			if (wantMore()) {
				invSeq = r.inv_seq;
				fetchInventory();
			}
			else
				invSeen = r.inv_seq;    /* fetched when a subscriber that can read it comes (subscribe) */
		}
		if (reset)
			notify({ type: 'reset' });
		notify({ type: 'data', fast: f.added, slow: s.added, gap: f.gap || s.gap, reset: reset, slowRead: !!q.slow });
		return again ? 0 : pollEvery();
	}

	function tick() {
		if (inflight)
			return inflight;
		stop();
		prune();
		if (!subs.length)
			return Promise.resolve();
		const ws = wantSlow() && slowDue();
		/* q.newest: live_get without `since` (undefined: rpc.js leaves it out of the request), the answer's samples newer than the
		 * one held kept (pick); q.refill: the ring held a newest-only sample and a subscriber now wants the ring; q.slow: SLOW read */
		const q = { newest: newestOnly(), refill: false, slow: ws };
		q.refill = !q.newest && newestHeld;
		const since = q.newest ? undefined : (fast.last === null || q.refill) ? -1 : fast.last;
		const pick = q.newest ? (fast.last === null ? -1 : fast.last) : since;
		st.requests++;
		if (ws)
			st.slowRequests++;
		if (q.newest)
			st.newestRequests++;
		const slowSince = ws && slow.last !== null ? slow.last : 0;
		inflightSlow = ws;
		slowSoon = false;
		inflight = Promise.resolve().then(function() { return call(since, ws, slowSince); })
			/* a throw inside handle() must not strand `inflight` (the poller would stop for the page's life): .catch(fail) */
			.then(function(r) { return handle(r, pick, slowSince, q); }, fail).catch(fail).then(function(delay) {
			inflight = null;
			inflightSlow = false;
			/* a subscriber needed SLOW while this request was out: the next one goes now (a backoff stays a backoff) */
			schedule(slowSoon && !errors ? 0 : delay);
		});
		return inflight;
	}

	function onVisibility() {
		if (hidden())
			stop();
		else if (subs.length && !userPaused && !inflight)
			tick();
	}

	if (doc && doc.addEventListener)
		doc.addEventListener('visibilitychange', onVisibility);

	function wall(t) {
		return t + (offset === null ? now() - t : offset);
	}

	function ringFor(win) {
		return (fast.size() && win <= FAST_CAP * period) ? fast : (slow.size() ? slow : fast);
	}

	function history(id, w) {
		const win = typeof w === 'number' ? w : (WINDOWS[w] || WINDOWS['5m']);
		const ring = ringFor(win);
		const per = ring === fast ? period : slowPeriod;
		const out = { t: [], v: [], g: [], tier: ring === fast ? 'fast' : 'slow', period: per, start: null, end: null };
		const n = ring.size();
		if (!n)
			return out;
		const end = wall(ring.t[n - 1]);
		const start = end - win;
		out.start = start;
		out.end = end;
		/* 5 min opened before the FAST ring filled: the older part comes from SLOW (60 s steps) */
		if (ring === fast && slow.size() && wall(fast.t[0]) > start) {
			const sv = slow.m[id] || [];
			for (let i = 0; i < slow.size(); i++) {
				const tw = wall(slow.t[i]);
				if (tw >= start && tw < wall(fast.t[0]) - SLOW_PERIOD / 2) {
					out.t.push(tw);
					out.v.push(sv[i] === undefined ? null : sv[i]);
					out.g.push(false);
				}
			}
			if (out.t.length) {
				out.t.push((out.t[out.t.length - 1] + wall(fast.t[0])) / 2);
				out.v.push(null);
				out.g.push(true);
			}
		}
		const a = ring.m[id] || [];
		for (let i = 0; i < n; i++) {
			const tw = wall(ring.t[i]);
			if (tw < start)
				continue;
			if (i > 0 && out.t.length && (ring.gap[i] || ring.t[i] - ring.t[i - 1] > per * 2.5)) {
				out.t.push((wall(ring.t[i - 1]) + tw) / 2);    /* a gap is a null between the two samples */
				out.v.push(null);
				out.g.push(true);
			}
			out.t.push(tw);
			out.v.push(a[i] === undefined ? null : a[i]);
			out.g.push(false);
		}
		return out;
	}

	function latest(id) {
		const ring = fast.size() ? fast : slow;
		const n = ring.size();
		if (!n)
			return null;
		const a = ring.m[id];
		return { v: a ? a[n - 1] : null, t: wall(ring.t[n - 1]), seq: ring.seq[n - 1], tier: ring === fast ? 'fast' : 'slow' };
	}

	const api = {
		subscribe: function(ids, cb, opts) {
			prune();
			const s = { ids: [].concat(ids || []), cb: cb, opts: opts || {}, page: pageKey ? pageKey() : null };
			subs.push(s);
			if (wants(s) && !slow.size())
				lastSlowAt = null;                          /* the next tick asks for SLOW */
			const more = !s.opts.newest;
			if (more && invSeen !== null && invSeen !== invSeq) {
				invSeq = invSeen;                           /* the inventory a newest-only poll saw changing: now */
				fetchInventory();
			}
			invSeen = more ? null : invSeen;
			const free = !inflight && !userPaused && !hidden() && auto;
			if (free && (subs.length === 1 || (more && newestHeld)))
				tick();                                     /* the first subscriber, or the ring asked for again at once */
			else if (fast.size() || slow.size())
				try { cb(api, { type: 'data', fast: 0, slow: 0, gap: false, reset: false }); } catch (e) {}
			const off = function() {
				const i = subs.indexOf(s);
				if (i >= 0)
					subs.splice(i, 1);
				if (!subs.length)
					stop();
			};
			off.alive = function() { return subs.indexOf(s) >= 0; };   /* false once dropped (by off() or by a page change) */
			return off;
		},
		tick: tick,
		demand: function() { prune(); return askSlow(); },
		history: history,
		latest: latest,
		inventory: function() { return inv; },
		peaks: function() { return peaks; },
		wall: wall,
		period: function() { return period; },
		tier: function() { return tier; },
		pause: function() { userPaused = true; stop(); },
		resume: function() { userPaused = false; if (!inflight) tick(); },
		paused: function() { return userPaused; },
		pending: function() { return timer !== null; },
		stats: function() {
			return Object.assign({ fast: fast.size(), slow: slow.size(), since: fast.last, slowLast: slow.last, backoff: errors,
				period: period, subscribers: subs.length, offset: offset, newestHeld: newestHeld }, st);
		},
		destroy: function() {
			stop();
			subs.length = 0;
			if (doc && doc.removeEventListener)
				doc.removeEventListener('visibilitychange', onVisibility);
		}
	};
	return api;
}

let pagePoller = null;

function page() {
	if (!pagePoller) {
		const callLive = rpc.declare({ object: 'luci.gpon', method: 'live_get', params: [ 'since', 'slow', 'slow_since' ] });
		const callInv = rpc.declare({ object: 'luci.gpon', method: 'inventory_get' });
		pagePoller = create({ call: callLive, callInventory: callInv,
			pageKey: function() { return (L.env && L.env.dispatchpath || []).join('/'); } });
	}
	return pagePoller;
}

return baseclass.extend({
	create: create,
	rawToObject: rawToObject,
	page: page
});
