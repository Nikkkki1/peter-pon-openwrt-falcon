// SPDX-License-Identifier: GPL-2.0-only
// ponfigurator: the page's script — no framework, no outside resource.
//
// TWO HALVES. The RENDERERS (R below) are pure: a document of the program's API in, a "view" out — an object whose keys name
// the page's hooks and whose values are what goes there (text, nodes made through the one element helper h, or null: the hook
// is hidden). They read nothing else and touch no page, so tests run them under node with a stand-in document. The WIRING
// (the bottom half, browser only) calls the API, keeps the state, puts each view into the page and moves between the panels.
// PRIVATE VALUES (passwords, serial, PLOAM password, LOID and its password, MAC) live only in password inputs: a renderer never
// reads one (a module's state gives "set" / "not set"), nothing is logged, nothing goes into a URL.
"use strict";

// ---------------------------------------------------------------------------------------------------- the element helper
// makeH(doc) -> h(tag, attrs, ...children): attrs "class" is the class name, every other one an attribute (true: present,
// false / null: absent); a child is a node or a text (null and false are left out; arrays are flattened)
function makeH(doc) {
	return function h(tag, attrs, ...kids) {
		const e = doc.createElement(tag);
		for (const k of Object.keys(attrs || {})) {
			const v = attrs[k];
			if (v === false || v === null || v === undefined)
				continue;
			if (k === "class")
				e.className = v;
			else
				e.setAttribute(k, v === true ? "" : String(v));
		}
		for (const c of kids.flat(Infinity)) {
			if (c === null || c === false || c === undefined)
				continue;
			e.append(typeof c === "string" ? doc.createTextNode(c) : c);
		}
		return e;
	};
}

// ---------------------------------------------------------------------------------------------------- small words
function mb(bytes) {
	if (typeof bytes !== "number")
		return "";
	if (bytes >= 1048576)
		return (Math.round(bytes / 104857.6) / 10) + " MB";
	return Math.max(1, Math.round(bytes / 1024)) + " KB";
}
function slotWords(name) {
	return typeof name === "string" ? name.replace(/^image(\d)$/, "image $1") : name;
}
function clock(s) {
	s = Math.max(0, Math.floor(s || 0));
	return Math.floor(s / 60) + ":" + String(s % 60).padStart(2, "0");
}
function host(address) {
	// the host of an address as the program takes it (host, host:port, [v6]:port); "" for a simulated module
	if (!address || address.startsWith("sim:"))
		return "";
	const m = /^\[([^\]]+)\](?::\d+)?$/.exec(address);
	if (m)
		return m[1];
	const parts = address.split(":");
	return parts.length === 2 ? parts[0] : address;
}
function sentence(s) {
	// a message as a sentence: its first letter up (unless its first word is a name: a file, a path, an option), a full stop
	s = String(s || "").trim();
	if (!s)
		return "";
	if (!/[./\d_:]/.test(s.split(/\s/)[0]))
		s = s[0].toUpperCase() + s.slice(1);
	return /[.!?]$/.test(s) ? s : s + ".";
}
function nothingWritten(text) {
	return /nothing was written/i.test(text) ? "" : " Nothing was written.";
}
// commands a person runs by hand: always said where they run
function cmds(h, list) {
	const c = (list || []).filter((x) => typeof x === "string" && x).map((x) => h("code", { class: "cmd" }, x));
	return c.length ? [h("span", { class: "where-cmd" }, "On the module, over SSH:")].concat(c) : [];
}

// the page's set-up fields: its data-key -> the API's key, and the label the page shows (a refusal names the field so)
const SETUP_KEYS = {
	ipaddr: ["address", "Address"], netmask: ["netmask", "Netmask"], gateway: ["gateway", "Gateway"], dns: ["dns", "Name server"],
	password: ["root_password", "Module password"], persona: ["model", "ONT model"], nSerial: ["serial", "Serial number"],
	ploam_password: ["ploam_password", "PLOAM password"], omci_loid: ["loid", "LOID"], omci_lpwd: ["loid_password", "LOID password"],
	macaddr: ["mac", "MAC address"]
};
const API_LABEL = {};
for (const k of Object.keys(SETUP_KEYS))
	API_LABEL[SETUP_KEYS[k][0]] = SETUP_KEYS[k][1];
API_LABEL.ploam_password_format = "PLOAM password";

// what each installation does, in plain words (the module panel's verdict; the key is the installation's script)
const SCRIPT_WORDS = {
	"install.sh": "Peter-Pon will be written into the image that is not running. The firmware running now stays in the other image as the way back.",
	"g010sa.sh": "The flash layout will be converted to two images and Peter-Pon written into it. The backup made first is the way back.",
	"pmg3000.sh": "Peter-Pon will replace both of the vendor's images. The backup made first is the way back."
};

// ---------------------------------------------------------------------------------------------------- the renderers
const R = {};

// the detect document -> the module panel
R.module = function (d, h) {
	const v = {};
	const b = d.board || {}, fl = d.flash || {}, fw = d.firmware || {}, sl = d.slots || {}, id = d.identity || {}, c = d.connection || {};
	v["f:board"] = b.name ? b.name + (b.verdict && b.verdict !== "certain" ? " (" + b.verdict + (b.verdict === "likely" ? " match" : "") + ")" : "")
		: "not a board this program knows";
	const part = fl.part ? (fl.maker ? fl.maker + " " : "") + fl.part.toUpperCase() : "";
	v["f:flash"] = [fl.size_bytes ? mb(fl.size_bytes) : "", part].filter(Boolean).join(" · ") || "—";
	v["f:firmware"] = fw.family === "peterpon" ? "Peter-Pon " + (fw.revision || "")
		: fw.family === "vendor_sdk" ? "the vendor's firmware or a community build of it"
		: fw.family === "openwrt" ? "a community OpenWrt build" : "a firmware this program does not know";
	v.slots = R.slots(d, h);
	// the identity values grouped by their state (set · not set · not read), each name once
	const ids = [["serial", id.serial], ["MAC", id.mac], ["PLOAM password", id.ploam_password], ["LOID", id.loid],
		["LOID password", id.loid_password]];
	const grp = (word, test) => { const n = ids.filter((x) => test(x[1] || {})).map((x) => x[0]); return n.length ? word + ": " + n.join(", ") : ""; };
	v["f:identity"] = [grp("Set", (x) => x.present === true), grp("Not set", (x) => x.present === false),
		grp("Not read", (x) => x.present !== true && x.present !== false)].filter(Boolean).join(" · ");
	// the fingerprint as the transport gives it, its "SHA256:" included (as OpenSSH prints one)
	v["f:hostkey"] = c.host_key_sha256 ? (c.host_key_type ? c.host_key_type + " " : "") +
		(c.host_key_sha256.startsWith("SHA256:") ? "" : "SHA256:") + c.host_key_sha256 : "—";
	const vd = d.verdict || {};
	if (vd.verdict === "peterpon") {
		v.verdict = "This module runs Peter-Pon.";
		const imgs = sl.images || [], other = imgs.find((x) => !x.runs);
		v["verdict-why"] = "Release " + (fw.revision || "?") + (imgs.length === 2 ? ". Set it up, install a release, or switch the image that starts."
			: ". Set it up, or install a release.");
		v.actions = ["to-setup", "to-upgrade"].concat(imgs.length === 2 && other && other.holds !== "none" && other.holds !== "unknown"
			&& !other.starts_next ? ["to-switch"] : []);
	} else if (vd.verdict === "supported") {
		v.verdict = "Peter-Pon can be installed on this module.";
		v["verdict-why"] = SCRIPT_WORDS[vd.script] || sentence(vd.why);
		v.actions = ["to-install"];
	} else {
		v.verdict = "This program cannot install Peter-Pon here.";
		const reasons = String(vd.why || "").split(/;\s+/).concat((d.errors || []).map(String)).map(sentence).filter(Boolean);
		v["verdict-why"] = reasons.join(" ") || "The probe gave no reason.";
		v.actions = [];
	}
	return v;
};

// what an image holds, in words
function holdsWords(x) {
	return x.holds === "peterpon" ? "Peter-Pon " + (x.release || "") : x.holds === "other" ? "Vendor or community firmware"
		: x.holds === "none" ? "No firmware image" : "Not read";
}

// the detect document's slots -> the module panel's table (Image · Holds · state words), its header row first
R.slots = function (d, h) {
	const imgs = ((d.slots || {}).images) || [];
	if (!imgs.length)
		return [h("tr", {}, h("td", {}, "Images"), h("td", {}, "the running image could not be determined"), h("td", {}))];
	return [h("tr", {}, h("th", {}, "Image"), h("th", {}, "Holds"), h("th", {}))].concat(imgs.map((x) => {
		const words = [x.runs ? "runs now" : "", x.starts_next ? "starts next" : ""].filter(Boolean).join(" · ");
		return h("tr", {}, h("td", {}, d.slots.single ? "single image" : slotWords(x.name)),
			h("td", {}, holdsWords(x) + (x.bytes ? " · " + mb(x.bytes) : "")),
			h("td", { class: words ? "now" : null }, words));
	}));
};

// the image numbers of a two-slot module: {run: "image 0", other: "image 1"} ("" when unknown)
function slotPair(d) {
	const imgs = ((d.slots || {}).images) || [];
	const r = imgs.find((x) => x.runs), o = imgs.find((x) => !x.runs);
	return { run: r ? slotWords(r.name) : "", other: o ? slotWords(o.name) : "" };
}

// the install's choices on this module (the detect document's install_choices) -> the Where / Then start from radios and the
// carry box; nothing when the module offers no choice (one slot, a conversion: the script's only way)
R.choices = function (d, h) {
	const c = d.install_choices || {}, pp = (d.verdict || {}).verdict === "peterpon", n = slotPair(d);
	const W = {
		other: pp ? "The other image (" + n.other + ") — this one stays as it is"
			: "The other image (" + n.other + ") — the firmware that runs now stays in " + n.run,
		inplace: "This image, in place — settings kept",
		both: pp ? "Both images" : "Both images — Peter-Pon replaces the firmware that runs now too"
	};
	const S = { new: "The new image (" + n.other + ")", keep: "Keep starting " + n.run };
	const radios = (name, list, words) => list.map((x, i) => h("label", {}, h("input", { type: "radio", name, value: x,
		checked: i === 0 }), h("span", {}, words[x] || x)));
	return {
		where: (c.where || []).length ? radios("where", c.where, W) : null,
		start: (c.start || []).length ? radios("start", c.start, S) : null,
		carry: !!c.carry
	};
};

// the answer of POST /api/release (or its error) -> the release's state line
R.release = function (r, h) {
	if (!r || r.error)
		return { "release-state": sentence(r && r.error ? r.error : "The release could not be read. Choose the release again."), ok: false };
	if (r.too_old)
		return { "release-state": "Peter-Pon " + r.label + " is too old for this program: the first release it installs is " +
			 r.too_old.first_release + ".", ok: false };
	return { "release-state": "Peter-Pon " + r.label + " — every file the installation uses matches its checksum (" + r.proven + " files)",
		 ok: true };
};

// the languages the release carries, each in its own words, English first -> the select's options and the one it starts on: the
// language the module's settings name (an upgrade drops it: so it is put back), else English. null: the release carries none
R.languages = function (list, d, h) {
	if (!(list || []).length)
		return null;
	const now = ((d || {}).firmware || {}).pages_language;
	const first = list.some((l) => l.code === now) ? now : "none";
	return { first, options: [{ code: "none", name: "English" }].concat(list).map((l) => h("option", { value: l.code, lang: l.code === "none" ? "en"
		: l.code, selected: l.code === first }, l.name)) };
};

// the plan job's end: a refusal (the script's sentence and its one command, or the program's own reason)
R.refusal = function (job, h) {
	const doc = job.result || {};
	if (doc.refused)
		return { "install-refused": [doc.refused.reason ? sentence(doc.refused.reason) : "The installation was refused.",
			doc.refused.command ? cmds(h, [doc.refused.command]) : null, nothingWritten(doc.refused.reason)] };
	return { "install-refused": [sentence(job.error || "the plan could not be made")] };
};

function shortVal(v) {
	if (v === null || v === undefined || v === "")
		return "(unset)";
	return v.length > 72 ? v.slice(0, 70) + "…" : v;
}

// the install-plan document -> the plan stage
R.plan = function (doc, h) {
	const pl = doc.plan || {}, v = {};
	// a board not yet run on as a real unit: one notice above the confirmation; where the installation calls itself
	// experimental, the same sentence follows its text in that notice instead (never two)
	const ut = doc.untested ? [doc.untested.text, " Tell us how it went on ", h("a", { href: doc.untested.link, target: "_blank",
		rel: "noopener noreferrer" }, "Discord"), "."] : null;
	const exp = doc.experimental && doc.experimental_text ? doc.experimental_text : null;
	v.experimental = exp && ut ? [exp, " "].concat(ut) : exp;
	v.untested = exp ? null : ut;
	const rv = doc.revisions || {};
	v.revisions = rv.running && rv.offered_is ? "Peter-Pon " + rv.running + " runs now; this release, " + rv.offered + ", is " +
		(rv.offered_is === "same" ? (doc.copy ? "the same release: the firmware copies the running one into the other image."
			: "the same release: it will be installed again.")
			: rv.offered_is === "older" ? "older than the one running." : "newer.") : null;
	// one line per write, in the order the run makes them, each naming what that image holds then (the program's plan words)
	const items = (doc.writes || []).map((w) => h("li", {}, sentence(w)));
	v["plan:flash"] = items.length ? items : [h("li", {}, "nothing")];
	// the boot settings that CHANGE (a long value: "rewritten", both values on demand); the others in one line
	const env = pl.boot_settings || [];
	const changes = env.filter((b) => b.now !== b.to || (b.now === null && b.to === null));
	const same = env.length - changes.length;
	const long = (x) => typeof x === "string" && x.length > 48;
	const rows = changes.map((b) => h("tr", {}, h("td", {}, b.key), h("td", {},
		b.now === null && b.to === null ? "this module's own (its value is not shown)"
			: long(b.now) || long(b.to) ? ["rewritten", h("details", {}, h("summary", {}, "show both values"),
				h("span", { class: "mono" }, "now: " + (b.now === null || b.now === "" ? "(unset)" : b.now)),
				h("span", { class: "mono" }, "to: " + b.to))]
			: [shortVal(b.now), " → ", h("span", { class: "to" }, shortVal(b.to))])));
	// then the program's own steps after the script (the image switch), in the order they happen
	for (const b of doc.boot_settings_after || [])
		rows.push(h("tr", {}, h("td", {}, b.key), h("td", {}, [shortVal(b.now), " → ", h("span", { class: "to" }, shortVal(b.to)),
			h("span", { class: "by" }, " by the image switch (step " + b.step + ")")])));
	if (same)
		rows.push(h("tr", {}, h("td", {}, ""), h("td", {}, (rows.length ? same + " other boot settings stay as they are."
			: "All " + same + " boot settings stay as they are."))));
	v["plan:env"] = rows.length ? rows : [h("tr", {}, h("td", {}, "none"), h("td", {}, "no boot setting is written"))];
	v["plan:settings"] = doc.settings ? sentence(doc.settings) : "Not stated.";
	// the image that starts next once every step ran (the program's, after the switch it adds; else the script's)
	const nbName = doc.next_boot || (pl.next_boot && pl.next_boot.name) || "";
	const sw = doc.situation === "switch", next = nbName ? slotWords(nbName) : "";
	const runs = slotWords(((doc.slot || {}).current) || "");
	const nb = next ? (next === "linux" ? "The new firmware starts at the next restart." : next[0].toUpperCase() + next.slice(1) +
		" starts at the next restart.") : "Which image starts next is not stated.";
	const who = sw ? " The module keeps running " + runs + " until it restarts. Restart it when you want " + next + " to start."
		: pl.restart === "script" || pl.restart === "user" ? " The module restarts by itself after the write."
		: " The module is not restarted. Restart it when you want that image to start.";
	const addr = pl.address ? " It will answer on " + pl.address + "." : " It keeps the address it has now.";
	v["plan:next"] = [nb, who, addr];
	// the way back: the switch's is the same action again; a note that comes first holds what the command cannot bring back
	const undo = cmds(h, pl.undo);
	const back = doc.back_switch ? ["Use Switch image again to return to " + slotWords(doc.back_switch) + "."]
		: doc.back_none ? ["None needed: " + slotWords(doc.back_none) + " still starts next."] : null;
	v["plan:undo"] = sw ? "Use Switch image again to return to " + runs + "."
		: back ? back.concat(doc.way_back_note ? [h("br", {}), sentence(doc.way_back_note)] : [])
		: doc.way_back_first ? [doc.way_back_first].concat(undo.length ? [h("br", {})].concat(undo) : [])
		: (undo.length ? undo : [pl.mode === "upgrade" ? "None: this image is overwritten in place." : "The script names no way back."])
			.concat(doc.way_back_note ? [h("br", {}), sentence(doc.way_back_note)] : []);
	// the backup: made now, or made earlier and verified (the installation's facts), or none (none required, none asked for)
	const bk = doc.backup, fb = ((doc.facts || {}).backup) || {}, sa = doc.settings_archive;
	v["plan:backup"] = (bk && bk.files ? "Backup: " + bk.files.length + " files in " + bk.folder + ", each verified on the module."
		: fb.complete && fb.required > 0 ? "Backup: made earlier and verified on the module."
		: "Backup: none made.") + (sa ? " Saved settings: " + sa.members + " files, " + sa.file + "." : "");
	v.steps = R.steps(R.allSteps(doc), [], h)["steps"];
	return v;
};

// the plan's steps and the steps after the script (their records' ids: then:<id>), in order
R.allSteps = function (doc) {
	return ((doc.plan || {}).steps || []).concat((doc.sequence || []).map((q) => ({ id: "then:" + q.id, text: sentence(q.text), done: false })));
};

// the plan's steps and the step records so far -> the run's step list (each li: run → ok | fail, done ones ticked at once)
R.steps = function (planSteps, records, h) {
	const state = {};
	for (const r of records || [])
		if (r && r.id)
			state[r.id] = r.state;
	const items = [];
	for (const s of planSteps || []) {
		const st = state[s.id];
		const cls = st === "failed" ? "fail" : st === "done" || (s.done && !st) ? "ok" : st === "start" ? "run" : null;
		items.push(h("li", { class: cls }, s.text + (s.done && !st ? " (found done already)" : "")));
	}
	// (a record of a check made before the plan, such as install.sh's image test, has no words in it and no line here)
	return { steps: items };
};

// a running job's live state -> the run stage's step list while it runs (its progress box: R.progress)
R.live = (planSteps, live, h) => R.steps(planSteps, (live && live.steps) || [], h);

// how far a job is (its "bar", the program's numbers and words) -> the progress box, null before there is one. width: the fill's,
// in percent; say: what a screen reader is told, which changes with the step and when the module is waited for, not every second
R.progress = function (b) {
	if (!b)
		return null;
	const waits = b.still_s !== null;
	const say = b.title + (waits ? ". Waiting for the module." : "") + (b.note ? " The time for this step is nearly over." : "");
	return { title: b.title, time: clock(b.elapsed_s), detail: b.detail || "", note: b.note || "", fixed: b.fixed || "", say,
		 width: b.permille / 10, value: Math.floor(b.permille / 10), valuetext: b.title + (b.detail ? ", " + b.detail : ""),
		 stop: b.can_stop === true, cls: b.state !== "running" ? b.state : [b.moving ? "moving" : "", waits ? "waits" : ""].filter(Boolean).join(" ") };
};

// the install run's end (its job) -> the run stage's end: its lead by the end's state (complete · stopped · the connection lost,
// when the power line stays), the steps, and the notice
R.runEnd = function (planSteps, job, h) {
	const doc = Object.assign({}, job.result || {});
	// the steps after the script, as they went (their records' ids then:<id>)
	doc.steps = (doc.steps || []).concat((doc.later || []).map((l) => ({ id: "then:" + l.id, state: l.state })));
	const v = R.steps(planSteps, doc.steps, h);
	v.lost = null;
	v["run-end"] = null;
	v["run-actions"] = false;
	const end = doc.end || {}, sw = doc.situation === "switch";
	const stopped = h("div", { class: "actions" }, h("button", { type: "button", "data-do": "look" }, "Check the module"),
		h("button", { type: "button", class: "quiet", "data-do": "to-module" }, "Back"));
	v["install-lead"] = sw ? "The image switch stopped." : "The installation stopped.";
	v.power = false;
	if (doc.lost && doc.lost_before_writing) {
		// lost before the script wrote anything, on the vendor's firmware: what usually cuts it there, and nothing to undo
		v.lost = [sentence(job.error || "The connection was lost before anything was written."),
			h("div", { class: "actions" }, h("button", { type: "button", "data-do": "look" }, "Check the module"))];
	} else if (doc.lost) {
		// the last step the run reported, in the plan's words (its record: "<id> <state>")
		const id = String(doc.last_step || "").split(" ")[0];
		const st = (planSteps || []).find((s) => s.id === id);
		const undo = cmds(h, doc.undo);
		v["install-lead"] = "The connection to the module was lost.";
		v.power = true;
		v.lost = ["The connection to the module was lost during the installation. Last step reported: " +
			(st ? st.text.replace(/[.]$/, "") : "none") + ". The module may still finish or stop by itself; this program writes nothing more. " +
			"Do not power off the module. When it answers again, check it.",
		undo.length ? [h("br", {}), "The way back the plan names:", h("br", {}), undo] : null,
		h("div", { class: "actions" }, h("button", { type: "button", "data-do": "look" }, "Check the module"))];
	} else if (doc.refused) {
		v["run-end"] = [sentence(doc.refused.reason), doc.refused.command ? [h("br", {}), cmds(h, [doc.refused.command])] : null,
			nothingWritten(doc.refused.reason), stopped];
	} else if (job.rc !== 0) {
		if (end.rc === 0 || end.rc === null)        /* the installation ended well; what failed is after it (the module's answer, or a
						     * step after the script — the switch back among them: the script's way back is what is true) */
			v["run-end"] = [sentence(job.error || "the module did not come back as the plan says"),
				end.back ? h("p", {}, "The way back:", h("br", {}), cmds(h, [end.back])) : null, stopped];
		else                                        /* one line each: what happened · the module now · what to do · the way back */
			v["run-end"] = [h("p", {}, (end.heading ? sentence(end.heading) : "The installation stopped.") + (end.error ? " " + sentence(end.error) : "")),
				end.now ? h("p", {}, "Now: " + end.now) : null, end.next ? h("p", {}, "Next: " + end.next) : null,
				end.back ? h("p", {}, "The way back:", h("br", {}), cmds(h, [end.back])) : null, stopped];
	} else {
		v["install-lead"] = sw ? "The image switch is complete." : "The installation is complete.";
		v["run-actions"] = true;
		const lang = (doc.later || []).find((l) => l.id === "language" && l.state === "failed");
		if (lang)                                   // (the one step whose failure leaves the installation complete)
			v["run-end"] = [lang.text];
	}
	return v;
};

// the set-up document's state -> the set-up form's hints (non-private values as "now …", private ones set / not set only)
R.setupState = function (st, h) {
	const s = (st && st.settings) || {}, v = {};
	const now = (k) => (s[k] && s[k].set === true && !s[k].private && s[k].value ? "now " + s[k].value
		: s[k] && s[k].set === false ? "now not set" : "");
	v["now:ipaddr"] = now("address");
	v["now:netmask"] = now("netmask");
	v["now:gateway"] = now("gateway");
	v["now:dns"] = now("dns");
	for (const k of ["nSerial", "ploam_password", "omci_loid", "omci_lpwd", "macaddr"]) {
		const it = s[SETUP_KEYS[k][0]];
		const set = it && it.set === true;
		v["state:" + k] = { text: it && it.set === null ? "not read" : set ? "set" : "not set", cls: set ? "hint state set" : "hint state" };
	}
	const cur = s.model && s.model.set === true && !s.model.private ? s.model.value : null;
	const models = (st && st.models) || [];
	const curLabel = cur ? ((models.find((m) => m.name === cur) || {}).label || cur) : null;
	v.models = [h("option", { value: "" }, cur ? "as it is now: " + curLabel : "as it is now (not set)")]
		.concat(models.map((m) => h("option", { value: m.name }, m.label || m.name)));
	return v;
};

// a refusal's reason without the setting's internal path ("gpon.onu.nSerial: ") or the value's placeholder ('"(the value given)" is')
function reasonOnly(r) {
	return String(r).replace(/^[a-z_]+\.[a-z_]+\.[A-Za-z_]+: /, "").replace(/^"\(the value given\)" is /, "");
}

// the set-up job's end -> the refusal (the field and the reason, never the value), the move, each setting's read-back
R.setupResult = function (job, h) {
	const doc = job.result || {}, a = doc.apply || {}, v = { "setup-refused": null, "setup-moved": null, "setup-result": null };
	if (a.refused && a.refused.length) {
		v["setup-refused"] = a.refused.map((r) => h("div", {}, (API_LABEL[r.key] || "A value") + ": " +
			sentence(reasonOnly(r.reason || "refused")))).concat(["Nothing was stored."]);
		return v;
	}
	if (job.rc !== 0 && !a.changed) {
		v["setup-refused"] = [sentence(job.error || "the set-up did not run")];
		return v;
	}
	if (a.moved)
		v["setup-moved"] = a.reconnected ? "The module now answers on " + host(a.address) + "." : sentence(job.error);
	else if (job.rc !== 0 && job.error)
		v["setup-moved"] = sentence(job.error);
	const rb = a.readback || {};
	const opt = (k) => ((((a.before || {}).settings || {})[k]) || {}).option;
	v["setup-result"] = (a.changed || []).map((k) => {
		const o = opt(k);
		const word = k === "root_password" ? "set" : !o || !(o in rb) ? "stored" : rb[o] === "same" ? "stored and read back"
			: "stored, but it reads back differently";
		return h("li", { class: rb[o] === "differs" ? "fail" : "ok" }, (API_LABEL[k] || k) + ": " + word);
	});
	return v;
};

// the password this login has after a set-up: the new one once the module took it, whatever a later step did; else null (as before)
R.newPassword = (job, login, values) => login === "root" && (((job.result || {}).apply || {}).password_set) ? values.root_password : null;

// what the session did -> the Done panel
R.done = function (s, h) {
	const v = {};
	const where = host(s.address) || s.address || "its address";
	v["done-lead"] = s.revision ? "The module runs Peter-Pon " + s.revision + " and answers on " + where + "."
		: "The module answers on " + where + ".";
	const w = [];
	const pl = (s.plan && s.plan.plan) || null;
	if (pl && s.installed) {
		for (const f of pl.flash || [])
			if (f.write !== false)
				w.push(slotWords(f.region));
		const keys = (pl.boot_settings || []).map((b) => b.key);
		if (keys.length)
			w.push((keys.length === 1 ? "boot setting " : "boot settings ") + keys.join(", "));
	}
	// the steps after the installation, as short nouns
	const im = (s.plan && s.plan.images) || {}, fs = s.plan && s.plan.situation === "free_slot";
	const LATER = { settings: "settings carried from " + slotWords(im.running || ""),
		copy: "copied to " + slotWords((fs ? im.running : im.other) || ""),
		language: "language of the module's pages",
		switch: "next start set to " + slotWords(((s.plan || {}).switch_to) || im.running || "") };
	for (const l of s.later || [])
		if (l.state === "done")
			w.push(LATER[l.id] || l.text);
	for (const k of s.setupChanged || [])
		w.push(API_LABEL[k] || k);
	v["done:written"] = w.length ? w.join("; ") : "nothing";
	const bk = s.plan && s.plan.backup, fb = ((((s.plan || {}).facts) || {}).backup) || {}, sa = s.plan && s.plan.settings_archive;
	v["done:backup"] = (bk && bk.files ? bk.files.length + " files in " + bk.folder : fb.complete && fb.required > 0
		? "made earlier and verified on the module" : "none made") + (sa ? "; saved settings " + sa.file : "");
	const undo = pl && s.installed ? cmds(h, pl.undo) : [];
	const first = s.installed && s.plan && s.plan.way_back_first ? [s.plan.way_back_first, h("br", {})] : [];
	const note = s.installed && s.plan && s.plan.way_back_note ? [h("br", {}), sentence(s.plan.way_back_note)] : [];
	const sw = s.installed && s.plan && s.plan.situation === "switch";
	// both images written and the copy done: the same release in both, the firmware that ran before only in the backup
	const both = s.installed && s.plan && (s.plan.choice || {}).where === "both" &&
		(s.later || []).some((l) => l.id === "copy" && l.state === "done");
	const backed = (bk && bk.files) || (fb.complete && fb.required > 0);
	v["done:undo"] = sw ? "Use Switch image again to return to " + slotWords(((s.plan.slot || {}).current) || "") + "."
		: both ? "Both images hold Peter-Pon " + (s.revision || (s.plan.release || {}).label || "") + ". The firmware that ran before " +
			(backed ? "is in the backup folder." : "was not backed up.")
		: s.installed && s.plan && s.plan.back_switch ? "Use Switch image again to return to " + slotWords(s.plan.back_switch) + "."
		: s.installed && s.plan && s.plan.back_none ? "None needed: " + slotWords(s.plan.back_none) + " still starts next."
		: first.concat(undo.length ? undo : ["—"]).concat(note);
	v["open-module"] = host(s.address) ? "http://" + (host(s.address).includes(":") ? "[" + host(s.address) + "]" : host(s.address)) + "/" : null;
	return v;
};

// the About document (GET /api/about: the facts the build gathered from the files that own them) -> the About panel. The
// people are drawn as the firmware's own About page draws them: a name as given, a GitHub handle a link to its profile, any
// other handle text with its service after it, a name with its own page a link to that page
R.about = function (d, h) {
	const v = {}, ln = d.links || {}, vias = d.vias || {};
	const out = (href, kids) => h("a", { href, target: "_blank", rel: "noopener noreferrer" }, kids);
	v["about:lead"] = [h("p", {}, d.program + " " + d.version + ", built for " + d.system + " on " + d.processor +
		(d.host_untested ? " — not yet tested on a real " + d.host_untested.computer : "") + "."),
		d.what ? h("p", {}, d.what) : null];
	v["about:parts"] = [h("dt", {}, d.program + " " + d.version), h("dd", {}, "this program — " + d.licence)].concat((d.parts || []).map((p) =>
		[h("dt", {}, p.name + " " + p.version), h("dd", {}, p.licence + (p.role ? " — " + p.role : ""))]).flat());
	v["about:links"] = [["Source code", ln.repo, "the project's public repository: the firmware and this program"],
		["Report a problem", ln.issues, "the repository's issues"], ["Discord", ln.discord, ln.discord_words]]
		.filter((l) => l[1]).map((l) => h("li", {}, out(l[1], l[0]), l[2] ? [" — ", h("small", {}, l[2])] : null));
	v["about:credits"] = (d.credits || []).map((c) => h("li", {}, c.url ? out(c.url, h("b", {}, c.name)) : h("b", {}, c.name),
		" — " + c.text));
	const handle = (p) => [p.via === "gh" ? out("https://github.com/" + p.handle, "@" + p.handle) : "@" + p.handle,
		h("small", { class: "via" }, vias[p.via] || p.via)];
	const who = (p) => h("span", { class: "who" }, !p.handle ? p.name : !p.name ? handle(p)
		: [p.page ? out(p.page, p.name) : p.name, " ("].concat(handle(p), [")"]));
	v["about:thanks"] = (d.thanks || []).map((g) => h("li", {}, h("b", {}, g.title), " — " + g.lead + " ",
		g.people.map((p, i) => (i ? [", ", who(p)] : who(p)))));
	v["about:licence"] = d.program + " is free software under " + d.licence + ". The libraries it is built with keep their own " +
		"licences; each text below travels with the program.";
	v["about:licences"] = (d.licences || []).map((l) => h("details", {}, h("summary", {}, l.name), h("pre", {}, l.text)));
	v.discord = ln.discord || null;
	return v;
};

// the About document -> the rail's Discord link, and the Connect page's line when this build's host has not been run on a real one
R.hostNote = function (d) {
	const u = d.host_untested;
	return { discord: (d.links || {}).discord || null,
		 "host-note": u ? "Note: this " + u.system + " build has not yet been tested on a real " + u.computer + "." : null };
};

// ---------------------------------------------------------------------------------------------------- for the tests
if (typeof module !== "undefined" && module.exports)
	module.exports = { makeH, R, SETUP_KEYS, host, clock, boot };

// ---------------------------------------------------------------------------------------------------- the wiring (browser)
if (typeof document !== "undefined" && typeof window !== "undefined" && !window.PONF_PREVIEW)
	document.addEventListener("DOMContentLoaded", () => boot(document));

// boot(doc[, offline]): wire the page; offline (a preview of the renderers, no program behind it) asks the API nothing.
// -> {apply, show, stage}: what puts a view into the page and moves between the panels
function boot(doc, offline) {
	const h = makeH(doc);
	const $ = (sel) => doc.querySelector(sel);
	const $$ = (sel) => Array.from(doc.querySelectorAll(sel));
	const S = { panel: "connect", done: new Set(), detect: null, release: null, planJob: 0, plan: null, installed: false,
		    setupChanged: [], revision: "", address: "" };

	// a view's value into its hook: text, nodes, {text, cls}, or null (hidden)
	const HOOK = {
		"f:board": '[data-f="board"]', "f:flash": '[data-f="flash"]', "f:firmware": '[data-f="firmware"]', slots: "[data-slots]",
		"plan:settings": '[data-plan="settings"]', "setup-lead": "[data-setup-lead]",
		"f:identity": '[data-f="identity"]', "f:hostkey": '[data-f="hostkey"]', "release-state": "[data-release-state]",
		"install-refused": "[data-install-refused]", experimental: "[data-experimental]", revisions: "[data-revisions]",
		"plan:flash": '[data-plan="flash"]', "plan:env": '[data-plan="env"]', "plan:next": '[data-plan="next"]',
		"plan:undo": '[data-plan="undo"]', "plan:backup": '[data-plan="backup"]', steps: "[data-steps]",
		lost: "[data-lost]", "run-end": "[data-run-end]", "setup-refused": "[data-setup-refused]",
		"setup-moved": "[data-setup-moved]", "setup-result": "[data-setup-result]", "done-lead": "[data-done-lead]",
		"done:written": '[data-done="written"]', "done:backup": '[data-done="backup"]', "done:undo": '[data-done="undo"]',
		"about:lead": '[data-about="lead"]', "about:parts": '[data-about="parts"]', "about:links": '[data-about="links"]',
		"about:credits": '[data-about="credits"]', "about:thanks": '[data-about="thanks"]', "about:licence": '[data-about="licence"]',
		"about:licences": '[data-about="licences"]', "install-lead": "[data-install-lead]", "install-title": "[data-install-title]",
		untested: "[data-untested]", "host-note": "[data-host-note]"
	};
	function put(el, val) {
		if (!el)
			return;
		if (val === null || val === undefined) {
			el.hidden = true;
			el.replaceChildren();
			return;
		}
		el.hidden = false;
		if (typeof val === "string")
			el.textContent = val;
		else if (Array.isArray(val))
			el.replaceChildren(...val.flat(Infinity).filter((x) => x !== null && x !== false && x !== undefined)
				.map((x) => (typeof x === "string" ? doc.createTextNode(x) : x)));
		else if (val.text !== undefined) {
			el.textContent = val.text;
			if (val.cls)
				el.className = val.cls;
		} else
			el.replaceChildren(val);
	}
	function apply(view) {
		for (const k of Object.keys(view)) {
			if (HOOK[k])
				put($(HOOK[k]), view[k]);
			else if (k.startsWith("now:"))
				put($('[data-now="' + k.slice(4) + '"]'), view[k]);
			else if (k.startsWith("state:"))
				put($('[data-state="' + k.slice(6) + '"]'), view[k]);
		}
		if (view.verdict !== undefined) {
			const p = $("[data-verdict]");
			p.firstChild.nodeValue = view.verdict;
			$("[data-verdict-why]").textContent = view["verdict-why"];
		}
		if (view.actions)
			for (const a of ["to-install", "to-setup", "to-upgrade", "to-switch"])
				$('[data-do="' + a + '"]').hidden = !view.actions.includes(a);
		if (view.models)
			$("#s-model").replaceChildren(...view.models);
		if (view["run-actions"] !== undefined)
			$("[data-run-actions]").hidden = !view["run-actions"];
		if (view.power !== undefined)
			$("[data-power]").hidden = !view.power;
		if (view.discord !== undefined) {
			const a = $("[data-discord]");
			a.hidden = !view.discord;
			if (view.discord)
				a.setAttribute("href", view.discord);
			else
				a.removeAttribute("href");
		}
		if (view["open-module"] !== undefined) {
			const a = $("[data-open-module]");
			a.hidden = !view["open-module"];
			if (view["open-module"])
				a.setAttribute("href", view["open-module"]);
			else
				a.removeAttribute("href");
		}
	}

	// ---- moving between panels: one open at a time; the rail says where, ticks the ones done
	const ORDER = ["connect", "module", "install", "setup", "done"];
	function show(name) {
		S.panel = name;
		for (const p of $$("[data-panel]"))
			p.hidden = p.dataset.panel !== name;
		for (const li of $$("[data-rail]")) {
			li.classList.toggle("now", li.dataset.rail === name);
			li.classList.toggle("done", S.done.has(li.dataset.rail) && li.dataset.rail !== name);
		}
		const where = $("[data-where]");
		where.hidden = !S.address;
		where.textContent = S.address ? host(S.address) || S.address : "";
	}
	function stage(name) {
		// the switch alone has its own title and button; the run's lead and the power line follow its end (R.runEnd)
		const sw = name !== "choose" && !!(S.plan && S.plan.situation === "switch");
		for (const s of $$("[data-stage]"))
			s.hidden = s.dataset.stage !== name;
		$("[data-install-title]").textContent = sw ? "Switch image" : "Install";
		$('[data-do="write"]').textContent = sw ? "Switch image" : "Write to the module";
		$("[data-install-lead]").textContent = name === "choose" ? "Choose the release you downloaded. The program checks every file in it before use."
			: name === "plan" ? "Review the plan below. Nothing on the module has been changed yet."
			: sw ? "The image switch is running." : "The installation is running.";
		$("[data-power]").hidden = true;
	}
	function busy(btn, on) {
		btn.classList.toggle("busy", on);
		btn.disabled = on;
	}

	// ---- the API
	async function call(method, path, body, headers) {
		const o = { method, headers: Object.assign({}, headers || {}), credentials: "same-origin", cache: "no-store" };
		if (body !== undefined) {
			if (body instanceof Blob)
				o.body = body;
			else {
				o.headers["Content-Type"] = "application/json";
				o.body = JSON.stringify(body);
			}
		}
		const r = await fetch(path, o);
		let j = null;
		try {
			j = await r.json();
		} catch (e) {
			j = { error: "Unexpected local error (status " + r.status + ")." };
		}
		return { status: r.status, j: j || {} };
	}
	function creds() {
		return { address: S.address || $("#c-address").value.trim(), login: $("#c-login").value.trim() || "root",
			 password: $("#c-password").value };
	}
	// the progress box, put where the job was started and filled from each answer. A text is written only when it changed, and
	// the box is never built again: its stripe keeps moving, and a screen reader hears what changed
	const P = $("[data-progress]");
	function progress(b) {
		const v = R.progress(b);
		P.hidden = !v;
		if (!v)
			return;
		P.className = "progress " + v.cls;
		for (const el of P.querySelectorAll("[data-p]"))
			if (el.textContent !== v[el.dataset.p])
				el.textContent = v[el.dataset.p];
		P.querySelector(".stop").hidden = !v.stop;
		P.querySelector(".fill").style.width = v.width + "%";
		const bar = P.querySelector('[role="progressbar"]');
		bar.setAttribute("aria-valuenow", v.value);
		bar.setAttribute("aria-valuetext", v.valuetext);
	}
	async function poll(id, at, onLive) {
		$('[data-progress-at="' + at + '"]').append(P);
		S.job = id;
		const at0 = window.scrollY;
		const pause = (ms) => new Promise((r) => setTimeout(r, ms));
		let steps = [], first = true, unanswered = 0;
		for (;;) {
			const j = await call("GET", "/api/job?id=" + id).then((a) => a.j, () => ({}));
			if (!j.state) {
				// one answer that did not come is asked for again; five in a row: the program has ended, nothing here moves any more,
				// and a run is one this page no longer follows
				if (++unanswered < 5) {
					await pause(1000);
					continue;
				}
				progress(null);
				return { state: "done", rc: 1, error: "ponfigurator is no longer running. Start it again and open the address it prints.",
					 result: at === "run" ? { lost: true, steps, last_step: (steps.slice(-1)[0] || {}).id, undo: (S.plan.plan || {}).undo } : null };
			}
			unanswered = 0;
			steps = (j.live || {}).steps || steps;
			progress(j.state !== "done" || at === "run" ? j.bar : null);
			if (first && !P.hidden && window.scrollY === at0)     // (once, and not under a reader who has moved the page since)
				P.scrollIntoView({ block: "nearest" });
			first = false;
			if (j.state === "done")
				return j;
			if (onLive)
				onLive(j);
			await pause(700);
		}
	}

	// ---- 1 connect
	async function detect(btn) {
		const c = creds();
		c.address = $("#c-address").value.trim();
		put($("[data-connect-error]"), null);
		if (!c.address) {
			put($("[data-connect-error]"), "Give the module's address.");
			return;
		}
		busy(btn, true);
		try {
			const { j } = await call("POST", "/api/detect", c);
			if (j.rc !== 0 || !j.detect) {
				put($("[data-connect-error]"), sentence(j.error || "the module did not answer"));
				return;
			}
			S.address = c.address;
			S.detect = j.detect;
			S.revision = (j.detect.firmware || {}).family === "peterpon" ? j.detect.firmware.revision : "";
			S.running = (j.detect.slots || {}).running || "";
			apply(R.module(j.detect, h));
			S.done.add("connect");
			show("module");
		} catch (e) {
			put($("[data-connect-error]"), "ponfigurator is no longer running. Start it again and open the address it prints.");
		} finally {
			busy(btn, false);
		}
	}

	// ---- 3 install
	function canPlan() {
		const needBackup = S.detect && (S.detect.verdict || {}).verdict === "supported";
		$('[data-do="plan"]').disabled = !S.release || (needBackup && !$("#i-backup").value.trim());
	}
	async function upload(file) {
		S.release = null;
		canPlan();
		langShow();
		put($("[data-install-refused]"), null);
		if (!file)
			return;
		$("[data-release-state]").textContent = "Checking " + file.name + " …";
		try {
			const { j } = await call("POST", "/api/release", file, { "Content-Type": "application/octet-stream",
										"X-Ponf-Filename": encodeURIComponent(file.name) });
			const v = R.release(j, h);
			apply(v);
			S.release = v.ok ? { id: j.release_id, label: j.label, languages: j.languages } : null;
			backupHint();
			langShow();
		} catch (e) {
			apply(R.release({ error: "The release could not be read. Choose the release again." }, h));
		}
		canPlan();
	}
	// the Where / Then start from / carry blocks: only what this module offers; Then start from and carry go with "the other image"
	function choicesShow() {
		const v = R.choices(S.detect || {}, h);
		S.carryOffered = v.carry;
		put($("[data-where-choices]"), v.where || []);
		$("[data-where-block]").hidden = !v.where;
		put($("[data-start-choices]"), v.start || []);
		$("[data-carry]").checked = true;
		choicesFollow();
		langShow();
	}
	function langShow() {
		const v = R.languages((S.release || {}).languages, S.detect, h);
		S.langFirst = v ? v.first : "";
		$("#i-lang").replaceChildren(...(v ? v.options : []));
		$("[data-lang-row]").hidden = !v;
	}
	function picked(name) {
		const r = $('input[name="' + name + '"]:checked');
		return r ? r.value : "";
	}
	function choicesFollow() {
		const other = picked("where") === "other";
		$("[data-start-block]").hidden = !other || !$("[data-start-choices]").children.length;
		$("[data-carry-row]").hidden = !(other && S.carryOffered);
		backupHint();
	}
	// what goes into the backup folder: the backup a replaced firmware requires, the saved settings, or an optional copy
	const HINT_REQUIRED = $("[data-backup-hint]").textContent;
	function backupHint() {
		const pp = S.detect && (S.detect.verdict || {}).verdict === "peterpon";
		// (with r708 or newer the module writes its settings along itself: no copy of them in the folder)
		const num = (r) => Number((/^r([0-9]+)/.exec(r || "") || [])[1] || 0);
		const itself = num(((S.detect || {}).firmware || {}).revision) >= 708 && num((S.release || {}).label) >= 708;
		const carry = picked("where") === "other" && S.carryOffered && $("[data-carry]").checked && !itself;
		$("[data-backup-hint]").textContent = !pp ? HINT_REQUIRED : carry
			? "The saved settings go here. They hold this module's identity: keep the folder, and do not share it."
			: "Optional: a copy of every flash partition, taken before the upgrade.";
	}
	async function plan(btn) {
		put($("[data-install-refused]"), null);
		busy(btn, true);
		try {
			const c = creds();
			const where = picked("where");
			const choice = where ? { where, start: where === "other" ? picked("start") : "", carry: $("[data-carry]").checked } : {};
			if (S.langFirst && $("#i-lang").value !== S.langFirst)
				choice.language = $("#i-lang").value;       // (only a language chosen here changes the module's setting)
			const { status, j } = await call("POST", "/api/install", Object.assign(c, { release_id: S.release.id,
												 backup: $("#i-backup").value.trim() }, choice));
			if (status !== 200) {
				put($("[data-install-refused]"), sentence(j.error));
				return;
			}
			const job = await poll(j.job, "choose");
			if (job.rc !== 0 || !job.confirmable) {
				apply(R.refusal(job, h));
				return;
			}
			S.planJob = job.id;
			S.plan = job.result;
			apply(R.plan(job.result, h));
			$("[data-confirm]").checked = false;
			$('[data-do="write"]').disabled = true;
			stage("plan");
		} finally {
			busy(btn, false);
			canPlan();
		}
	}
	async function write(btn) {
		busy(btn, true);
		stage("run");
		const steps = R.allSteps(S.plan);
		progress(null);
		apply({ lost: null, "run-end": null, "run-actions": false, steps: R.steps(steps, [], h).steps });
		const { status, j } = await call("POST", "/api/install/confirm", { job: S.planJob });
		if (status !== 200) {
			apply({ "run-end": [sentence(j.error)] });
			busy(btn, false);
			return;
		}
		const job = await poll(j.job, "run", (live) => apply(R.live(steps, live.live, h)));
		apply(R.runEnd(steps, job, h));
		const doc = job.result || {};
		if (doc.lost)
			progress(null);                             /* (where it stopped is where this program lost sight of it, not the module) */
		if (job.rc === 0) {
			S.installed = true;
			S.later = doc.later || [];
			S.done.add("install");
			const now = doc.now || {};
			S.revision = (now.firmware || {}).revision || S.revision;
			S.running = ((now.slots || {}).running) || S.running;
			if (doc.restart && doc.restart.address) {
				S.address = doc.restart.address;
				$("#c-address").value = S.address;
			}
			if (doc.restart && doc.restart.empty_password) {
				$("#c-login").value = "root";
				$("#c-password").value = "";
			}
		}
		busy(btn, false);
	}

	// the switch alone: the firmware's slot switch, its plan from the firmware's slot state, one confirmation
	async function switchPlan(btn) {
		const n = ((S.detect.slots || {}).images || []).find((x) => !x.runs);
		busy(btn, true);
		try {
			const { status, j } = await call("POST", "/api/start", Object.assign(creds(), { image: n ? n.name : "" }));
			const job = status === 200 ? await poll(j.job, "module") : { rc: 2, error: j.error };
			stage("choose");
			show("install");
			if (job.rc !== 0 || !job.confirmable) {
				apply(R.refusal(job, h));
				return;
			}
			S.planJob = job.id;
			S.plan = job.result;
			apply(R.plan(job.result, h));
			$("[data-confirm]").checked = false;
			$('[data-do="write"]').disabled = true;
			stage("plan");
		} finally {
			busy(btn, false);
		}
	}

	// ---- 4 set up
	async function setupOpen() {
		show("setup");
		const run = S.running ? slotWords(S.running) : "";
		apply({ "setup-lead": (run && run !== "linux" ? "These settings belong to " + run + ", the one running now. "
			: "These settings belong to the firmware that runs now. ") +
			"Only what you fill in is changed. An empty field leaves that setting as it is." });
		apply({ "setup-refused": null, "setup-moved": null, "setup-result": null });
		const { status, j } = await call("POST", "/api/setup", creds());
		if (status !== 200) {
			apply({ "setup-refused": [sentence(j.error)] });
			return;
		}
		const job = await poll(j.job, "setup-open");
		if (job.rc !== 0 || !job.result) {
			apply({ "setup-refused": [sentence(job.error || "the module's settings could not be read")] });
			return;
		}
		S.revision = job.result.revision || S.revision;
		apply(R.setupState(job.result.state, h));
	}
	function passMatch() {
		const a = $("#s-pass").value, b = $("#s-pass2").value;
		$("[data-pass-match]").textContent = !a && !b ? "" : a === b ? "The passwords match" : "The passwords do not match";
		$('[data-do="apply"]').disabled = a !== b;
	}
	async function applySetup(btn) {
		const values = {};
		for (const el of $$("[data-panel=setup] [data-key]")) {
			const val = el.value.trim();
			if (val && SETUP_KEYS[el.dataset.key])
				values[SETUP_KEYS[el.dataset.key][0]] = val;
		}
		apply({ "setup-refused": null, "setup-moved": null, "setup-result": null });
		if (!Object.keys(values).length) {
			apply({ "setup-refused": ["Nothing to change: fill in what should change."] });
			return;
		}
		busy(btn, true);
		try {
			const { status, j } = await call("POST", "/api/setup", Object.assign(creds(), { values }));
			if (status !== 200) {
				apply({ "setup-refused": [sentence(j.error)] });
				return;
			}
			const job = await poll(j.job, "setup");
			const view = R.setupResult(job, h);
			apply(view);
			const a = (job.result || {}).apply || {};
			if (a.moved && a.reconnected) {
				S.address = a.address;
				$("#c-address").value = a.address;
			}
			const pw = R.newPassword(job, creds().login, values);
			if (pw !== null)
				$("#c-password").value = pw;
			if (job.rc === 0) {
				S.setupChanged = a.changed || [];
				for (const el of $$("[data-panel=setup] input")) {
					el.value = "";
					el.dispatchEvent(new Event("input"));
				}
				passMatch();
				S.done.add("setup");
				toDone();
			}
		} finally {
			busy(btn, false);
		}
	}
	function toDone() {
		apply(R.done(S, h));
		S.done.add("done");
		show("done");
	}

	// ---- the buttons
	const DO = {
		detect: (b) => detect(b),
		look: () => { show("connect"); detect($('[data-do="detect"]')); },
		"to-connect": () => { S.detect = null; S.release = null; S.plan = null; S.installed = false; S.setupChanged = []; S.address = "";
			S.done.clear(); show("connect"); },
		"to-module": () => show("module"),
		about: () => aboutOpen(),
		"about-back": () => show(S.back || "connect"),
		"to-install": () => { stage("choose"); choicesShow(); show("install"); canPlan(); },
		"to-upgrade": () => { stage("choose"); choicesShow(); show("install"); canPlan(); },
		"to-switch": (b) => switchPlan(b),
		"to-setup": () => setupOpen(),
		plan: (b) => plan(b),
		unplan: () => stage("choose"),
		write: (b) => write(b),
		"after-run": () => (S.revision ? setupOpen() : toDone()),
		apply: (b) => applySetup(b),
		"stop-job": (b) => { b.hidden = true; call("POST", "/api/job/stop", { job: S.job }).catch(() => {}); },
		"skip-setup": () => toDone()
	};
	doc.addEventListener("click", (ev) => {
		const t = ev.target.closest("[data-do], [data-reveal], [data-quit]");
		if (!t)
			return;
		if (t.dataset.reveal !== undefined) {
			const inp = doc.getElementById(t.dataset.reveal);
			inp.type = inp.type === "password" ? "text" : "password";
			t.textContent = inp.type === "password" ? "Show" : "Hide";
		} else if (t.dataset.quit !== undefined) {
			call("POST", "/api/quit", {}).finally(() => {
				for (const b of $$("button, input, select"))
					b.disabled = true;
				const w = $("[data-where]");
				w.hidden = false;
				w.textContent = "The program has stopped: this tab can be closed.";
			});
		} else if (DO[t.dataset.do] && !t.disabled)
			DO[t.dataset.do](t);
	});
	for (const b of $$("[data-reveal]")) {
		const inp = doc.getElementById(b.dataset.reveal);
		const follow = () => {
			b.hidden = !inp.value;
			if (!inp.value) {
				inp.type = "password";
				b.textContent = "Show";
			}
		};
		inp.addEventListener("input", follow);
		follow();
	}
	$("[data-carry]").addEventListener("change", backupHint);
	$("#i-release").addEventListener("change", (ev) => upload(ev.target.files[0]));
	$("#i-backup").addEventListener("input", canPlan);
	$("[data-where-choices]").addEventListener("change", choicesFollow);
	$("[data-confirm]").addEventListener("change", (ev) => { $('[data-do="write"]').disabled = !ev.target.checked; });
	$("#s-pass").addEventListener("input", passMatch);
	$("#s-pass2").addEventListener("input", passMatch);
	$("#c-password").addEventListener("keydown", (ev) => { if (ev.key === "Enter") detect($('[data-do="detect"]')); });

	// the About panel: not a step of the rail; Back returns to the panel that was open
	function aboutOpen() {
		const open = () => {
			if (S.panel !== "about")
				S.back = S.panel;
			apply(R.about(S.about, h));
			show("about");
		};
		if (S.about)
			open();
		else if (!offline)
			call("GET", "/api/about").then(({ j }) => { S.about = j; open(); }).catch(() => {});
	}

	if (!offline)
		call("GET", "/api/about").then(({ j }) => { S.about = j; apply(R.hostNote(j)); }).catch(() => {});
	if (!offline)
		call("GET", "/api/defaults").then(({ j }) => {
			$("[data-version]").textContent = j.version || "—";
			if (j.backup_folder && !$("#i-backup").value)
				$("#i-backup").value = j.backup_folder;
		}).catch(() => {});
	show("connect");
	return { apply, show, stage, S, choicesShow, aboutOpen, poll, progress };
}
