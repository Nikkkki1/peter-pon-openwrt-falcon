// SPDX-License-Identifier: GPL-2.0-only
/*
 * add-languages: builds languages for the web interface into this release's firmware file.
 *
 *     add-languages [--default CODE] [--output FILE] FIRMWARE.bin CODE [CODE...]
 *     add-languages --list | --help | --version
 *     add-languages                      (no arguments, e.g. a double-click: asks, then waits for Enter)
 *
 * What it does — and refuses to do anything it has not proven:
 *   1. the firmware file must be the ONE this program was prepared for (size + sha256 of the whole file, carried in the
 *      program), its kernel header and data checksums, the padding and the metadata checksum all as the build writes them;
 *   2. it reads the file system with erofs-utils' own reader into memory and REBUILDS it, unchanged, with erofs-utils'
 *      own mkfs and the build's options: the result must be the release's file system byte for byte, or nothing is
 *      written (this is what proves the program behaves on THIS computer as the build did);
 *   3. it adds the languages as the build would have (apkdb.c), builds the new file system the same way, reads it back
 *      and compares every path, type, mode, owner, content and link target with what it meant to write;
 *   4. the result must fit the flash slot as the build and the module's own upgrade check require (<= 7424 KiB, at
 *      least 5 erase blocks left for the settings); then it writes the new firmware file — the kernel and the metadata
 *      unchanged, the padding and the metadata checksum as the build makes them — reads the written file back, checks
 *      it again, and only then gives it its name. The input file is never changed.
 * Exit codes: 0 written · 1 a check or a write failed (nothing written) · 2 usage · 3 not this release's firmware file
 * (or damaged / truncated) · 4 unknown language · 5 does not fit the flash · 6 this program cannot work here.
 */
#include "lr.h"
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>
#endif

/* include/image.mk Image/mkfs/erofs + target/linux/lantiq/image/falcon.mk (kernel 6.18): EROFSCOMP, -C$(EROFS_PCLUSTERSIZE),
 * EROFSOPT (-T$(SOURCE_DATE_EPOCH) --ignore-mtime, -x-1); -b4096 = the default block size of the build host (its page
 * size); --tar=f because the tree is a tar stream here, which reproduces the build's directory-input image exactly.
 * mkfs() adds -T and --order-hints (the build's boot order list resolved for the tree being packed: order_hints, tree.c). */
const char *const mkfs_opts[] = {
	"-zlzma,level=109,dictsize=524288", "-C524288", "-Efragments,dedupe,ztailpacking,force-inode-compact", "-Uclear",
	"--all-root", "--ignore-mtime", "-x-1", "-b4096", "--quiet", "--tar=f", NULL,
};

static const char *usage_text =
	"Usage: add-languages [--default CODE] [--output FILE] FIRMWARE.bin CODE [CODE...]\n"
	"       add-languages --list\n"
	"       add-languages            (no arguments: it asks)\n"
	"\n"
	"Builds languages for the web interface into this release's firmware file, as if the firmware\n"
	"had been built with them. The original file is not changed; a new file is written beside it\n"
	"(or to --output). Install the new file like any firmware upgrade.\n"
	"\n"
	"  CODE            a language code from --list (for example: pt ru zh-cn)\n"
	"  --default CODE  the web interface opens in this language (one of the CODEs). On an upgrade\n"
	"                  that keeps the settings, only where no language was chosen on the module.\n"
	"  --output FILE   where to write the new firmware file\n"
	"  --list          the languages this program carries, and the firmware file it fits\n"
	"  --help          this text\n"
	"  --version       the release this program belongs to\n"
	"\n"
	"Exit codes: 0 done; 1 a check or a write failed (nothing written); 2 wrong arguments;\n"
	"3 not this release's firmware file, or a damaged one; 4 unknown language; 5 the languages\n"
	"do not fit the flash; 6 this program cannot work on this computer.\n";

static bool interactive_mode;

static void pause_if_interactive(void)
{
	char line[16];

	if (!interactive_mode)
		return;
	printf("\nPress Enter to close.");
	fflush(stdout);
	if (!read_line(line, sizeof(line)))
		return;
}

static void cleanup_dir(const char *dir)
{
	static const char *const names[] = { "base.erofs", "base.tar", "check_in.tar", "check.erofs", "new_in.tar",
					     "new.erofs", "back.tar", "check.order", "new.order", NULL };
	size_t i;

	for (i = 0; names[i]; i++) {
		char *p = path_join(dir, names[i]);

		remove_file(p);
		free(p);
	}
	remove_dir(dir);
}

static char *g_workdir;

static __attribute__((noreturn)) void fail(int rc, const char *fmt, const char *arg)
{
	char msg[1024];

	/* LR_KEEPTMP (diagnosis only): leave the temporary files for a comparison with another computer's */
	if (g_workdir && !getenv("LR_KEEPTMP"))
		cleanup_dir(g_workdir);
	else if (g_workdir)
		fprintf(stderr, "add-languages: temporary files kept in %s\n", g_workdir);
	/* ONE write: a console host may split separate writes into separate lines (PowerShell's native stderr) */
	snprintf(msg, sizeof(msg), fmt, arg);
	fprintf(stderr, "add-languages: %s\n", msg);
	fflush(stderr);
	pause_if_interactive();
	exit(rc);
}


/* mkfs of the tar stream IN (tree t) into OUT, its files packed in the image build's order (falcon.mk Image/mkfs/erofs:
 * erofs_order_resolve.py's list, then mkfs.erofs --order-hints): order_hints() makes the list for t from the
 * release's, written to ORDER_PATH */
static void mkfs(const char *out, const char *in, uint64_t epoch, struct tree *t, const struct buf *order,
		 const char *order_path)
{
	const char *args[32];
	char tflag[32], err[512], *oflag;
	struct buf hints;
	size_t n = 0, i;
	int rc;

	if (order_hints(t, order, &hints, err, sizeof(err)))
		fail(RC_BROKEN, "%s", err);
	if (write_file(order_path, hints.p, hints.n))
		fail(RC_FAIL, "cannot write the temporary file %s", order_path);
	buf_free(&hints);
	oflag = xmalloc(strlen(order_path) + 16);
	sprintf(oflag, "--order-hints=%s", order_path);
	snprintf(tflag, sizeof(tflag), "-T%llu", (unsigned long long)epoch);
	args[n++] = "--x-mkfs";
	for (i = 0; mkfs_opts[i]; i++)
		args[n++] = mkfs_opts[i];
	args[n++] = tflag;
	args[n++] = oflag;
	args[n++] = out;
	args[n++] = in;
	args[n] = NULL;
	remove_file(out);
	rc = run_child(args, err, sizeof(err));
	free(oflag);
	if (rc < 0)
		fail(RC_BROKEN, "%s", err);
	if (rc)
		fail(RC_FAIL, "%s", "building the file system failed (see the message above); nothing was written");
}

static void read_tree(const char *img, const char *tarpath, struct buf *tar)
{
	const char *args[] = { "--x-read", img, tarpath, NULL };
	char err[256];
	int rc = run_child(args, err, sizeof(err));

	if (rc < 0)
		fail(RC_BROKEN, "%s", err);
	if (rc)
		fail(RC_FAIL, "%s", "reading the file system failed (see the message above); nothing was written");
	if (read_file(tarpath, tar))
		fail(RC_FAIL, "cannot read the temporary file %s", tarpath);
}

static char *default_output(const char *in, char **codes, size_t n)
{
	size_t len = strlen(in), i, extra = 0;
	char *o;

	for (i = 0; i < n; i++)
		extra += strlen(codes[i]) + 1;
	o = xmalloc(len + extra + 8);
	strcpy(o, in);
	if (len > 4 && !strcmp(o + len - 4, ".bin"))
		o[len - 4] = 0;
	for (i = 0; i < n; i++) {
		strcat(o, "-");
		strcat(o, codes[i]);
	}
	strcat(o, ".bin");
	return o;
}

struct job {
	const char *firmware;
	char *output;
	char **codes;
	size_t ncodes;
	const char *defcode;
};

static int repack(struct payload *pl, struct job *jb)
{
	struct buf in = { 0 }, tar = { 0 }, mkin = { 0 }, cmp1 = { 0 }, img = { 0 }, outb = { 0 }, back = { 0 }, again = { 0 };
	struct fwimage fw, fw2;
	struct tree t;
	struct lang **langs = xcalloc(jb->ncodes, sizeof(*langs));
	const struct lang *dl = NULL;
	char err[512], shahex[65], *tmpout, *p_base, *p_btar, *p_cin, *p_chk, *p_nin, *p_new, *p_back, *p_cord, *p_nord;
	uint8_t digest[32];
	size_t i, free_blocks;
	int r;

	for (i = 0; i < jb->ncodes; i++) {
		langs[i] = payload_lang(pl, jb->codes[i]);
		if (jb->defcode && !strcmp(jb->defcode, jb->codes[i]))
			dl = langs[i];
	}
	r = read_file(jb->firmware, &in);
	if (r)
		fail(RC_USAGE, "cannot read the firmware file %s", jb->firmware);
	sha256(in.p, in.n, digest);
	if (in.n != pl->image_size || memcmp(digest, pl->image_sha256, 32)) {
		if (in.n < pl->image_size && in.n > 0)
			fail(RC_WRONG_IMAGE, "%s is shorter than this release's firmware file: it is cut off (download it again)",
			     jb->firmware);
		fprintf(stderr, "add-languages: this program belongs to release %s and works only on its firmware file\n"
				"  %s (%llu bytes).\n", pl->label, pl->image_name, (unsigned long long)pl->image_size);
		fail(RC_WRONG_IMAGE, "%s is another firmware file, or a damaged copy", jb->firmware);
	}
	if (fw_parse(in.p, in.n, &fw, err, sizeof(err)))
		fail(RC_WRONG_IMAGE, "%s", err);
	if (!strcmp(jb->output, jb->firmware))
		fail(RC_USAGE, "%s", "--output must not be the firmware file itself");

	/* a private folder for the temporary files (liberofs' own ones too: TMPDIR for the children) */
	{
		char name[96];

		snprintf(name, sizeof(name), "add-languages-%lu-%lu", (unsigned long)
#ifdef _WIN32
			 GetCurrentProcessId(),
#else
			 getpid(),
#endif
			 (unsigned long)time(NULL));
		g_workdir = path_join(temp_root(), name);
		if (make_dir(g_workdir))
			fail(RC_FAIL, "cannot make a temporary folder in %s", temp_root());
#ifdef _WIN32
		{
			char *e = xmalloc(strlen(g_workdir) + 8);

			sprintf(e, "TMPDIR=%s", g_workdir);
			_putenv(e);
		}
#else
		setenv("TMPDIR", g_workdir, 1);
#endif
	}
	p_base = path_join(g_workdir, "base.erofs");
	p_btar = path_join(g_workdir, "base.tar");
	p_cin = path_join(g_workdir, "check_in.tar");
	p_chk = path_join(g_workdir, "check.erofs");
	p_nin = path_join(g_workdir, "new_in.tar");
	p_new = path_join(g_workdir, "new.erofs");
	p_back = path_join(g_workdir, "back.tar");
	p_cord = path_join(g_workdir, "check.order");
	p_nord = path_join(g_workdir, "new.order");

	say("Reading %s ...", jb->firmware);
	if (write_file(p_base, in.p + fw.kernel_len, fw.rootfs_len))
		fail(RC_FAIL, "cannot write the temporary file %s", p_base);
	read_tree(p_base, p_btar, &tar);
	if (tar_read_tree(tar.p, tar.n, &t, err, sizeof(err)))
		fail(RC_FAIL, "%s", err);
	buf_free(&tar);

	say("Checking that this computer rebuilds the firmware exactly ...");
	if (tar_write_tree(&t, fw.build_time, &mkin, err, sizeof(err)))
		fail(RC_FAIL, "%s", err);
	if (write_file(p_cin, mkin.p, mkin.n))
		fail(RC_FAIL, "cannot write the temporary file %s", p_cin);
	buf_free(&mkin);
	mkfs(p_chk, p_cin, fw.build_time, &t, &pl->order, p_cord);
	if (read_file(p_chk, &cmp1))
		fail(RC_FAIL, "cannot read the temporary file %s", p_chk);
	if (cmp1.n != fw.rootfs_len || memcmp(cmp1.p, in.p + fw.kernel_len, fw.rootfs_len))
		fail(RC_BROKEN, "%s", "this computer does not rebuild the release's file system byte for byte, so this program "
			   "cannot be trusted here; nothing was written");
	buf_free(&cmp1);

	say("Adding %zu language(s) ...", jb->ncodes);
	if (apply_langs(&t, langs, jb->ncodes, dl ? dl->key : NULL, dl ? dl->name : NULL, err, sizeof(err)))
		fail(RC_FAIL, "%s", err);
	if (tar_write_tree(&t, fw.build_time, &mkin, err, sizeof(err)))
		fail(RC_FAIL, "%s", err);
	if (write_file(p_nin, mkin.p, mkin.n))
		fail(RC_FAIL, "cannot write the temporary file %s", p_nin);
	buf_free(&mkin);
	mkfs(p_new, p_nin, fw.build_time, &t, &pl->order, p_nord);
	if (read_file(p_new, &img))
		fail(RC_FAIL, "cannot read the temporary file %s", p_new);
	if (fw_fits(fw.kernel_len, img.n, &free_blocks, err, sizeof(err)))
		fail(RC_TOO_BIG, "%s: choose fewer languages", err);

	say("Checking the new file system ...");
	read_tree(p_new, p_back, &back);
	if (tar_write_tree(&t, 0, &mkin, err, sizeof(err)))
		fail(RC_FAIL, "%s", err);
	if (back.n != mkin.n || memcmp(back.p, mkin.p, mkin.n))
		fail(RC_FAIL, "%s", "the new file system does not read back as intended; nothing was written");
	buf_free(&back);
	buf_free(&mkin);

	fw_assemble(&fw, img.p, img.n, &outb);
	if (outb.n > SLOT_IMAGE0)
		fail(RC_TOO_BIG, "%s", "the new firmware file is larger than the flash slot: choose fewer languages");
	if (fw_parse(outb.p, outb.n, &fw2, err, sizeof(err)))
		fail(RC_FAIL, "the new firmware file does not pass its own checks: %s", err);
	if (fw2.kernel_len != fw.kernel_len || memcmp(outb.p, in.p, fw.kernel_len) || fw2.rootfs_len != img.n ||
	    memcmp(outb.p + fw2.kernel_len, img.p, img.n) || fw2.meta_len != fw.meta_len ||
	    memcmp(outb.p + fw2.meta_off, in.p + fw.meta_off, fw.meta_len) || fw2.build_time != fw.build_time)
		fail(RC_FAIL, "%s", "the new firmware file is not laid out as intended; nothing was written");

	tmpout = xmalloc(strlen(jb->output) + 8);
	sprintf(tmpout, "%s.part", jb->output);
	if (write_file(tmpout, outb.p, outb.n)) {
		remove_file(tmpout);
		fail(RC_FAIL, "cannot write %s", tmpout);
	}
	if (read_file(tmpout, &again) || again.n != outb.n || memcmp(again.p, outb.p, outb.n)) {
		remove_file(tmpout);
		fail(RC_FAIL, "%s", "the written file does not read back identical; nothing was kept");
	}
	if (rename_file(tmpout, jb->output)) {
		remove_file(tmpout);
		fail(RC_FAIL, "cannot give the new file its name %s", jb->output);
	}
	cleanup_dir(g_workdir);
	g_workdir = NULL;
	sha256(outb.p, outb.n, digest);
	hex(digest, 32, shahex);
	say("");
	say("Written: %s", jb->output);
	{
		struct buf l = { 0 };

		for (i = 0; i < jb->ncodes; i++) {
			if (i)
				buf_adds(&l, ", ");
			buf_adds(&l, langs[i]->name);
		}
		say("  languages: %s", l.p);
		buf_free(&l);
	}
	if (dl)
		say("  opens in:  %s", dl->name);
	else
		say("  opens in:  the browser's language (as before)");
	say("  size: %zu bytes; %zu erase blocks (%zu KiB) left for the settings", outb.n, free_blocks, free_blocks * 64);
	say("  sha256: %s", shahex);
	buf_free(&outb);
	buf_free(&img);
	buf_free(&in);
	free(langs);
	return RC_OK;
}

static void list_langs(struct payload *pl, FILE *f)
{
	size_t i;

	for (i = 0; i < pl->nlangs; i++)
		fprintf(f, "  %-7s %s\n", pl->langs[i].code, pl->langs[i].name);
}

static char *trim(char *s)
{
	size_t n;

	while (*s == ' ' || *s == '\t')
		s++;
	n = strlen(s);
	while (n && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t'))
		s[--n] = 0;
	if (n >= 2 && s[0] == '"' && s[n - 1] == '"') {	/* a path dragged onto the window comes quoted */
		s[n - 1] = 0;
		s++;
	}
	return s;
}

static char *ask(const char *q)
{
	static char line[4096];

	printf("%s", q);
	fflush(stdout);
	if (!read_line(line, sizeof(line)))
		fail(RC_USAGE, "%s", "no answer (input closed)");
	return trim(line);
}

static char *find_firmware(struct payload *pl)
{
	char *d1 = dir_of(self_path()), *d2 = dir_of(d1);
	const char *dirs[] = { d1, d2, NULL };
	size_t i;

	for (i = 0; dirs[i]; i++) {
		char *p = path_join(dirs[i], pl->image_name);

		if (file_exists(p))
			return p;
		free(p);
	}
	return NULL;
}

static int split_codes(char *s, char ***out)
{
	char **v = NULL, *tok;
	int n = 0;

	for (tok = strtok(s, " ,;\t"); tok; tok = strtok(NULL, " ,;\t")) {
		v = realloc(v, (size_t)(n + 1) * sizeof(*v));
		v[n++] = xstrdup(tok);
	}
	*out = v;
	return n;
}

static int interactive(struct payload *pl)
{
	struct job jb = { 0 };
	char *fwp, *a;
	size_t i;

	printf("add-languages, release %s\n"
	       "Builds languages for the web interface into the firmware file of this release.\n\n", pl->label);
	fwp = find_firmware(pl);
	if (fwp) {
		printf("Firmware file: %s\n", fwp);
	} else {
		printf("The firmware file %s was not found next to this program.\n", pl->image_name);
		a = ask("Drag it into this window (or type its path) and press Enter: ");
		if (!*a)
			fail(RC_USAGE, "%s", "no firmware file given");
		fwp = xstrdup(a);
	}
	printf("\nLanguages:\n");
	list_langs(pl, stdout);
	for (;;) {
		char **codes;
		int n = split_codes(ask("\nType the codes of the languages to add, separated by spaces: "), &codes);
		bool ok = n > 0;

		for (i = 0; ok && i < (size_t)n; i++) {
			size_t k;

			if (!payload_lang(pl, codes[i])) {
				printf("  \"%s\" is not in the list.\n", codes[i]);
				ok = false;
			}
			for (k = 0; ok && k < i; k++)
				if (!strcmp(codes[k], codes[i]))
					ok = false;
		}
		if (ok) {
			jb.codes = codes;
			jb.ncodes = (size_t)n;
			break;
		}
		if (n <= 0)
			printf("  Type at least one code from the list.\n");
	}
	for (;;) {
		a = ask("Should the web interface open in one of them? Type its code, or press Enter for the browser's language: ");
		if (!*a)
			break;
		for (i = 0; i < jb.ncodes; i++)
			if (!strcmp(jb.codes[i], a))
				break;
		if (i < jb.ncodes) {
			jb.defcode = xstrdup(a);
			break;
		}
		printf("  \"%s\" is not one of the languages you chose.\n", a);
	}
	jb.firmware = fwp;
	jb.output = default_output(fwp, jb.codes, jb.ncodes);
	printf("\n");
	repack(pl, &jb);
	pause_if_interactive();
	return RC_OK;
}

int main(int argc, char **argv)
{
	struct payload pl;
	struct job jb = { 0 };
	char err[512];
	bool list = false;
	int i;

#ifdef _WIN32
	_set_fmode(_O_BINARY);
	SetConsoleOutputCP(CP_UTF8);
	SetConsoleCP(CP_UTF8);
#endif
	if (argc >= 2 && !strncmp(argv[1], "--x-", 4))
		return child_main(argc, argv);
	if (argc == 1) {
		interactive_mode = true;
		lr_before_exit = pause_if_interactive;
	}
	jb.codes = xcalloc((size_t)argc, sizeof(*jb.codes));
	for (i = 1; i < argc; i++) {
		const char *a = argv[i];

		if (!strcmp(a, "--help") || !strcmp(a, "-h")) {
			fputs(usage_text, stdout);
			return RC_OK;
		} else if (!strcmp(a, "--version")) {
			if (payload_load(&pl, err, sizeof(err)))
				printf("add-languages (no release data: %s)\n", err);
			else
				printf("add-languages for release %s (%s)\n", pl.label, pl.image_name);
			return RC_OK;
		} else if (!strcmp(a, "--list")) {
			list = true;
		} else if (!strcmp(a, "--default") || !strcmp(a, "--output") || !strcmp(a, "-o")) {
			if (i + 1 >= argc || !argv[i + 1][0])
				die(RC_USAGE, "%s needs a value (see --help)", a);
			if (!strcmp(a, "--default")) {
				if (jb.defcode)
					die(RC_USAGE, "--default is given twice");
				jb.defcode = argv[++i];
			} else {
				if (jb.output)
					die(RC_USAGE, "--output is given twice");
				jb.output = argv[++i];
			}
		} else if (a[0] == '-' && a[1]) {
			die(RC_USAGE, "unknown option %s (see --help)", a);
		} else if (!jb.firmware) {
			jb.firmware = a;
		} else {
			jb.codes[jb.ncodes++] = (char *)a;
		}
	}
	if (payload_load(&pl, err, sizeof(err)))
		die(RC_BROKEN, "%s", err);
	if (list) {
		if (jb.firmware)
			die(RC_USAGE, "--list takes no other argument (got %s)", jb.firmware);
		printf("Release %s, firmware file %s\nLanguages:\n", pl.label, pl.image_name);
		list_langs(&pl, stdout);
		return RC_OK;
	}
	if (argc == 1)
		return interactive(&pl);
	if (!jb.firmware)
		die(RC_USAGE, "no firmware file given (see --help)");
	if (!jb.ncodes)
		die(RC_USAGE, "no language given: name at least one CODE after the firmware file (see --list)");
	for (i = 0; i < (int)jb.ncodes; i++) {
		int k;

		if (!payload_lang(&pl, jb.codes[i]))
			die(RC_UNKNOWN_LANG, "unknown language %s (see --list)", jb.codes[i]);
		for (k = 0; k < i; k++)
			if (!strcmp(jb.codes[k], jb.codes[i]))
				die(RC_USAGE, "language %s is given twice", jb.codes[i]);
	}
	if (jb.defcode) {
		for (i = 0; i < (int)jb.ncodes; i++)
			if (!strcmp(jb.codes[i], jb.defcode))
				break;
		if (i == (int)jb.ncodes)
			die(payload_lang(&pl, jb.defcode) ? RC_USAGE : RC_UNKNOWN_LANG,
			    "--default %s is not one of the languages being added", jb.defcode);
	}
	if (!jb.output)
		jb.output = default_output(jb.firmware, jb.codes, jb.ncodes);
	return repack(&pl, &jb);
}
