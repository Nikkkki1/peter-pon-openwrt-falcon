// SPDX-License-Identifier: GPL-2.0-only
'use strict';

const fs = require('fs');

function read_kb() {
	const dir = sourcepath(0, true);
	// installed beside this file; the source tree; the install path (a bytecode program may record its build-time path)
	for (let p in [ dir + '/kb.json', dir + '/../kb/kb.json', '/usr/share/omci-ng/assist/kb.json' ]) {
		const t = fs.readfile(p);
		if (t == null)
			continue;
		let d = null;
		try { d = json(t); } catch (e) { d = null; }
		if (type(d) == 'object' && d.kb == 1)
			return d;
	}
	return null;
}

const D = read_kb();
const VENDORS = (D && type(D.vendors) == 'object') ? D.vendors : {};
const OWNERS = (D && type(D.owners) == 'array') ? D.owners : [];
const VSPEC = (D && type(D.vendor_specific) == 'array') ? D.vendor_specific : [];
const KEYED = (D && type(D.olt_keyed_from) == 'int') ? D.olt_keyed_from : 65280;
// the classes below KEYED that collide too ([from, to] pairs; kb_check holds them to the owners rows)
const KEYED_ALSO = (D && type(D.olt_keyed_classes) == 'array') ?
	map(filter(D.olt_keyed_classes, (r) => type(r) == 'object' && type(r.from) == 'int' && type(r.to) == 'int'), (r) => [ r.from, r.to ]) : [];
const NAMES = (D && type(D.g988_names) == 'object') ? D.g988_names : {};

function vendor(id) {
	const v = (type(id) == 'string') ? VENDORS[id] : null;
	return (type(v) == 'object' && type(v.name) == 'string') ? v : null;
}

function vendor_name(id) {
	const v = vendor(id);
	return v ? v.name : null;
}

function vendor_aka(id) {
	const v = vendor(id);
	return (v && type(v.aka) == 'string') ? v.aka : null;
}

function vendor_label(id) {
	const v = vendor(id);
	if (!v)
		return null;
	return (type(v.aka) == 'string') ? sprintf('%s (%s)', v.name, v.aka) : v.name;
}

function vendor_of_hex(h) {
	if (type(h) != 'string' || !match(h, /^[0-9a-fA-F]{8}$/))
		return null;
	let s = '';
	for (let i = 0; i < 8; i += 2) {
		const c = hex(substr(h, i, 2));
		if (c < 0x21 || c > 0x7e)
			return null;
		s += chr(c);
	}
	return s;
}

function same_maker(a, b) {
	const x = vendor_name(a), y = vendor_name(b);
	return x != null && x == y;
}

function vendor_specific(c) {
	if (type(c) != 'int')
		return false;
	for (let r in VSPEC)
		if (type(r) == 'array' && c >= r[0] && c <= r[1])
			return true;
	return false;
}

function olt_keyed(c) {
	if (type(c) != 'int')
		return false;
	if (c >= KEYED)
		return true;
	for (let r in KEYED_ALSO)
		if (c >= r[0] && c <= r[1])
			return true;
	return false;
}

// olt_vendor: the OLT's vendor id (4 characters) or null. A class that is not keyed has one meaning: its first row decides,
// for every OLT. For a keyed class only a row of the OLT's own maker does, so with the OLT unknown — or a maker no row names
// for the class — it is 'vendor-specific'; a row without a maker (an owner text) is never applied there. Never a maker picked
// by the class alone
function class_owner(c, olt_vendor) {
	if (type(c) != 'int')
		return null;
	const keyed = olt_keyed(c);
	for (let o in OWNERS) {
		if (type(o) != 'object' || c < o.from || c > o.to)
			continue;
		if (keyed && !(type(o.vendor) == 'string' && same_maker(o.vendor, olt_vendor)))
			continue;
		return (type(o.owner) == 'string') ? o.owner : vendor_label(o.vendor);
	}
	return vendor_specific(c) ? 'vendor-specific' : null;
}

// what the OLT asked for, in G.988's words — only for a standard class (a vendor class is named by its maker)
function g988_name(c) {
	if (type(c) != 'int' || vendor_specific(c))
		return null;
	const n = NAMES['' + c];
	return (type(n) == 'string' && n != '') ? n : null;
}


return {
	ok: D != null, vendor_name: vendor_name, vendor_aka: vendor_aka, vendor_of_hex: vendor_of_hex,
	vendor_specific: vendor_specific, class_owner: class_owner, olt_keyed: olt_keyed, same_maker: same_maker,
	g988_name: g988_name
};
