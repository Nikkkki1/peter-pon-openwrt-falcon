#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""fetch-vendor-files.py — supply the vendor files the GPON packages need and this tree does not carry.

The packages gpon-stack-config, gpon-stack-firmware and omci-utils-ng install a few files that belong to the vendor of the
module's original firmware: the OMCI MIB templates, the optic defaults and tables, the packet-engine firmware and the default
EEPROM images. They are not published here. This program takes them from a copy of the original firmware
that you already have, checks every file against the sha256 the build expects (scripts/vendor-files.tsv), and writes it at
its path under package/gpon/. Nothing is downloaded.

INPUTS (any number; each file is taken from the first input that yields the expected bytes):
  --image FILE    a sysupgrade image of the module's firmware (a uImage followed by a squashfs root), a .zip holding such
                  images, a dump of an image partition, or a whole-flash dump. A file that starts with neither a uImage
                  header nor a squashfs superblock is read as a whole-flash dump FROM OFFSET 0xC0000 ON ONLY, so the boot
                  loader and its environment (which hold the module's own calibration and identity) are never read.
                  Needs unsquashfs (the host's, or the build's staging_dir/host/bin/unsquashfs4).
  --rootfs DIR    an unpacked root file system of that firmware.
  --ssh HOST      a running module (its original firmware, or this one): only /rom/... and /lib/firmware/... are read, with
                  one `tar` to standard output; nothing on the module is written. Never /etc: there a module keeps its
                  own calibration. --ssh-cmd 'ssh -o …' sets the ssh command (default: ssh).
Some files are made from the vendor's file by a RULE (a few fixed edits, defined below); the result must still match the
expected sha256, so a rule either gives exactly the expected bytes or the file is refused. The rule embedded:N takes a run of
N bytes held inside the vendor's file — the default EEPROM images inside its sfp_i2c program — identified by the expected
sha256 alone.

USAGE  fetch-vendor-files.py [--image FILE]… [--rootfs DIR]… [--ssh HOST]… [--top DIR] [--package NAME]… [--dry-run]
       fetch-vendor-files.py --check [--package NAME]… [--brief]
  --top      the OpenWrt tree (default: the directory above this script's)
  --package  only the rows of this package (repeatable)
  --check    write nothing: list every file that is missing or not the expected bytes (or mode), and the inputs known to hold
             it; --brief prints one line instead (what the package Makefiles run before they build)
  --dry-run  read the inputs and verify, write nothing (the report says what a real run would leave)
OUTPUT  one line per file: supplied (this run's inputs gave it, and from where), present (already in place with the expected
        bytes and mode), absent (an optional file neither gave) or MISSING (a required file neither gave); then the counts.
GIT  A real fetch into a Git checkout lists every file of the table in that checkout's local excludes (the file
     `git rev-parse --git-path info/exclude` names), as ONE marked block it rewrites whole from the table, so that a
     `git add` there leaves the vendor's files out; every other line of that file is kept as it is. Outside Git it says so.
EXIT  0 every REQUIRED file present with the expected bytes after the run (or, with --dry-run, after a real one) · 1 a
      required file is still missing (named) · 2 an input could not be read (or no unsquashfs for an image) · 3 usage
"""
import argparse, hashlib, io, os, re, shutil, struct, subprocess, sys, tarfile, tempfile, zipfile

HERE = os.path.dirname(os.path.abspath(__file__))
TABLE = os.path.join(HERE, "vendor-files.tsv")
UIMAGE_MAGIC = b"\x27\x05\x19\x56"
SQUASHFS_MAGIC = b"hsqs"
FLASH_IMAGES_FROM = 0xC0000          # the first image slot of the module's flash: nothing below it is ever read


class RuleMismatch(Exception):
    pass


# ---- the table ---------------------------------------------------------------------------------------------------------------

def load_table(path=TABLE):
    """rows of vendor-files.tsv: path (under package/gpon/), need, mode, sha256, src (|-separated paths in a root file
    system), rule (- or a +-joined chain), held_by (input tags, informative)"""
    rows, tags = [], {}
    with open(path, encoding="utf-8") as f:
        for ln in f:
            ln = ln.rstrip("\n")
            m = re.match(r"#\s*input\s+(\S+)\s+(.*)$", ln)
            if m:
                tags[m.group(1)] = m.group(2)
            if not ln or ln.startswith("#"):
                continue
            c = ln.split("\t")
            if len(c) != 7 or c[1] not in ("required", "optional") or not re.fullmatch(r"[0-9a-f]{64}", c[3]):
                raise SystemExit("fetch-vendor-files: bad row in %s: %r" % (path, ln))
            for r in c[5].split("+"):
                if r != "-" and r not in RULES and not (EMBEDDED.fullmatch(r) and c[5] == r):
                    raise SystemExit("fetch-vendor-files: unknown rule %r in %s" % (r, path))
            rows.append({"path": c[0], "need": c[1], "mode": int(c[2], 8), "sha256": c[3], "src": c[4].split("|"),
                         "rule": [] if c[5] == "-" else c[5].split("+"), "held_by": c[6]})
    return rows, tags


def sha256(b):
    return hashlib.sha256(b).hexdigest()


# ---- the rules: fixed edits that turn a vendor file into the file the build expects -----------------------------------------
# Each works on the file's bytes read as UTF-8 (undecodable bytes kept as they are) and raises RuleMismatch when the file
# is not the shape it expects.

def rule_me131(t):
    """the ONU-G line of a MIB template (class 131, instance 0) loses its trailing hexadecimal attribute (a line without one,
    as this firmware ships it, is left as it is)"""
    lines = t.split("\n")
    hits = [i for i, l in enumerate(lines) if l.startswith("131 0 ")]
    if len(hits) != 1:
        raise RuleMismatch("class 131 instance 0 line: found %d (expected 1)" % len(hits))
    i = hits[0]
    m = re.fullmatch(r"(131 0 .*?)\s+0x[0-9A-Fa-f]+", lines[i])
    if m:
        lines[i] = m.group(1)
    return "\n".join(lines)



_MIB_TOKEN = re.compile(r'"[^"]*"|\S+')
_Z8 = "\\0" * 8
VEIP_FIELDS = [  # (class, instance): {field index: this firmware's default value} — the module's identity in the VEIP default
    (("256", "0"), {2: "HWTC", 3: "CC4.A" + _Z8}),
    (("257", "0"), {2: "MA5671B" + _Z8 + "\\0" * 6, 8: "10"}),
    (("6", "0x0180"), {6: "SPSP", 12: "0", 13: "0", 14: "0"}),
    (("6", "0x0101"), {6: "ALCL"}),
]


def _set_fields(line, changes):
    out, last = [], 0
    for i, m in enumerate(_MIB_TOKEN.finditer(line)):
        out.append(line[last:m.start()])
        out.append(changes.get(i, m.group(0)))
        last = m.end()
    return "".join(out) + line[last:]


def _drop_change_markers(lines):
    """the lines without a maker's change-marker comments (`# Begin: modified by …`, `# End: modified by …` and the
    commented-out former ONU2-G line `# 257 0 …` between them): 0 or 3 such lines, else RuleMismatch"""
    drop = [i for i, l in enumerate(lines) if re.match(r"# (Begin|End): modified by ", l) or re.match(r"# 257 0 ", l)]
    if len(drop) not in (0, 3):
        raise RuleMismatch("change-marker comments: found %d lines (expected 0 or 3)" % len(drop))
    return [l for i, l in enumerate(lines) if i not in drop]


def rule_change_markers(t):
    """a MIB template whose maker marked a change in comments gives the same file as one without the marks: the marker
    comments and the commented-out former line go; every data line is kept as it is"""
    return "\n".join(_drop_change_markers(t.split("\n")))


def rule_veip_default(t):
    """the VEIP default template carries this firmware's identity values (ONU-G, ONU2-G, the ANI and VEIP circuit packs: data
    fields only). A copy whose maker already set them and marked the change in comments gives the same file: the marker
    comments and the commented-out former line go, and its two reworded section labels read as in the maker's generic file"""
    lines = _drop_change_markers(t.split("\n"))
    for old, new in (("# ANI Circuit pack", "# ANI Circuit Pack"), ("# PPTP Ethernet UNI", "# PPTP Ethernet UNI (DS)")):
        hits = [i for i, l in enumerate(lines) if l == old]
        if len(hits) > 1:
            raise RuleMismatch("section label %r: found %d times" % (new, len(hits)))
        for i in hits:
            lines[i] = new
    for key, changes in VEIP_FIELDS:
        hits = [i for i, l in enumerate(lines) if not l.startswith("#") and tuple(_MIB_TOKEN.findall(l)[:2]) == key]
        if len(hits) != 1:
            raise RuleMismatch("class %s instance %s line: found %d (expected 1)" % (key[0], key[1], len(hits)))
        lines[hits[0]] = _set_fields(lines[hits[0]], changes)
    return "\n".join(lines)

# A file read over ssh from a module that already runs this firmware holds a rule's edits already, possibly in a former
# wording of the text the rule adds. Such a block is recognised by its line count and sha256 only (the former texts are not
# kept here) and given today's wording; anything else is a RuleMismatch.
EARLIER = {
    "goi-rogue-note": [(3, "7d91b865d437d51d62665143baf2376e3a9f7d1c9794b2381cc0c6147a9059ca")],
    "goi-rogue-left": [(1, "c3bf1d095aaf6141e0446e0c6c11cebdea6120b36474467d2949c42a08e39afe")],
}


def _reword(lines, at, new, key):
    """lines with the block at `at` given today's wording `new` ([line…]): the block is `new` already, or an earlier wording
    EARLIER[key] knows (its line count and sha256)"""
    if lines[at:at + len(new)] == new:
        return lines
    for n, h in EARLIER[key]:
        if sha256("\n".join(lines[at:at + n]).encode("utf-8", "surrogateescape")) == h:
            return lines[:at] + new + lines[at + n:]
    raise RuleMismatch("a file of ours whose %s text this helper does not know" % key)


def rule_goi_rogue(t):
    """the two RogueAlarm_Threshold options move from the monitor section to global, where the optic driver reads them"""
    lines = t.split("\n")
    left = [i for i, l in enumerate(lines) if l.startswith("\t# RogueAlarm_Threshold_P0/P1 moved to global")]
    if left:   # a file of ours: the options are moved already
        p0 = [i for i, l in enumerate(lines) if re.match(r"\toption RogueAlarm_Threshold_P0\s", l)]
        if len(left) != 1 or len(p0) != 1 or p0[0] < len(ROGUE_NOTE):
            raise RuleMismatch("a file of ours: RogueAlarm options not where expected")
        lines = _reword(lines, left[0], [ROGUE_LEFT], "goi-rogue-left")
        return "\n".join(_reword(lines, p0[0] - len(ROGUE_NOTE), ROGUE_NOTE, "goi-rogue-note"))
    p0 = [i for i, l in enumerate(lines) if re.match(r"\toption RogueAlarm_Threshold_P0\s", l)]
    p1 = [i for i, l in enumerate(lines) if re.match(r"\toption RogueAlarm_Threshold_P1\s", l)]
    at = [i for i, l in enumerate(lines) if re.match(r"\toption TransmitLevelCheckInterval\s", l)]
    if len(p0) != 1 or len(p1) != 1 or p1[0] != p0[0] + 1 or len(at) != 1 or at[0] > p0[0]:
        raise RuleMismatch("RogueAlarm / TransmitLevelCheckInterval options not where expected")
    moved = lines[p0[0]:p1[0] + 1]
    lines[p0[0]:p1[0] + 1] = [ROGUE_LEFT]
    lines[at[0] + 1:at[0] + 1] = ROGUE_NOTE + moved
    return "\n".join(lines)


RULES = {"me131": rule_me131, "goi-rogue": rule_goi_rogue, "veip-default": rule_veip_default,
         "change-markers": rule_change_markers}


# embedded:N — the only rule of its row: the expected bytes are the N consecutive bytes of the vendor's file whose sha256 is the
# expected one
EMBEDDED = re.compile(r"embedded:([1-9][0-9]{0,5})")


def find_embedded(data, n, want):
    """the n bytes of data whose sha256 is want, or None"""
    for i in range(len(data) - n + 1):
        if hashlib.sha256(data[i:i + n]).hexdigest() == want:
            return data[i:i + n]
    return None


def apply_rules(data, chain):
    t = data.decode("utf-8", "surrogateescape")
    for r in chain:
        t = RULES[r](t)
    return t.encode("utf-8", "surrogateescape")


# ---- the inputs --------------------------------------------------------------------------------------------------------------

class Rootfs:
    """an unpacked root file system; a symbolic link is followed INSIDE it (an absolute target is taken from its top)"""

    def __init__(self, root, label):
        self.root, self.label = os.path.abspath(root), label

    def read(self, rel):
        parts, hops, cur = [p for p in rel.split("/") if p], 0, []
        while parts:
            p = parts.pop(0)
            if p == "..":
                cur = cur[:-1]
                continue
            if p == ".":
                continue
            full = os.path.join(self.root, *cur, p)
            if os.path.islink(full):
                hops += 1
                if hops > 16:
                    return None
                tgt = os.readlink(full)
                parts = [x for x in tgt.split("/") if x] + parts
                if tgt.startswith("/"):
                    cur = []
                continue
            cur.append(p)
        full = os.path.join(self.root, *cur)
        if not os.path.isfile(full):
            return None
        with open(full, "rb") as f:
            return f.read()


class Ssh:
    """a running module: /rom/<path> (and /lib/firmware/<path>) read with ONE tar to standard output"""

    def __init__(self, host, cmd, wanted):
        self.label = "ssh " + host
        paths = sorted({"rom/" + p for p in wanted} | {p for p in wanted if p.startswith("lib/firmware/")})
        argv = cmd.split() + [host, "tar -c -f - -C / " + " ".join(paths) + " 2>/dev/null"]
        try:
            out = subprocess.run(argv, stdout=subprocess.PIPE, timeout=300).stdout
        except (OSError, subprocess.SubprocessError) as e:
            raise InputError("%s: %s" % (self.label, e))
        self.files = {}
        try:
            with tarfile.open(fileobj=io.BytesIO(out), mode="r:") as tf:
                for m in tf:
                    if m.isfile() and (m.name.startswith("rom/") or m.name.startswith("lib/firmware/")):
                        self.files[m.name] = tf.extractfile(m).read()
        except tarfile.TarError as e:
            raise InputError("%s: no tar stream from the module (%s)" % (self.label, e))

    def read(self, rel):
        b = self.files.get("rom/" + rel)
        if b is None and rel.startswith("lib/firmware/"):
            b = self.files.get(rel)
        return b


class InputError(Exception):
    pass


def find_unsquashfs(top):
    for c in (shutil.which("unsquashfs"), os.path.join(top, "staging_dir/host/bin/unsquashfs4"), shutil.which("unsquashfs4")):
        if c and os.access(c, os.X_OK):
            return c
    return None


def squashfs_images(blob):
    """every squashfs 4.0 file system in blob: (offset in blob, bytes)"""
    out, i = [], blob.find(SQUASHFS_MAGIC)
    while i >= 0:
        if i + 96 <= len(blob):
            major, minor = struct.unpack_from("<HH", blob, i + 28)
            used = struct.unpack_from("<Q", blob, i + 40)[0]
            if major == 4 and minor == 0 and 96 < used <= len(blob) - i:
                out.append((i, blob[i:i + used]))
                i = blob.find(SQUASHFS_MAGIC, i + used)
                continue
        i = blob.find(SQUASHFS_MAGIC, i + 4)
    return out


def image_blobs(path):
    """(label, bytes, the offset of those bytes in the file) for an image, a partition or flash dump, or each image in a zip"""
    with open(path, "rb") as f:
        head = f.read(4)
        if head == b"PK\x03\x04":
            pass
        elif head in (UIMAGE_MAGIC, SQUASHFS_MAGIC):
            f.seek(0)
            return [(os.path.basename(path), f.read(), 0)]
        else:
            f.seek(0, 2)
            if f.tell() <= FLASH_IMAGES_FROM:
                raise InputError("%s: neither a firmware image, a zip of images nor a whole-flash dump" % path)
            f.seek(FLASH_IMAGES_FROM)      # a whole-flash dump: the boot loader and its environment are never read
            return [(os.path.basename(path), f.read(), FLASH_IMAGES_FROM)]
    out = []
    with zipfile.ZipFile(path) as z:
        for n in z.namelist():
            if n.endswith("/"):
                continue
            with z.open(n) as m:
                h = m.read(4)
            if h in (UIMAGE_MAGIC, SQUASHFS_MAGIC):
                out.append(("%s:%s" % (os.path.basename(path), n), z.read(n), 0))
    if not out:
        raise InputError("%s: the zip holds no firmware image" % path)
    return out


def open_image(path, top, wanted, workdir):
    """the root file systems of an image file, unpacked (only the wanted directories) under workdir"""
    tool = find_unsquashfs(top)
    if not tool:
        raise InputError("no unsquashfs: install squashfs-tools, or build the tree's host tools (staging_dir/host/bin/unsquashfs4)")
    dirs = sorted({os.path.dirname(p) for p in wanted})
    roots = []
    for label, blob, base in image_blobs(path):
        for off, sq in squashfs_images(blob):
            d = tempfile.mkdtemp(prefix="sq.", dir=workdir)
            img = os.path.join(d, "root.sqfs")
            with open(img, "wb") as f:
                f.write(sq)
            r = subprocess.run([tool, "-no-xattrs", "-no-progress", "-d", os.path.join(d, "root"), img] + dirs,
                               stdout=subprocess.DEVNULL, stderr=subprocess.PIPE)
            if not os.path.isdir(os.path.join(d, "root")):
                raise InputError("%s: unsquashfs failed: %s" % (label, r.stderr.decode(errors="replace").strip()[-300:]))
            roots.append(Rootfs(os.path.join(d, "root"), "%s (squashfs at 0x%x)" % (label, base + off)))
    if not roots:
        raise InputError("%s: no squashfs root file system found" % path)
    return roots


# ---- the work ----------------------------------------------------------------------------------------------------------------

def resolve(row, sources):
    """the expected bytes of row from the first source that yields them: (bytes, how) or (None, [why each candidate failed])"""
    tried = []
    for s in sources:
        for src in row["src"]:
            b = s.read(src)
            if b is None:
                continue
            if sha256(b) == row["sha256"]:
                return b, "%s:/%s" % (s.label, src)
            m = EMBEDDED.fullmatch(row["rule"][0]) if row["rule"] else None
            if m:
                out = find_embedded(b, int(m.group(1)), row["sha256"])
                if out is not None:
                    return out, "%s:/%s + %s" % (s.label, src, row["rule"][0])
                tried.append("%s:/%s (sha256 %s…): holds no %s-byte run with the expected sha256" % (
                    s.label, src, sha256(b)[:12], m.group(1)))
                continue
            if row["rule"]:
                try:
                    out = apply_rules(b, row["rule"])
                except RuleMismatch as e:
                    tried.append("%s:/%s (sha256 %s…): rule %s: %s" % (s.label, src, sha256(b)[:12], "+".join(row["rule"]), e))
                    continue
                if sha256(out) == row["sha256"]:
                    return out, "%s:/%s + %s" % (s.label, src, "+".join(row["rule"]))
                tried.append("%s:/%s (sha256 %s…): rule %s gives other bytes"
                             % (s.label, src, sha256(b)[:12], "+".join(row["rule"])))
            else:
                tried.append("%s:/%s: other bytes (sha256 %s…)" % (s.label, src, sha256(b)[:12]))
    return None, tried


def state(top, row):
    p = os.path.join(top, "package/gpon", row["path"])
    if not os.path.isfile(p):
        return "missing"
    with open(p, "rb") as f:
        if sha256(f.read()) != row["sha256"]:
            return "wrong"
    # only the executable bit is compared: a git checkout keeps nothing else of a mode (group and other bits follow the umask)
    return "ok" if (os.stat(p).st_mode ^ row["mode"]) & 0o100 == 0 else "mode"


def write_file(top, row, data):
    p = os.path.join(top, "package/gpon", row["path"])
    os.makedirs(os.path.dirname(p), exist_ok=True)
    tmp = p + ".fetch-vendor-files"
    with open(tmp, "wb") as f:
        f.write(data)
    os.chmod(tmp, row["mode"])
    os.replace(tmp, p)
    with open(p, "rb") as f:
        if sha256(f.read()) != row["sha256"]:
            raise SystemExit("fetch-vendor-files: %s: written bytes differ from the expected sha256" % row["path"])


def fetch(top, rows, sources, write=True, log=print):
    """supply every row the sources hold; returns {path: how or None}"""
    got = {}
    for row in rows:
        data, how = resolve(row, sources)
        if data is None:
            got[row["path"]] = None
            if how:
                for t in how:
                    log("  refused %s: %s" % (row["path"], t))
            continue
        if write and state(top, row) != "ok":
            write_file(top, row, data)
        got[row["path"]] = how
    return got


def check(top, rows, tags, brief):
    bad = [(r, state(top, r)) for r in rows]
    bad = [(r, s) for r, s in bad if s != "ok"]
    req = [(r, s) for r, s in bad if r["need"] == "required"]
    if brief:
        if req:
            pk = sorted({r["path"].split("/")[0] for r, _ in req})
            print("%s: %d vendor file(s) missing or not as scripts/vendor-files.tsv expects (e.g. %s): run "
                  "scripts/fetch-vendor-files.py --image <your module's original firmware> (see its --help)"
                  % (", ".join(pk), len(req), req[0][0]["path"]))
        return 1 if req else 0
    for r, s in bad:
        held = ", ".join(tags.get(t, t) for t in r["held_by"].split(",") if t and t != "-") or "no known input"
        print("%-8s %-8s %s\n         held by: %s" % (s, r["need"], r["path"], held))
    print("fetch-vendor-files: %d of %d file(s) present with the expected bytes and mode; %d required missing or wrong"
          % (len(rows) - len(bad), len(rows), len(req)))
    return 1 if req else 0


# ---- the checkout's local Git excludes -----------------------------------------------------------------------------------------

EXCLUDE_BEGIN = b"# >>> fetch-vendor-files.py: the vendor's files it writes (made from scripts/vendor-files.tsv at every fetch) >>>"
EXCLUDE_END = b"# <<< fetch-vendor-files.py <<<"


def _git(top, *args):
    """git's answer in TOP (stripped), or None when git is missing or refuses"""
    try:
        r = subprocess.run(["git", "-C", top] + list(args), stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=60)
    except (OSError, subprocess.SubprocessError):
        return None
    return r.stdout.decode("utf-8", "surrogateescape").strip() if r.returncode == 0 else None


def _exclude_pattern(rel):
    """an exclude pattern that matches exactly the path rel (relative to the repository's top), anchored there"""
    p = re.sub(r"([\\*?\[])", r"\\\1", rel)
    if p.endswith(" "):
        p = p[:-1] + "\\ "
    return "/" + p


def exclude_vendor_files(top, rows):
    """keep the table's files out of a broad `git add` in the checkout holding TOP: ONE marked block in its local excludes file
    (`git rev-parse --git-path info/exclude`: a linked worktree's lives in the common directory), every row as a pattern
    anchored at the repository's top, the block replaced whole between its two marker lines and every other byte of the file
    kept; the file is not rewritten when it already holds that block. Returns the one line to print; never fails the run."""
    if _git(top, "rev-parse", "--is-inside-work-tree") != "true":
        return "not inside a Git work tree: the vendor's files are not listed in any Git excludes"
    toplevel = _git(top, "rev-parse", "--show-toplevel")
    xp = _git(top, "rev-parse", "--git-path", "info/exclude")
    if not toplevel or not xp:
        return "git did not name this checkout's excludes file: the vendor's files are not listed in it"
    if not os.path.isabs(xp):
        xp = os.path.join(top, xp)
    prefix = os.path.relpath(os.path.realpath(top), os.path.realpath(toplevel))
    pats = sorted({_exclude_pattern(os.path.normpath(os.path.join(prefix, "package/gpon", r["path"])).replace(os.sep, "/"))
                   for r in rows})
    block = [EXCLUDE_BEGIN] + [s.encode("utf-8", "surrogateescape") for s in pats] + [EXCLUDE_END]
    try:
        with open(xp, "rb") as f:
            data = f.read()
    except FileNotFoundError:
        data = b""
    except OSError as e:
        return "%s cannot be read (%s): the vendor's files are not listed in it" % (xp, e.strerror)
    parts = data.split(b"\n") if data else []
    begin = [i for i, l in enumerate(parts) if l.rstrip(b"\r") == EXCLUDE_BEGIN]
    if begin:
        end = next((i for i in range(begin[0] + 1, len(parts)) if parts[i].rstrip(b"\r") == EXCLUDE_END), None)
        if end is None:
            return "%s holds this program's first marker line without its last one: left as it is" % xp
        new = b"\n".join(parts[:begin[0]] + block + parts[end + 1:])
    else:
        new = data + (b"\n" if data and not data.endswith(b"\n") else b"") + b"\n".join(block) + b"\n"
    if new == data:
        return "the %d files of the table are listed in %s already (Git leaves them out)" % (len(pats), xp)
    try:
        os.makedirs(os.path.dirname(xp), exist_ok=True)
        tmp = xp + ".fetch-vendor-files"
        with open(tmp, "wb") as f:
            f.write(new)
        if os.path.exists(xp):
            shutil.copymode(xp, tmp)
        os.replace(tmp, xp)
    except OSError as e:
        return "%s cannot be written (%s): the vendor's files are not listed in it" % (xp, e.strerror)
    return "the %d files of the table are listed in %s (Git leaves them out)" % (len(pats), xp)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0], formatter_class=argparse.RawDescriptionHelpFormatter,
                                 epilog=__doc__.split("\n", 2)[2])
    ap.add_argument("--image", action="append", default=[])
    ap.add_argument("--rootfs", action="append", default=[])
    ap.add_argument("--ssh", action="append", default=[])
    ap.add_argument("--ssh-cmd", default="ssh")
    ap.add_argument("--top", default=os.path.dirname(HERE))
    ap.add_argument("--table", default=TABLE)
    ap.add_argument("--package", action="append", default=[])
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--brief", action="store_true")
    ap.add_argument("--dry-run", action="store_true")
    a = ap.parse_args(argv)
    rows, tags = load_table(a.table)
    all_rows = rows
    if a.package:
        unknown = set(a.package) - {r["path"].split("/")[0] for r in rows}
        if unknown:
            ap.error("no rows for package(s) %s" % ", ".join(sorted(unknown)))
        rows = [r for r in rows if r["path"].split("/")[0] in a.package]
    if a.check:
        if a.image or a.rootfs or a.ssh:
            ap.error("--check reads no input")
        return check(a.top, rows, tags, a.brief)
    if not (a.image or a.rootfs or a.ssh):
        ap.error("name at least one input (--image, --rootfs or --ssh), or --check")
    wanted = sorted({s for r in rows for s in r["src"]})
    work = tempfile.mkdtemp(prefix="fetch-vendor-files.")
    try:
        sources = []
        try:
            for d in a.rootfs:
                if not os.path.isdir(d):
                    raise InputError("%s: not a directory" % d)
                sources.append(Rootfs(d, d))
            for i in a.image:
                sources += open_image(i, a.top, wanted, work)
            for h in a.ssh:
                sources.append(Ssh(h, a.ssh_cmd, wanted))
        except (InputError, OSError, zipfile.BadZipFile) as e:
            print("fetch-vendor-files: %s" % e, file=sys.stderr)
            return 2
        got = fetch(a.top, rows, sources, write=not a.dry_run)
    finally:
        shutil.rmtree(work, ignore_errors=True)
    # each row by what is true after the run (with --dry-run: after a real one): this run's inputs gave it, or the destination
    # holds the expected bytes and mode already, or neither
    supplied, present, miss = 0, 0, []
    for r in rows:
        how = got[r["path"]]
        note = ""
        if how:
            word, note = "supplied", "  <- " + how
            supplied += 1
        else:
            st = state(a.top, r)
            if st == "ok":
                word = "present"
                present += 1
            else:
                word = "absent" if r["need"] == "optional" else "MISSING"
                if r["need"] == "required":
                    miss.append(r)
                if st in ("wrong", "mode"):
                    note = "  (the file there is not the expected %s)" % ("bytes" if st == "wrong" else "mode")
        print("%-9s %-8s %s%s" % (word, r["need"], r["path"], note))
    print("fetch-vendor-files: %d of %d supplied by these inputs, %d present already%s; %d required missing"
          % (supplied, len(rows), present, " (dry run: nothing written)" if a.dry_run else "", len(miss)))
    if not a.dry_run:
        print("fetch-vendor-files: Git: " + exclude_vendor_files(a.top, all_rows))
    return 1 if miss else 0


# ---- the texts the rules add (this project's own) ----------------------------------------------------------------------------

ROGUE_NOTE = [
    "\t# The two RogueAlarm options below sat under monitor in the original file, but the optic driver's",
    "\t# config_apply reads global.RogueAlarm_Threshold_P0/P1 only, so the previous key's value was sent instead.",
    "\t# The driver only stores and reads back these two bytes: no consumer.",
]
ROGUE_LEFT = "\t# RogueAlarm_Threshold_P0/P1 moved to the global section"


if __name__ == "__main__":
    sys.exit(main())
