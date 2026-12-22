#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""mkpayload.py — make the language payload of add-languages for ONE firmware image and attach it to the programs.

    OPENWRT_DIR=<openwrt> python3 lang_repack/tools/mkpayload.py --image FIRMWARE.bin --lang-dir DIR --label rNNN \\
        --out PAYLOAD.bin [--attach build/out/lang_repack OUT ...]

WHAT: for the ONE firmware file given (identified by its size and sha256, which the program then demands), every
luci-i18n-peterpon-<lc>.apk of --lang-dir is installed BY THE REAL apk onto the firmware's extracted rootfs exactly as
the image build installs packages (lr_ref.py: apk add --no-scripts by name from an index, then prepare_rootfs' post-install
step), one package at a time, and what it changed is harvested:
  · its new paths (directories and files, modes; owner root as the package declares),
  · its lib/apk/db/installed entry, its etc/apk/world line (the name), its lib/apk/db/scripts.tar entries as apk wrote
    them (raw 512-byte blocks), post-install excluded (the build runs and deletes it);
  · its display name and luci.languages key, from its own uci-defaults line.
The release's file order goes in too: the build's erofs_order_resolve.py answer for the extracted root with
its @rest block left as one "@rest" line (lr_ref.order_parts, from the resolver's own functions and list), which the
program expands for the tree it packs.
Refused (rc 1, the reason on stderr) when apk changes anything else, when a package's signature does not verify against
the image's own keys, or when a world line / database entry is not the expected one.
The payload is a ustar archive (sorted, mtime 0, owner 0) compressed with xz, then a 64-byte footer (payload.c has the
layout). --attach writes OUT = the program + the payload (OUT made executable).
Exit codes: 0 written · 1 a harvest check failed or a host tool failed · 2 usage.
"""
import argparse, concurrent.futures, glob, hashlib, io, lzma, os, shutil, struct, sys, tarfile, tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lr_ref  # noqa: E402

ALLOWED_CHANGED = {"etc/apk/world", "lib/apk/db/installed", "lib/apk/db/scripts.tar.gz"}


def raw_entries(gz, prefix):
    """the raw ustar blocks of the entries whose name starts with prefix (apk's freshly written scripts.tar.gz)"""
    import gzip
    t = gzip.decompress(gz)
    out, names, off = b"", [], 0
    while off + 512 <= len(t):
        h = t[off:off + 512]
        if h == b"\0" * 512:
            break
        name = h[:100].rstrip(b"\0").decode()
        size = int(h[124:136].rstrip(b"\0 ").strip() or b"0", 8)
        blk = t[off:off + 512 + (size + 511) // 512 * 512]
        off += len(blk)
        if name.startswith(prefix) and not name.endswith(".post-install"):
            out += blk
            names.append(name)
    return out, names


def stanza(installed, pkg):
    for e in installed.split(b"\n\n"):
        if (b"\nP:%s\n" % pkg.encode()) in b"\n" + e + b"\n":
            return e + b"\n\n"
    raise lr_ref.RefError(f"{pkg}: no database entry after apk add")


def harvest(base, base_tree, index, apk_path, work):
    pkg = os.path.basename(apk_path)[:-4]
    dest = os.path.join(work, pkg)
    shutil.copytree(base, dest, symlinks=True)
    lr_ref.apk_add(dest, index, [pkg])
    inst = open(os.path.join(dest, "lib/apk/db/installed"), "rb").read()
    st = stanza(inst, pkg)
    ver = next(l[2:].decode() for l in st.split(b"\n") if l.startswith(b"V:"))
    scripts, snames = raw_entries(open(os.path.join(dest, "lib/apk/db/scripts.tar.gz"), "rb").read(), f"{pkg}-{ver}.")
    lr_ref.prepare_rootfs_apk(dest)
    lock = os.path.join(dest, "lib/apk/db/lock")
    if os.path.lexists(lock):
        os.unlink(lock)
    t = lr_ref.tree(dest)
    new, bad = {}, []
    for k, v in t.items():
        if k not in base_tree:
            new[k] = v
        elif v != base_tree[k] and k not in ALLOWED_CHANGED:
            bad.append(k)
    bad += [k for k in base_tree if k not in t]
    if bad:
        raise lr_ref.RefError(f"{pkg}: apk changed paths outside the package and its database: {bad[:5]}")
    world = open(os.path.join(dest, "etc/apk/world")).read().split("\n")
    base_world = open(os.path.join(base, "etc/apk/world")).read().split("\n")
    if sorted(set(world) - set(base_world)) != [pkg] or set(base_world) - set(world):
        raise lr_ref.RefError(f"{pkg}: etc/apk/world did not gain exactly the package name")
    reg = f"etc/uci-defaults/{pkg}"
    if reg not in new:
        raise lr_ref.RefError(f"{pkg}: no uci-defaults registration")
    key, name = lr_ref.lang_meta(new[reg][4].decode())
    shutil.rmtree(dest, ignore_errors=True)
    return {"pkg": pkg, "code": pkg[len("luci-i18n-peterpon-"):], "version": ver, "stanza": st, "scripts": scripts,
            "script_names": snames, "key": key, "name": name, "new": new}


def add(tf, name, data=None, mode=0o644, kind="file", link=None):
    ti = tarfile.TarInfo(name)
    ti.mtime = 0
    ti.uid = ti.gid = 0
    ti.uname = ti.gname = ""
    ti.mode = mode
    if kind == "dir":
        ti.type = tarfile.DIRTYPE
        tf.addfile(ti)
    elif kind == "link":
        ti.type = tarfile.SYMTYPE
        ti.linkname = link
        tf.addfile(ti)
    else:
        ti.size = len(data)
        tf.addfile(ti, io.BytesIO(data))


def build_payload(image, lang_dir, label, workers=4):
    img = open(image, "rb").read()
    apks = sorted(glob.glob(os.path.join(lang_dir, "luci-i18n-peterpon-*.apk")))
    if not apks:
        raise lr_ref.RefError(f"no luci-i18n-peterpon-*.apk in {lang_dir}")
    work = tempfile.mkdtemp(prefix="lr_payload_")
    try:
        rfs = os.path.join(work, "rootfs.erofs")
        open(rfs, "wb").write(lr_ref.rootfs_of(img))
        base = os.path.join(work, "base")
        lr_ref.extract(rfs, base)
        lr_ref.verify_signatures(base, apks)
        index = lr_ref.make_repo(apks, os.path.join(work, "repo"))
        base_tree = lr_ref.tree(base)
        head, tail = lr_ref.order_parts(base)
        with concurrent.futures.ThreadPoolExecutor(workers) as ex:
            got = list(ex.map(lambda a: harvest(base, base_tree, index, a, work), apks))
    finally:
        shutil.rmtree(work, ignore_errors=True)
    entries = []
    rel = (f"label={label}\nimage_name={os.path.basename(image)}\nimage_size={len(img)}\n"
           f"image_sha256={hashlib.sha256(img).hexdigest()}\n").encode()
    entries.append(("release", "file", rel, 0o644, None))
    entries.append(("order", "file", "".join(p + "\n" for p in head + ["@rest"] + tail).encode(), 0o644, None))
    for g in got:
        p = f"langs/{g['code']}/"
        meta = (f"code={g['code']}\nname={g['name']}\nkey={g['key']}\npackage={g['pkg']}\nversion={g['version']}\n").encode()
        entries += [(p + "meta", "file", meta, 0o644, None), (p + "installed", "file", g["stanza"], 0o644, None),
                    (p + "scripts.tar", "file", g["scripts"], 0o644, None)]
        for k, v in g["new"].items():
            kind, mode, _u, _g, data = v
            entries.append((p + "root/" + k, kind, data if kind == "file" else None, mode, data if kind == "link" else None))
    bio = io.BytesIO()
    with tarfile.open(fileobj=bio, mode="w", format=tarfile.USTAR_FORMAT) as tf:
        for name, kind, data, mode, link in sorted(entries, key=lambda e: e[0]):
            add(tf, name, data, mode, kind, link)
    tar = bio.getvalue()
    xz = lzma.compress(tar, format=lzma.FORMAT_XZ, check=lzma.CHECK_CRC64, preset=6 | lzma.PRESET_EXTREME)
    footer = b"LRPAYLD1" + struct.pack("<QQ", len(xz), len(tar)) + hashlib.sha256(xz).digest() + b"LRPAYEND"
    assert len(footer) == 64
    return xz + footer, got


def main(argv):
    ap = argparse.ArgumentParser(description="make and attach the add-languages release payload (see the module doc)")
    ap.add_argument("--image", required=True)
    ap.add_argument("--lang-dir", required=True)
    ap.add_argument("--label", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--attach", nargs=2, action="append", default=[], metavar=("PROGRAM", "OUT"))
    a = ap.parse_args(argv)
    try:
        payload, got = build_payload(a.image, a.lang_dir, a.label)
    except (lr_ref.RefError, OSError) as e:
        print(f"mkpayload: {e}", file=sys.stderr)
        return 1
    open(a.out, "wb").write(payload)
    for prog, out in a.attach:
        with open(out, "wb") as f:
            f.write(open(prog, "rb").read() + payload)
        os.chmod(out, 0o755)
    print(f"mkpayload: {len(got)} languages, payload {len(payload)} bytes -> {a.out}"
          + "".join(f"; {o}" for _p, o in a.attach))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
