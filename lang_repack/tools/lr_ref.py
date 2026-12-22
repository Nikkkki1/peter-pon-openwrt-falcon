# SPDX-License-Identifier: GPL-2.0-only
"""lr_ref.py — the REFERENCE side of add-languages: what OpenWrt's own tools make of the firmware image and of the language
packages. tools/mkpayload.py extracts each package's payload with it, and the project's release test judges the program's
output by it. Every step is the build's own tool:

  rootfs_of(img)            the EROFS bytes of a sysupgrade image (uImage header -> rootfs offset, superblock -> length)
  extract(erofs, dest)      host fsck.erofs --extract --preserve-perms (umask 000: the modes as stored)
  reference(base, langs)    a COPY of an extracted rootfs with the packages installed as the image build installs them:
                            package/Makefile apk_install_rootfs (`apk add --no-scripts` by NAME from a repository index
                            built with the real `apk mkndx`, under the build's fakeroot), then include/rootfs.mk
                            prepare_rootfs' apk half (each *.post-install run with bash and IPKG_INSTROOT, then deleted
                            from scripts.tar; scripts.tar re-gzipped -9n), minus lib/apk/db/lock (apk creates it only
                            when the database already exists; a build's `--initdb` never does — the release has none)
  tree(dir)                 {path: (kind, mode, uid, gid, payload)} — payload = bytes / link target; scripts.tar.gz as the
                            SET apk reads from it (apk_tar_parse + apk_read_script_archive_entry: name -> contents, last
                            entry wins, everything after the end-of-archive zero) + a validity flag
  diff(a, b)                the list of differing paths, with what differs
  mkfs(dir, out, time)      the host mkfs.erofs with the build's options, the files in the build's order: falcon.mk's
                            erofs_order_resolve.py run on the tree first (order_hints), then --order-hints
  order_parts(root)         the release's resolved order with @rest unexpanded, for the program's payload (mkpayload)
Host tools come from the staging_dir/host/bin of the OpenWrt tree the firmware was built in: $OPENWRT_DIR.
"""
import gzip, os, shutil, stat, struct, subprocess, tempfile


def _openwrt():
    """the OpenWrt tree the firmware was built in: its host tools, its order list and its resolver are used"""
    d = os.environ.get("OPENWRT_DIR")
    if d:
        return os.path.abspath(d)
    try:
        import repo_paths                 # the project's own checkout; not published
    except ImportError:
        raise SystemExit("lr_ref.py: name the OpenWrt tree the firmware was built in: OPENWRT_DIR=<openwrt>")
    return repo_paths.OPENWRT


OW = _openwrt()
HB = os.path.join(OW, "staging_dir", "host", "bin")
APK, FAKEROOT, FSCK, MKFS = (os.path.join(HB, n) for n in ("apk", "fakeroot", "fsck.erofs", "mkfs.erofs"))
PADJFFS2, FWTOOL, HTAR = (os.path.join(HB, n) for n in ("padjffs2", "fwtool", "tar"))
ARCH = "mips_34kc_16k"
NICE = ["nice", "-n", "19"]
# include/image.mk + falcon.mk (kernel 6.18) — the release test pins the program's copy (main.c mkfs_opts) against these
MKFS_OPTS = ["-zlzma,level=109,dictsize=524288", "-C524288", "-Efragments,dedupe,ztailpacking,force-inode-compact",
             "-Uclear", "--all-root", "--ignore-mtime", "-x-1"]
# falcon.mk Image/mkfs/erofs: before mkfs, the build's own resolver turns its boot order list into the
# --order-hints list for the root being packed (and writes READAHEAD into it). The reference runs THAT script on THAT list
# (order_hints); the program carries the release's resolved list (order_parts, via mkpayload) and expands @rest itself.
IMG_DIR = os.path.join(OW, "target", "linux", "lantiq", "image")
ORDER_RESOLVER = os.path.join(IMG_DIR, "erofs_order_resolve.py")
ORDER_LIST = os.path.join(IMG_DIR, "erofs-boot-order.txt")
READAHEAD = "/usr/share/boot_readahead.list"


class RefError(Exception):
    pass


def run(cmd, **kw):
    r = subprocess.run(cmd, capture_output=True, text=True, **kw)
    if r.returncode != 0:
        raise RefError(f"{' '.join(cmd[:3])}… rc {r.returncode}: {(r.stderr or r.stdout).strip()[-600:]}")
    return r


def rootfs_span(img):
    """(offset, length, build_time) of the EROFS rootfs in a sysupgrade image"""
    if img[:4] != b"\x27\x05\x19\x56":
        raise RefError("not a uImage")
    off = 64 + struct.unpack(">I", img[12:16])[0]
    sb = off + 1024
    if img[sb:sb + 4] != bytes.fromhex("e2e1f5e0"):
        raise RefError("no EROFS superblock after the kernel")
    length = struct.unpack("<I", img[sb + 0x24:sb + 0x28])[0] << img[sb + 12]
    return off, length, struct.unpack("<Q", img[sb + 0x18:sb + 0x20])[0]


def rootfs_of(img):
    off, length, _ = rootfs_span(img)
    return img[off:off + length]


def extract(erofs_path, dest):
    if os.path.exists(dest):
        shutil.rmtree(dest)
    old = os.umask(0)
    try:
        run(NICE + [FSCK, f"--extract={dest}", "--preserve-perms", erofs_path])
    finally:
        os.umask(old)


def make_repo(apk_files, repo):
    """a repository index over the packages, as package/Makefile's merge-index (file names = the package names)"""
    os.makedirs(repo, exist_ok=True)
    for f in apk_files:
        shutil.copyfile(f, os.path.join(repo, os.path.basename(f)))
    run([APK, "mkndx", "--allow-untrusted", "--pkgname-spec", "${name}.apk", "--output", "packages.adb"]
        + sorted(os.path.basename(f) for f in apk_files), cwd=repo)
    return os.path.join(repo, "packages.adb")


def apk_add(root, index, names):
    env = dict(os.environ, IPKG_INSTROOT=root)
    run([FAKEROOT, APK, "--root", root, "--keys-dir", os.path.join(root, "etc/apk/keys"), "--no-logfile", "--preserve-env",
         "add", "--no-cache", "--no-scripts", "--arch", ARCH, "--repositories-file", "/dev/null",
         "--repository", "file://" + index, "--allow-untrusted"] + list(names), env=env)


def prepare_rootfs_apk(root):
    """include/rootfs.mk prepare_rootfs, the CONFIG_USE_APK half, as a shell script with the build's tools"""
    sh = r'''set -e
cd "$1"
gzip -d ./lib/apk/db/scripts.tar
"$2" -C ./lib/apk/db/ -xf ./lib/apk/db/scripts.tar --wildcards "*.post-install"
for script in ./lib/apk/db/*.post-install; do
	IPKG_INSTROOT="$1" bash "$script" || { echo "postinst $script failed rc $?" >&2; exit 1; }
	"$2" --delete -f ./lib/apk/db/scripts.tar "$(basename "$script")"
done
gzip -f -9n -S ".gz" ./lib/apk/db/scripts.tar
rm -f ./lib/apk/db/*.post-install*
'''
    run(["bash", "-c", sh, "prep", root, HTAR])


def verify_signatures(root, apk_files):
    """each package is signed by a key the image trusts (etc/apk/keys) — the packages are this build's"""
    for f in apk_files:
        run([APK, "--keys-dir", os.path.join(root, "etc/apk/keys"), "verify", f])


def default_file_text(key, name):
    """the program's etc/uci-defaults/zz-luci-default-language (apkdb.c), byte for byte — the gate's pin of it"""
    return ("#!/bin/sh\n# Written by add-languages: the web interface opens in %s,\n"
            "# unless a language was already chosen on this unit (kept settings).\n"
            "case \"$(uci -q get luci.main.lang)\" in\n\"\"|auto)\n\tuci set luci.main.lang='%s'\n\tuci commit luci\n\t;;\n"
            "esac\nexit 0\n") % (name, key)


DEFAULT_FILE = "etc/uci-defaults/zz-luci-default-language"


def reference(base, dest, apk_files, names, default=None, work=None):
    """the reference rootfs for a language set; default = (key, name) or None"""
    if os.path.exists(dest):
        shutil.rmtree(dest)
    shutil.copytree(base, dest, symlinks=True)
    tmp = work or tempfile.mkdtemp(prefix="lr_ref_")
    try:
        idx = make_repo(apk_files, os.path.join(tmp, "repo"))
        apk_add(dest, idx, names)
        prepare_rootfs_apk(dest)
    finally:
        if not work:
            shutil.rmtree(tmp, ignore_errors=True)
    lock = os.path.join(dest, "lib/apk/db/lock")
    if os.path.lexists(lock):
        os.unlink(lock)
    if default:
        p = os.path.join(dest, DEFAULT_FILE)
        with open(p, "w") as f:
            f.write(default_file_text(*default))
        os.chmod(p, 0o644)
    return dest


def apk_scripts(gz):
    """(set name->bytes, valid) as apk reads lib/apk/db/scripts.tar.gz (src/tar.c apk_tar_parse, database.c)"""
    try:
        t = gzip.decompress(gz)
    except (OSError, EOFError):
        return {}, False
    out, off, end = {}, 0, 0
    while off + 512 <= len(t):
        h = t[off:off + 512]
        off += 512
        if h[0] == 0:
            if end:
                break
            end += 1
            continue
        if h[257:262] != b"ustar":
            return out, False
        name = h[:100].rstrip(b"\0").decode("utf-8", "replace")
        size = int(h[124:136].rstrip(b"\0 ").strip() or b"0", 8)
        out[name] = t[off:off + size]
        off += (size + 511) // 512 * 512
    valid = all(b == 0 for b in t[off:]) and len(t) % 512 == 0
    return out, valid


def tree(root):
    out = {}
    for dp, dns, fns in os.walk(root):
        for n in dns + fns:
            p = os.path.join(dp, n)
            rel = os.path.relpath(p, root)
            st = os.lstat(p)
            m = st.st_mode
            if stat.S_ISLNK(m):
                out[rel] = ("link", stat.S_IMODE(m), st.st_uid, st.st_gid, os.readlink(p))
            elif stat.S_ISDIR(m):
                out[rel] = ("dir", stat.S_IMODE(m), st.st_uid, st.st_gid, None)
            elif stat.S_ISREG(m):
                data = open(p, "rb").read()
                if rel == "lib/apk/db/scripts.tar.gz":
                    s, ok = apk_scripts(data)
                    data = ("apk-scripts", ok, tuple(sorted(s.items())))
                out[rel] = ("file", stat.S_IMODE(m), st.st_uid, st.st_gid, data)
            else:
                out[rel] = ("other", m, st.st_uid, st.st_gid, None)
    st = os.lstat(root)
    out[""] = ("dir", stat.S_IMODE(st.st_mode), st.st_uid, st.st_gid, None)
    return out


def diff(a, b, owners=False):
    """differences between two tree() maps; owners are compared only when asked (extraction runs as a user: every
    owner is the extracting user, and the images are --all-root anyway)"""
    msgs = []
    for k in sorted(set(a) | set(b)):
        if k not in a:
            msgs.append(f"/{k}: only in the second tree")
            continue
        if k not in b:
            msgs.append(f"/{k}: only in the first tree")
            continue
        x, y = a[k], b[k]
        if x[0] != y[0]:
            msgs.append(f"/{k}: type {x[0]} vs {y[0]}")
        elif x[1] != y[1]:
            msgs.append(f"/{k}: mode {oct(x[1])} vs {oct(y[1])}")
        elif owners and x[2:4] != y[2:4]:
            msgs.append(f"/{k}: owner {x[2:4]} vs {y[2:4]}")
        elif x[4] != y[4]:
            if isinstance(x[4], tuple) and isinstance(y[4], tuple):
                xs, ys = dict(x[4][2]), dict(y[4][2])
                extra = sorted(set(xs) ^ set(ys))
                changed = sorted(n for n in set(xs) & set(ys) if xs[n] != ys[n])
                msgs.append(f"/{k}: apk script set differs (valid {x[4][1]}/{y[4][1]}; in one only: {extra[:4]}; "
                            f"changed: {changed[:4]})")
            else:
                msgs.append(f"/{k}: contents differ")
    return msgs


def lang_meta(uci_defaults_text):
    """(key, name) from a language package's own uci-defaults: uci set luci.languages.<key>='<name>'; uci commit luci"""
    import re
    m = re.fullmatch(r"uci set luci\.languages\.([a-z_]+)='([^'\\\n]+)'; uci commit luci\n?", uci_defaults_text)
    if not m:
        raise RefError(f"unexpected language registration: {uci_defaults_text!r}")
    return m.group(1), m.group(2)


def order_recipe():
    """the build still packs with the resolver and --order-hints as pinned here (falcon.mk), else RefError"""
    mk = open(os.path.join(IMG_DIR, "falcon.mk")).read()
    for need in ("erofs_order_resolve.py", f"--readahead {READAHEAD}", "erofs-boot-order.txt", "--order-hints="):
        if need not in mk:
            raise RefError(f"falcon.mk's Image/mkfs/erofs no longer has {need!r}: re-pin lr_ref.py's order step")


def order_hints(root, out):
    """the build's step before mkfs: the REAL resolver on the real list, as falcon.mk runs it (it also writes READAHEAD
    into ROOT, as the build does)"""
    order_recipe()
    py = os.path.join(HB, "python3")
    run([py if os.access(py, os.X_OK) else "python3", "-I", ORDER_RESOLVER, "--readahead", READAHEAD, ORDER_LIST,
         root, out])
    return out


def order_parts(root):
    """the release's resolved order with its @rest block unexpanded: (head, tail) = the resolver's paths before and after
    @rest for ROOT, from the resolver's own functions. Checked: head + every other regular file in the resolver's walk
    order + tail == the resolver's whole answer for ROOT (what the build packed). The program carries this (mkpayload)
    and expands @rest for the tree it packs (order_hints in lang_repack/src/tree.c)."""
    import importlib.util
    order_recipe()
    spec = importlib.util.spec_from_file_location("erofs_order_resolve", ORDER_RESOLVER)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    root = os.path.realpath(root)
    try:
        lines = mod.read_list(ORDER_LIST)
        names = [l for l in lines if l and not l.startswith("#")]
        if "@rest" not in names:
            raise RefError(f"{ORDER_LIST} has no @rest")
        head, _ra, bad1 = mod.resolve(names[:names.index("@rest")], root)
        both, _ra, bad2 = mod.resolve([n for n in names if n != "@rest"], root)
        full, _ra, bad = mod.resolve(lines, root, readahead=READAHEAD)
    except mod.ListError as e:
        raise RefError(f"{ORDER_LIST}: {e}")
    if bad or bad1 or bad2:
        raise RefError(f"{ORDER_LIST} names paths that are not files of the release: {(bad or bad1 or bad2)[:5]}")
    tail = both[len(head):]
    named = set(both)
    if both[:len(head)] != head or full != head + [p for p in mod.walk_order(root) if p not in named] + tail:
        raise RefError("the resolver's answer is not head + @rest + tail: order_parts no longer models it")
    return head, tail


def mkfs(src_dir, out, build_time):
    old = os.umask(0o022)
    try:
        env = {k: v for k, v in os.environ.items() if k != "SOURCE_DATE_EPOCH"}
        if os.path.exists(out):
            os.unlink(out)
        hints = order_hints(src_dir, out + ".order")
        run(NICE + [MKFS] + MKFS_OPTS + [f"-T{build_time}", f"--order-hints={hints}", out, src_dir], env=env)
    finally:
        os.umask(old)
