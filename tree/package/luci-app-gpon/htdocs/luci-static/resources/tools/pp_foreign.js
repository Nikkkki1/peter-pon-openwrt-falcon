// SPDX-License-Identifier: Apache-2.0
'use strict';
'require baseclass';


const MAX_FRAMES = 4096;                 /* what one foreign session hands the unit (RP's ingest cap: keep the two equal) */
const UP_NOTIFY = [ 16, 17, 27 ], DOWN_NOAR = [ 20 ];

const CRC = (function() {
	const t = new Array(256);
	for (let i = 0; i < 256; i++) {
		let c = i << 24;
		for (let k = 0; k < 8; k++)
			c = (c & 0x80000000) ? ((c << 1) ^ 0x04C11DB7) : (c << 1);
		t[i] = c >>> 0;
	}
	return t;
})();

/* the baseline MIC: CRC-32 (AAL5) of bytes 0-43 */
function mic(b) {
	let c = 0xFFFFFFFF;
	for (let i = 0; i < 44; i++)
		c = ((c << 8) ^ CRC[((c >>> 24) ^ b[i]) & 0xff]) >>> 0;
	return (c ^ 0xFFFFFFFF) >>> 0;
}

function hex(b) {
	let s = '';
	for (let i = 0; i < b.length; i++)
		s += (b[i] < 16 ? '0' : '') + b[i].toString(16);
	return s;
}

function unhex(s) {
	const b = new Uint8Array(s.length >> 1);
	for (let i = 0; i < b.length; i++)
		b[i] = parseInt(s.substr(2 * i, 2), 16);
	return b;
}

/* 'olt' (a request, AR) | 'ont' (an answer, AK; an alarm / AVC / test result) | null — the message type alone */
function dirOf(b) {
	const ar = b[2] & 0x40, ak = b[2] & 0x20, mt = b[2] & 0x1f;
	if (ar && !ak) return 'olt';
	if (ak && !ar) return 'ont';
	if (!ar && !ak)
		return UP_NOTIFY.indexOf(mt) >= 0 ? 'ont' : DOWN_NOAR.indexOf(mt) >= 0 ? 'olt' : null;
	return null;
}

function text(bytes) {
	let s = '';
	for (let i = 0; i < bytes.length; i += 8192)
		s += String.fromCharCode.apply(null, bytes.subarray(i, i + 8192));
	return s;                            /* latin-1, as the converters read their logs */
}

/* ------------------------------------------------------------------------------------------------------- pcap / pcapng */
function pcapFrames(d) {
	const v = new DataView(d.buffer, d.byteOffset, d.byteLength), out = [];
	const m = v.getUint32(0, false);
	if (m == 0xa1b2c3d4 || m == 0xd4c3b2a1 || m == 0xa1b23c4d || m == 0x4d3cb2a1) {
		const le = m == 0xd4c3b2a1 || m == 0x4d3cb2a1, lt = v.getUint32(20, le) & 0xffff;
		for (let off = 24; off + 16 <= d.length; ) {
			const cl = v.getUint32(off + 8, le);
			out.push([ lt, d.subarray(off + 16, off + 16 + cl) ]);
			off += 16 + cl;
		}
		return out;
	}
	let le = true, ifs = [];
	for (let off = 0; off + 12 <= d.length; ) {
		if (v.getUint32(off, false) == 0x0a0d0d0a) {
			le = v.getUint32(off + 8, false) == 0x4d3c2b1a;
			ifs = [];
		}
		const bt = v.getUint32(off, le), bl = v.getUint32(off + 4, le);
		if (bl < 12 || off + bl > d.length)
			throw new Error('a pcapng block at byte ' + off + ' runs past the file');   /* the converter refuses the capture */
		if (bt == 1)
			ifs.push(v.getUint16(off + 8, le));
		else if (bt == 6) {
			const id = v.getUint32(off + 8, le), cl = v.getUint32(off + 20, le);
			out.push([ id < ifs.length ? ifs[id] : 1, d.subarray(off + 28, off + 28 + cl) ]);
		}
		else if (bt == 3)
			out.push([ ifs.length ? ifs[0] : 1, d.subarray(off + 12, off + 12 + Math.min(v.getUint32(off + 8, le), bl - 16)) ]);
		off += bl;
	}
	return out;
}

function isCapture(d) {
	if (d.length < 24)
		return false;
	const m = new DataView(d.buffer, d.byteOffset, 4).getUint32(0, false);
	return m == 0xa1b2c3d4 || m == 0xd4c3b2a1 || m == 0xa1b23c4d || m == 0x4d3cb2a1 || m == 0x0a0d0d0a;
}

function readPcap(d, r) {
	let fr;
	try { fr = pcapFrames(d); }
	catch (e) { r.notes.push(e.message + ': not read'); return; }
	for (const [ lt, f ] of fr) {
		if (lt != 1 || f.length < 14) { r.skipped++; continue; }
		let p = 14, et = (f[12] << 8) | f[13];
		if (et == 0x8100 && f.length >= 18) { et = (f[16] << 8) | f[17]; p = 18; }
		if (et != 0x88b5) { r.skipped++; continue; }
		const msg = f.subarray(p), src = text(f.subarray(6, 12));
		if (msg.length < 44 || msg[3] != 0x0a) { r.skipped++; continue; }   /* extended, short or not OMCI */
		const dir = src == '\x02\x00\x00OLT' ? 'olt' : src == '\x02\x00\x00ONU' ? 'ont' : dirOf(msg);
		if (dir == null) { r.skipped++; continue; }                        /* undecided: the converter writes none */
		add(r, msg.subarray(0, Math.min(msg.length, 48)), dir);
	}
}

/* ---------------------------------------------------------------------------------------------- PT Inovação `buga` log */
function readBuga(s, r) {
	const ENTRY = /^#(\d+)(?: (.*))?$/, ROW = /^(?:[0-9A-Fa-f]{2} ){7}[0-9A-Fa-f]{2}$/, HEXISH = /^[0-9A-Fa-f]{2}(?: +[0-9A-Fa-f]{2})*$/;
	let run = [], prev = null, gaps = 0;
	const close = function() {
		for (let i = 0; i < run.length; ) {
			if (i + 6 <= run.length) {
				const b = new Uint8Array(48);
				for (let k = 0; k < 6; k++) b.set(run[i + k], 8 * k);
				if (b[3] == 0x0a && mic(b) == (((b[44] << 24) | (b[45] << 16) | (b[46] << 8) | b[47]) >>> 0)) {
					add(r, b, dirOf(b));
					i += 6;
					continue;
				}
			}
			r.skipped++;
			i++;
		}
		run = [];
	};
	for (const raw of s.split('\n')) {
		const t = raw.replace(/[\r\n]+$/, '').replace(/\s+$/, '');
		if (!t.trim()) continue;
		const m = ENTRY.exec(t);
		if (!m) continue;                /* a banner or a console line: no entry */
		const n = +m[1], body = (m[2] || '').trim();
		if (prev != null && n != prev + 1) { close(); gaps++; }
		prev = n;
		if (ROW.test(body)) { run.push(unhex(body.replace(/ /g, ''))); continue; }
		close();
		if (HEXISH.test(body)) r.skipped++;   /* a row of another length */
	}
	close();
	if (gaps) r.notes.push(gaps + ' gap(s) in the numbering');
}

/* ------------------------------------------------------------------------------------- Broadcom CMS omcid debug syslog */
const BCM_MT = { 'Create': 4, 'Delete': 6, 'Set': 8, 'Get': 9, 'Get All Alarms': 11, 'Get All Alarms Next': 12, 'MIB Upload': 13,
	'MIB Upload Next': 14, 'MIB Reset': 15, 'Test': 18, 'Start Software Download': 19, 'Download Section': 20,
	'End Software Download': 21, 'Activate Software': 22, 'Commit Software': 23, 'Synchronize Time': 24, 'Reboot': 25,
	'Get Next': 26, 'Get Current Data': 28, 'Set Table': 29 };
const BCM_WORKER = { CREATE: 'Create', SET: 'Set', DELETE: 'Delete', SETTABLE: 'Set Table' };
const BCM_NOT_REPLAYED = [ 'Get Next', 'Synchronize Time', 'Get All Alarms', 'Get All Alarms Next', 'Test', 'Download Section',
	'Start Software Download', 'End Software Download', 'Activate Software', 'Commit Software', 'Set Table' ];

function bcmRecords(s) {
	const SYSLOG = /^<\d+>(\w{3} +\d+ [\d:]+) (\S+?)(?:\[\d+\])?: ?(.*)$/, OMCID = /^omcid:(\d+\.\d+):(\w+):\d+:(.*)$/,
		OTHER = /^\w+:\d+\.\d+:\w+:\d+:/, out = [];
	let owner = null;
	for (let raw of s.split('\n')) {
		raw = raw.replace(/[\r\n]+$/, '');
		if (!raw.trim()) continue;
		const m = SYSLOG.exec(raw);
		let body = raw;
		if (m) {
			if (m[2] != 'syslog') continue;
			body = m[3];
		}
		if (body.indexOf('/sbin/reboot called') >= 0) { out.push([ null, 'REBOOT', body ]); owner = null; continue; }
		const o = OMCID.exec(body);
		if (o) { owner = parseFloat(o[1]); out.push([ owner, o[2], o[3] ]); }
		else if (OTHER.test(body) || (!m && body.charAt(0) == '<')) owner = null;
		else if (owner != null) out.push([ owner, '', body ]);
	}
	return out;
}

function bcmSessions(recs) {
	const out = [];
	let cur = [], last = null, base = 0;
	for (const [ t, fn, tx ] of recs) {
		if (fn == 'REBOOT') { if (cur.length) out.push(cur); cur = []; last = null; base = 0; continue; }
		let u = t + base;
		if (base && t > 990 && last != null && last - base < 10)
			u = t + base - 1000;
		else if (last != null && u < last - 5) {
			if (last - base >= 990 && t < 10) { base += 1000; u = t + base; }
			else { out.push(cur); cur = []; base = 0; u = t; }
		}
		cur.push([ u, fn, tx ]);
		last = (last != null && cur.length > 1) ? Math.max(last, u) : u;
	}
	if (cur.length) out.push(cur);
	return out;
}

function bcmNum(dec, size) {             /* num_bytes: the value's big-endian bytes (a negative one masked), or null where it does not fit */
	const M = BigInt(1) << BigInt(8 * size);
	let v = BigInt(dec);
	if (v < 0) v = ((v % M) + M) % M;
	if (v >= M) return null;
	const b = [];
	for (let k = size - 1; k >= 0; k--) b.push(Number((v >> BigInt(8 * k)) & BigInt(255)));
	return b;
}

function bcmRequests(sess) {
	const reqs = [], pending = [];
	let cur = null, wk = null, wattr = null;
	for (const [ , fn, tx ] of sess) {
		const s = tx.trim();
		const m = /Message type:\s+(.+?)\s*$/.exec(s);
		if (m && fn == 'omci_msg_handler') {
			cur = { type: m[1], cls: null, inst: null, mask: null, tci: null, worker: null };
			reqs.push(cur);
			if ([ 'Create', 'Set', 'Delete', 'Set Table' ].indexOf(cur.type) >= 0) pending.push(cur);
			continue;
		}
		if (fn == 'omci_msg_handler' && cur) {
			let x;
			if ((x = /Managed entity class:\s+(\d+)/.exec(s))) cur.cls = +x[1];
			if ((x = /Managed entity instance:\s+(\d+)/.exec(s))) cur.inst = +x[1];
			if ((x = /Managed entity attribute mask:\s+0x([0-9A-Fa-f]+)/.exec(s))) cur.mask = parseInt(x[1], 16);
			if ((x = /^\S+ omcid_msg\.c omci_msg_handler \d+:\s+Sequence number:\s+(\d+)/.exec(s))) cur.tci = +x[1];
			continue;
		}
		if (fn == 'omci_stack') continue;
		let x;
		if ((x = /Worker calling handler OMCI_MSG_TYPE_(\w+)/.exec(s))) {
			wk = { type: BCM_WORKER[x[1]] || x[1], cls: null, inst: null, attrs: [] };
			wattr = null;
			continue;
		}
		if ((x = /omci_msg_handler_\w+_proxy \d+: meClass<(\d+)>/.exec(s)) && wk) { wk.cls = +x[1]; continue; }
		if ((x = /^meInst<(\d+)>$/.exec(s)) && wk && wk.inst == null) {
			wk.inst = +x[1];
			for (let i = 0; i < pending.length; i++)
				if (pending[i].type == wk.type && pending[i].cls == wk.cls && pending[i].inst == wk.inst) {
					pending[i].worker = wk.attrs;
					pending.splice(i, 1);
					break;
				}
			continue;
		}
		if ((x = /^name \*(\w+)\* : attrNbr (\d+)\/\d+, attrSize (\d+), type (\d+)/.exec(s)) && wk) {
			wattr = { n: +x[2], size: +x[3] };
			continue;
		}
		if (s.indexOf('curr:') == 0 && wk && wattr) {
			const v = /new: (?:'([0-9a-fA-F]*)'|(-?\d+))/.exec(s);
			wattr.value = !v ? null : v[1] != null ? (v[1].length == 2 * wattr.size ? Array.from(unhex(v[1])) : null)
				: bcmNum(v[2], wattr.size);
			wk.attrs.push(wattr);
			wattr = null;
		}
	}
	return reqs;
}

function bcmContent(r) {                 /* content_of: the request's content bytes, or null where the log does not give them all */
	const ty = r.type, w = r.worker, m2 = [ ((r.mask || 0) >> 8) & 0xff, (r.mask || 0) & 0xff ];
	if (BCM_NOT_REPLAYED.indexOf(ty) >= 0) return null;
	if ([ 'MIB Upload', 'MIB Reset', 'Delete', 'Reboot' ].indexOf(ty) >= 0) return [];
	if (ty == 'MIB Upload Next' || ty == 'Get' || ty == 'Get Current Data') return m2;
	if (!w || w.some(function(a) { return a.value == null; })) return null;
	let body = [];
	if (ty == 'Create')
		w.forEach(function(a) { body = body.concat(a.value); });
	else if (ty == 'Set') {
		body = m2;
		for (let n = 1; n <= 16; n++)
			if ((r.mask || 0) & (0x8000 >> (n - 1))) {
				const a = w.filter(function(x) { return x.n == n; }).pop();
				if (!a) return null;
				body = body.concat(a.value);
			}
	}
	else
		return null;
	return body.length <= 32 ? body : null;
}

function readBcm(s, r) {
	const ss = bcmSessions(bcmRecords(s)).map(bcmRequests);
	let pick = -1;
	ss.forEach(function(q, i) { if (q.length && (pick < 0 || q.length > ss[pick].length)) pick = i; });
	if (pick < 0) return;
	if (ss.length > 1) r.notes.push('the omcid run with the most requests (' + (pick + 1) + ' of ' + ss.length + ')');
	for (const q of ss[pick]) {
		const body = bcmContent(q);
		if (body == null || q.tci == null || q.cls == null || q.inst == null || !(q.type in BCM_MT)) { r.skipped++; continue; }
		const b = new Uint8Array(48);
		const tci = q.tci & 0xffff;
		b.set([ tci >> 8, tci & 0xff, 0x40 | BCM_MT[q.type], 0x0a, (q.cls >> 8) & 0xff, q.cls & 0xff,
			(q.inst >> 8) & 0xff, q.inst & 0xff ]);
		b.set(body, 8);
		b[43] = 0x28;
		add(r, b, 'olt');
	}
	r.notes.push('the OLT\'s requests only (the log does not print the answers\' bytes)');
}

/* -------------------------------------------------------------------------------------------- our recording text, plain hex */
function readTrace(s, r) {
	const RAW = /^(\d+) (\d+) (up|down) (\d+) 0x[0-9a-f]{2} ([0-9a-f]{96})(?: \[secret\])?$/;
	for (const raw of s.split('\n')) {
		const m = RAW.exec(raw.trim());
		if (!m) continue;
		const n = +m[4], b = unhex(m[5]);
		if (b[3] != 0x0a || n < 44 || n > 48) { r.skipped++; continue; }
		add(r, b.subarray(0, n), m[3] == 'down' ? 'olt' : 'ont');
	}
}

function readHex(s, r) {
	for (const raw of s.split('\n')) {
		const t = raw.trim();
		if (!t || t.charAt(0) == '#') continue;
		const h = t.replace(/[\s:-]+/g, '');
		if (/^[0-9a-fA-F]+$/.test(h) && !(h.length & 1) && h.length >= 88 && h.length <= 96) {
			const b = unhex(h);
			if (b[3] == 0x0a) { add(r, b, dirOf(b)); continue; }
		}
		r.skipped++;
	}
}

function add(r, b, dir) {
	if (r.frames.length >= r.max) { r.cut++; return; }
	r.frames.push(hex(b));
	r.dirs.push(dir);
}

function sniff(bytes) {
	if (isCapture(bytes)) return 'pcap';
	const s = text(bytes.subarray(0, 65536));
	if (/^\d+ \d+ (up|down) \d+ 0x[0-9a-f]{2} [0-9a-f]{96}/m.test(s)) return 'omci_trace';
	if (/^#\d+ (?:[0-9A-Fa-f]{2} ){7}[0-9A-Fa-f]{2}\s*$/m.test(s)) return 'ptin_buga';
	if (/omcid:\d+\.\d+:omci_msg_handler:\d+:.*Message type:/.test(s)) return 'bcm_omcid';
	return 'hex';
}

function extract(bytes, max) {
	const r = { format: null, frames: [], dirs: [], skipped: 0, cut: 0, note: '', notes: [], max: max || MAX_FRAMES };
	if (!(bytes instanceof Uint8Array)) bytes = new Uint8Array(bytes || []);
	const f = sniff(bytes);
	if (f == 'pcap') readPcap(bytes, r);
	else {
		const s = text(bytes);
		({ omci_trace: readTrace, ptin_buga: readBuga, bcm_omcid: readBcm, hex: readHex })[f](s, r);
	}
	if (f == 'hex' && r.frames.length + r.cut < r.skipped) {   /* a file of other lines: not a hex list */
		r.frames = []; r.dirs = []; r.cut = 0;
	}
	if (r.frames.length + r.cut) r.format = f;
	if (r.skipped) r.notes.push(r.skipped + ' item(s) form no frame');
	if (r.cut) r.notes.push('cut at ' + r.max + ' frames: ' + r.cut + ' more not sent');
	r.note = r.notes.join('; ');
	delete r.notes; delete r.max;
	return r;
}

return baseclass.extend({
	MAX_FRAMES: MAX_FRAMES,
	detect: function(bytes) { return extract(bytes, 1).format; },
	extract: extract
});
