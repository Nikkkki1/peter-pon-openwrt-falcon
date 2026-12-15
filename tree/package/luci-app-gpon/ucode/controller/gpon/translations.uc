// SPDX-License-Identifier: Apache-2.0
'use strict';

import { load_catalog, change_catalog, get_translations, hash } from 'luci.core';
import { glob, stat, open, rename, unlink, readfile } from 'fs';

const I18N_DIR = '/usr/lib/lua/luci/i18n';
const CACHE_PREFIX = '/tmp/luci-translations.';

function generate() {
	let parts = [ 'window.TR={' ];

	get_translations((key, val) => push(parts, sprintf('"%08x":%J,', key, val)));
	push(parts, '};');

	return join('', parts);
}

// the key of the catalogue files lmo_load_catalog() reads for `lang` (fnmatch "*.<lang>.lmo" in I18N_DIR); null = none
function catalogue_key(lang) {
	let h = 0x1b756362, n = 0;

	for (let path in glob(`${I18N_DIR}/*.${lang}.lmo`)) {
		let st = stat(path);

		if (st) {
			h = hash(sprintf('%s|%x|%x|%x', path, st.inode, st.mtime, st.size), h);
			n++;
		}
	}

	return n ? sprintf('%08x', h) : null;
}

function store(path, body) {
	let tmp = sprintf('%s.%d.tmp', path, clock()[1]);
	let fh = open(tmp, 'w', 0644);
	let ok = fh && fh.write(body) == length(body);

	if (fh)
		ok = fh.close() && ok;

	if (ok && rename(tmp, path))
		return true;

	unlink(tmp);

	return false;
}

return {
	action_translations: function(reqlang) {
		// luci-base's selection, unchanged (modules/luci-base/ucode/controller/admin/index.uc, action_translations), made only
		// where the catalogue is walked: a cached answer is the file's bytes, and nothing after this action reads the catalogue
		const select = () => {
			if (reqlang != null && reqlang != dispatcher.lang) {
				load_catalog(reqlang, I18N_DIR);
				change_catalog(reqlang);
			}
		};

		http.prepare_content('application/javascript; charset=UTF-8');

		let lang = reqlang ?? dispatcher.lang;
		let key = (type(lang) == 'string' && length(lang) <= 9 && match(lang, /^[a-z0-9][a-z0-9_-]*$/))
			? catalogue_key(lang) : null;

		if (key == null) {
			select();
			http.write(generate());
			return;
		}

		let path = `${CACHE_PREFIX}${lang}.${key}.js`;
		let body = readfile(path);

		if (!length(body)) {
			select();
			body = generate();

			if (store(path, body))
				for (let old in glob(`${CACHE_PREFIX}${lang}.*.js`))
					if (old != path)
						unlink(old);
		}

		http.write(body);
	}
};
