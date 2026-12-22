// SPDX-License-Identifier: GPL-2.0-only
'use strict';

const fs = require('fs');

const PACK_RESERVE_S = 5;
// forbidden in the logger plan the collector hands pon_watch — whatever the logger's own plan holds (plan_allow)
const PLAN_NEVER = [ /^(change|latch) /, / gtcag( |$)/, /proc-onu (gtc|gtc_clear|ictrlg_table)$/, / 0x[Bb][Dd][Cc]002[Ff]8$/,
	/ 0x[Bb][Dd][Cc]0010[Cc]$/, / 0x[Bb][Dd][Cc]00110$/ ];
const PLAN_KINDS = { onu: true, optic: true, reg: true, 'proc-onu': true, 'proc-optic': true };
// the files item `omci` / `service_map` copy: names under /var/run/omci-ng, nothing else
const OMCI_FILES = [ 'omci_first.log', 'omci_latest.log', 'omci_refused.log', 'omci.log' ];
const DOC_FILES = [ 'service_map.json', 'omcid.json' ];

return function(X) {
	const ROOT = X.root;
	const RUN = ROOT + '/var/run/omci-ng';

	function stage(e) {
		return ROOT + '/tmp/agent_evidence.' + e.id;
	}
	function dir(e) {
		return stage(e) + '/' + e.id;
	}
	function now_ms() {
		return X.uptime_ms() ?? 0;
	}
	// a program: the sandbox's own first (OMNG_AGENT_ROOT: a test's stand-in), else the unit's
	function prog(name) {
		if (ROOT != '')
			for (let d in [ '/usr/sbin/', '/usr/bin/', '/sbin/', '/bin/' ])
				if (fs.stat(ROOT + d + name))
					return ROOT + d + name;
		for (let d in [ '/usr/sbin/', '/usr/bin/', '/sbin/', '/bin/' ])
			if (fs.stat(d + name))
				return d + name;
		return null;
	}
	function append(path, text) {
		const f = fs.open(path, 'a');
		if (f) {
			f.write(text);
			f.close();
		}
	}
	function size_of(path) {
		const st = fs.stat(path);
		return st ? st.size : 0;
	}
	// a file of /var/run/omci-ng copied as it is (a link, or a name with a path, refused): -> bytes copied | -1 none
	function copy_run(name, to) {
		if (index(name, '/') >= 0)
			return -1;
		const src = RUN + '/' + name, st = fs.lstat(src);
		if (!st || st.type != 'file')
			return -1;
		const r = X.sh(sprintf('cp %s %s', X.q(src), X.q(to)), 30);
		return (r.rc == 0) ? size_of(to) : -1;
	}

	// THE PLAN FOR pon_watch: its own plan (--plan-dump), filtered by the ALLOW rule above -> { text, dropped } | { error }
	function plan_allow(pw, t) {
		const r = X.sh(sprintf('timeout %d %s --plan-dump 2>/dev/null', t, X.q(pw)), t + 5);
		if (r.rc != 0 || trim(r.out) == '')
			return { error: sprintf('pon_watch --plan-dump failed (exit %d)', r.rc) };
		const keep = [];
		let dropped = 0;
		for (let l in split(r.out, '\n')) {
			l = trim(l);
			if (l == '')
				continue;
			const w = split(l, ' ');
			let ok = (w[0] == 'core' || w[0] == 'slow') && PLAN_KINDS[w[1]] && length(w) >= 3;
			for (let re in PLAN_NEVER)
				if (match(l, re))
					ok = false;
			if (ok)
				push(keep, l);
			else
				dropped++;
		}
		const text = join('\n', keep) + '\n';
		// fail closed: the filter's output read again — one forbidden line and pon_watch is not run
		for (let l in keep)
			for (let re in PLAN_NEVER)
				if (match(l, re))
					return { error: 'the logger plan still names a read this collector never makes: ' + l };
		return { text: text, dropped: dropped };
	}

	// one command into FILE (stdout; stderr into FILE.err when it said anything), under `timeout t`: -> { rc, ms }
	function run_into(argv, file, t) {
		const t0 = now_ms();
		const r = X.sh(sprintf('timeout %d %s >%s 2>%s', t, join(' ', map(argv, X.q)), X.q(file + '.part'), X.q(file + '.err')), t + 5);
		if (fs.stat(file + '.part'))
			fs.rename(file + '.part', file);
		if (size_of(file + '.err') == 0)
			fs.unlink(file + '.err');
		return { rc: r.rc, ms: now_ms() - t0 };
	}

	// THE ITEMS: name, estimate (s: whether it starts), bound (s: its timeout, cut to what is left), what, run(d, t) -> { status, note }
	const ITEMS = [
		{ name: 'omci', est: 1, max: 10, files: OMCI_FILES,
		  what: 'the OMCI round as omcid keeps it (binary, format 3: omci_trace --file FILE decodes each)',
		  run: (d, t) => {
			fs.mkdir(d + '/omci', 0700);
			const got = [];
			for (let n in OMCI_FILES)
				if (copy_run(n, d + '/omci/' + n) >= 0)
					push(got, n);
			return length(got) ? { status: 'ok', note: join(' ', got) } : { status: 'missing', note: 'omcid keeps none on this unit now' };
		  } },
		{ name: 'service_map', est: 1, max: 5, files: DOC_FILES,
		  what: 'the Service Map with its service-level check, and omcid\'s document (its re-registrations)',
		  run: (d, t) => {
			const got = [];
			for (let n in DOC_FILES)
				if (copy_run(n, d + '/' + n) >= 0)
					push(got, n);
			return length(got) ? { status: 'ok', note: join(' ', got) } : { status: 'missing', note: 'omcid wrote neither document' };
		  } },
		{ name: 'vlan_hw', est: 2, max: 15, what: 'omng vlan_hw', files: [ 'vlan_hw.json' ],
		  run: (d, t) => { const r = run_into([ X.self, 'vlan_hw' ], d + '/vlan_hw.json', t);
			return { status: r.rc == 0 ? 'ok' : sprintf('failed (exit %d)', r.rc) }; } },
		{ name: 'qos_hw', est: 2, max: 15, what: 'omng qos_hw', files: [ 'qos_hw.json' ],
		  run: (d, t) => { const r = run_into([ X.self, 'qos_hw' ], d + '/qos_hw.json', t);
			return { status: r.rc == 0 ? 'ok' : sprintf('failed (exit %d)', r.rc) }; } },
		{ name: 'us_grant', est: 5, max: 12, what: 'omng us_grant --window 3000 (the upstream grant)', files: [ 'us_grant.json' ],
		  run: (d, t) => { const r = run_into([ X.self, 'us_grant', '--window', '3000' ], d + '/us_grant.json', t);
			return { status: r.rc == 0 ? 'ok' : sprintf('failed (exit %d)', r.rc) }; } },
		{ name: 'counters', est: 6, max: 25, files: [ 'counters.txt', 'counters.plan', 'counters.log' ],
		  what: 'the logger\'s snapshot (pon_watch --once): GTC and per-GEM counters, the driver\'s /proc tier, the status documents',
		  run: (d, t) => {
			const pw = prog('pon_watch');
			if (!pw)
				return { status: 'missing', note: 'the logger is not installed' };
			const pl = plan_allow(pw, min(t, 10));
			if (pl.error)
				return { status: 'refused', note: pl.error };
			if (!X.write_atomic(d + '/counters.plan', pl.text, 0600))
				return { status: 'failed', note: 'its plan could not be written: the logger was not run' };
			// (its own directory beside the archive's — never the daemon's tree, whose report would pack it; no OMCI text, no MIB
			// build: the binary round is item omci; no status file, no pack)
			const pwd = fs.dirname(d) + '/pw';
			const r = run_into([ pw, '-P', d + '/counters.plan', '-d', pwd, '--omci-trace', '', '--omci-mib', '', '--status', '',
				'--pack', '', '--once', d + '/counters.txt.out' ], d + '/counters.log', max(1, t - 2));
			X.sh(sprintf('rm -rf %s', X.q(pwd)), 10);
			if (fs.stat(d + '/counters.txt.out'))
				fs.rename(d + '/counters.txt.out', d + '/counters.txt');
			if (size_of(d + '/counters.log') < 200 && fs.stat(d + '/counters.txt'))
				fs.unlink(d + '/counters.log');
			return { status: (r.rc == 0 || r.rc == 1) && fs.stat(d + '/counters.txt') ? 'ok' : sprintf('failed (exit %d)', r.rc),
				note: sprintf('plan: %d line(s) of the logger\'s left out by the allow rule', pl.dropped) };
		  } },
		{ name: 'service_check', est: 1, max: 5, what: 'the service-level check\'s counters, read last', files: [ 'service_check.json' ],
		  run: (d, t) => {
			const m = X.readjson(RUN + '/service_map.json');
			if (type(m) != 'object')
				return { status: 'missing', note: 'no Service Map' };
			const w = X.write_atomic(d + '/service_check.json', sprintf('%J\n', { read_up_ms: now_ms(), pid: m.pid ?? null,
				service_check: m.service_check ?? null }), 0600);
			return { status: w ? 'ok' : 'failed (it could not be written)' };
		  } },
		{ name: 'syslog', est: 2, max: 10, what: 'the system log from the trial\'s start line', files: [ 'syslog.txt' ],
		  run: (d, t) => {
			const lr = prog('logread');
			if (!lr)
				return { status: 'missing', note: 'no logread' };
			const r = run_into([ lr ], d + '/syslog.all', t);
			if (r.rc != 0 || !fs.stat(d + '/syslog.all')) {
				fs.unlink(d + '/syslog.all');
				return { status: sprintf('failed (exit %d)', r.rc) };
			}
			const mark = d + '/.mark';
			X.write_atomic(mark, X.mark + '\n', 0600);
			// from the LAST line holding the trial's own start line on; none (the log wrapped): all of it, said so
			const k = X.sh(sprintf('grep -n -F -f %s %s | tail -n 1 | cut -d: -f1', X.q(mark), X.q(d + '/syslog.all')), 10);
			const n = int(trim(k.out)) || 0;
			fs.unlink(mark);
			X.sh(sprintf('tail -n +%d %s >%s', n || 1, X.q(d + '/syslog.all'), X.q(d + '/syslog.txt')), 10);
			fs.unlink(d + '/syslog.all');
			return { status: 'ok', note: n ? null : 'the trial\'s start line is no longer in the log: all of it is kept' };
		  } },
	];

	// the manifest's head: the trial, what it changed (credentials hidden), the times
	function head(e) {
		let s = sprintf('bounded trial %s: its evidence (the owner\'s private data: it never goes into a logger report; delete it with ' +
			'rm /etc/omci-ng/agent/evidence/%s.*)\n', e.id, e.id);
		s += sprintf('started %d (wall clock, s); applied at uptime %.1f s; reverts at uptime %.1f s (%d s); evidence from uptime %.1f s\n',
			e.started_s ?? 0, (e.bounded.armed_up_ms ?? e.applied_up_ms ?? 0) / 1000.0, (e.deadline_up_ms ?? 0) / 1000.0,
			e.revert_after_s ?? 0, ((e.deadline_up_ms ?? 0) - (e.bounded.collect_s ?? 0) * 1000) / 1000.0);
		for (let c in e.changes ?? [])
			s += sprintf('change %s: %s -> %s\n', c.target, X.shown(c, c.old) ?? '(absent)', X.shown(c, c.new) ?? '(absent)');
		s += 'decode: omci_trace --file E<n>/omci/<file> (--json, --hex); the other files are text or JSON\n';
		return s;
	}
	function item_line(it, status, ms, d, note) {
		let b = 0;
		for (let f in it.files ?? [])
			b += size_of(d + '/' + f) + size_of(d + '/omci/' + f);
		return sprintf('item %s: %s, %d ms, %d bytes — %s%s\n', it.name, status, ms, b, it.what, note ? ' (' + note + ')' : '');
	}

	// tar the stage into the archive (atomically, 0600), within the bound: items left out from the bottom until it fits. -> bytes
	function tar_bounded(e) {
		const d = dir(e), arch = ROOT + e.bounded.archive, max_b = (e.bounded.archive_max_kb ?? 192) * 1024;
		X.mkdir_p(fs.dirname(arch), 0700);
		for (let drop = length(ITEMS); drop >= 0; drop--) {
			fs.unlink(arch + '.tmp');
			const r = X.sh(sprintf('umask 077; tar -czf %s -C %s %s', X.q(arch + '.tmp'), X.q(stage(e)), X.q(e.id)), 60);
			const n = size_of(arch + '.tmp');
			if (r.rc == 0 && n > 0 && n <= max_b) {
				fs.chmod(arch + '.tmp', 0600);
				fs.rename(arch + '.tmp', arch);
				return n;
			}
			// the bound: the last item still in the stage goes, said in the manifest
			let gone = null;
			for (let i = length(ITEMS) - 1; i >= 0 && gone == null; i--) {
				const it = ITEMS[i];
				let had = false;
				for (let f in it.files ?? [])
					if (fs.stat(d + '/' + f) || fs.stat(d + '/omci/' + f)) {
						had = true;
						fs.unlink(d + '/' + f);
						fs.unlink(d + '/omci/' + f);
						fs.unlink(d + '/' + f + '.err');
					}
				if (had)
					gone = it.name;
			}
			if (gone == null) {
				fs.unlink(arch + '.tmp');
				return -1;
			}
			append(d + '/MANIFEST.txt', sprintf('left out: %s (the archive was over its bound of %d KiB)\n', gone, max_b / 1024));
		}
		return -1;
	}

	// THE COLLECTION, while the trial is in force (in_force(): asked before each item) -> { ok, bytes }
	function collect(e, in_force) {
		const d = dir(e);
		X.sh(sprintf('rm -rf %s', X.q(stage(e))), 10);
		X.mkdir_p(d, 0700);
		X.mark = e.bounded.mark ?? sprintf('experiment %s started:', e.id);
		X.write_atomic(d + '/MANIFEST.txt', head(e) + sprintf('collection started at uptime %.1f s\n', now_ms() / 1000.0), 0600);
		const dl = e.deadline_up_ms ?? 0;
		for (let it in ITEMS) {
			if (!in_force()) {
				append(d + '/MANIFEST.txt', sprintf('stopped before item %s: the trial is no longer in force\n', it.name));
				return { ok: false };
			}
			const left = int((dl - now_ms()) / 1000) - PACK_RESERVE_S;
			if (left < it.est) {
				append(d + '/MANIFEST.txt', item_line(it, 'skipped', 0, d, sprintf('no time left before the revert: about %d s ' +
					'needed, %d s left', it.est, max(0, left))));
				continue;
			}
			X.write_atomic(d + '/.current', it.name + '\n', 0600);
			const t0 = now_ms();
			let r;
			try { r = it.run(d, min(it.max, left)); } catch (x) { r = { status: 'failed', note: x.message }; }
			fs.unlink(d + '/.current');
			append(d + '/MANIFEST.txt', item_line(it, r.status, now_ms() - t0, d, r.note));
		}
		append(d + '/MANIFEST.txt', sprintf('collection: complete, packed at uptime %.1f s, the trial still in force\n',
			now_ms() / 1000.0));
		const n = tar_bounded(e);
		if (n > 0)
			X.sh(sprintf('rm -rf %s', X.q(stage(e))), 10);
		return { ok: n > 0, bytes: n };
	}

	// THE CLOSE'S PACK (agent.uc bounded_close) — how: cut (the collector was still running, or stopped, at the revert: what it had
	// finished, the item in progress kept as .partial) · not-started (reverted before the collection began: the manifest alone) ·
	// interrupted (the module restarted during the trial: the archive collected before it, if any, marked so). by: who reverted
	function pack(e, how, by) {
		const d = dir(e), arch = ROOT + e.bounded.archive;
		X.mkdir_p(d, 0700);
		if (how == 'interrupted' && fs.stat(arch) && !fs.stat(d + '/MANIFEST.txt'))
			X.sh(sprintf('tar -xzf %s -C %s', X.q(arch), X.q(stage(e))), 60);
		if (!fs.stat(d + '/MANIFEST.txt'))
			X.write_atomic(d + '/MANIFEST.txt', head(e), 0600);
		const cur = trim(fs.readfile(d + '/.current') ?? '');
		fs.unlink(d + '/.current');
		for (let f in fs.glob(d + '/*.part', d + '/omci/*.part') ?? [])
			fs.rename(f, substr(f, 0, length(f) - 5) + '.partial');
		let s = '';
		if (how == 'cut')
			s = sprintf('collection: CUT at the revert (by %s)%s: the items listed above are whole, the rest was not collected\n', by,
				cur ? sprintf('; item %s was in progress, what it had written is kept as *.partial', cur) : '');
		else if (how == 'not-started')
			s = sprintf('collection: NOT STARTED: the trial was reverted (by %s) before its collection began\n', by);
		else
			s = sprintf('collection: INTERRUPTED: the module restarted during the trial; the boot step reverted it before omcid ' +
				'started%s\n', fs.stat(arch) ? ' (the items above were collected before the restart)' : ' (nothing had been collected)');
		append(d + '/MANIFEST.txt', s);
		const n = tar_bounded(e);
		X.sh(sprintf('rm -rf %s', X.q(stage(e))), 10);
		return n;
	}

	return { stage: stage, collect: collect, pack: pack, plan_allow: plan_allow, ITEMS: ITEMS };
};
