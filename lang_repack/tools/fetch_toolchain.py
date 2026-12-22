#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""fetch_toolchain.py — fetch and verify the ONE cross toolchain lang_repack is built with: a pinned Zig release (its
`zig cc` builds the static Linux x86_64 program against musl and the Windows x86_64 .exe against its bundled mingw-w64).

    python3 lang_repack/tools/fetch_toolchain.py            # fetch (once), verify, unpack; prints the zig path
    python3 lang_repack/tools/fetch_toolchain.py --check    # verify what is installed, fetch nothing (rc 1 if missing / bad)

WHERE: lang_repack/toolchain/ (never committed), or LANG_REPACK_TOOLCHAINS=DIR (the Makefile passes its TOOLCHAINS):
  dl/zig-x86_64-linux-<V>.tar.xz (+ .minisig) — the downloads, kept;  zig-x86_64-linux-<V>/ — the unpacked toolchain.
VERIFIED BY two independent checks, both pinned HERE (never read from the network at run time):
  1. the tarball's sha256 (ziglang.org/download/index.json for the release, copied below);
  2. its minisign signature (.minisig beside the tarball on ziglang.org) against the Zig Software Foundation's public key
     (published on ziglang.org/download), verified with Ed25519 here (python3-cryptography; prehashed BLAKE2b-512 "ED" or
     legacy "Ed"), the trusted comment included.
A mismatch removes nothing and installs nothing: rc 1 with the reason. No administrator rights, no package manager.
Exit codes: 0 ok · 1 verification / fetch failure · 2 usage.
"""
import base64, hashlib, os, shutil, subprocess, sys, tarfile, urllib.request

ZIG_VERSION = "0.17.1"
ZIG_TARBALL = f"zig-x86_64-linux-{ZIG_VERSION}.tar.xz"
ZIG_URL = f"https://ziglang.org/download/{ZIG_VERSION}/{ZIG_TARBALL}"
ZIG_SHA256 = "3581863e3cbcfd0fce0efc682ce7e9e93da96668a977791d356a26d2a7e9b17a"   # index.json
ZIG_SIZE = 57411036
ZIG_PUBKEY = "RWSGOq2NVecA2UPNdBUZykf1CCb147pkmdtYxgb3Ti+JO/wCYvhbAb/U"           # ziglang.org/download


def home():
    return os.environ.get("LANG_REPACK_TOOLCHAINS") or os.path.join(
        os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "toolchain")


def say(msg):
    print(msg, file=sys.stderr)


def minisign_verify(data_path, sig_text, pubkey_b64):
    """True/False — a minisign signature of a file (https://jedisct1.github.io/minisign/ format)."""
    from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PublicKey
    from cryptography.exceptions import InvalidSignature
    pk = base64.b64decode(pubkey_b64)
    if len(pk) != 42 or pk[:2] != b"Ed":
        raise ValueError("bad public key")
    lines = sig_text.splitlines()
    if len(lines) < 4 or not lines[2].startswith("trusted comment: "):
        raise ValueError("bad .minisig layout")
    sig = base64.b64decode(lines[1])
    if len(sig) != 74 or sig[2:10] != pk[2:10]:
        raise ValueError("the signature's key id is not the pinned key's")
    alg, raw = sig[:2], sig[10:]
    with open(data_path, "rb") as f:
        if alg == b"ED":
            h = hashlib.blake2b(digest_size=64)
            for chunk in iter(lambda: f.read(1 << 20), b""):
                h.update(chunk)
            msg = h.digest()
        elif alg == b"Ed":
            msg = f.read()
        else:
            raise ValueError(f"unknown signature algorithm {alg!r}")
    key = Ed25519PublicKey.from_public_bytes(pk[10:])
    trusted = lines[2][len("trusted comment: "):].encode()
    try:
        key.verify(raw, msg)
        key.verify(base64.b64decode(lines[3]), raw + trusted)
    except InvalidSignature:
        return False
    return True


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def fetch(url, dst):
    tmp = dst + ".part"
    with urllib.request.urlopen(url, timeout=120) as r, open(tmp, "wb") as f:
        shutil.copyfileobj(r, f)
    os.replace(tmp, dst)


def main(argv):
    if any(a in ("-h", "--help") for a in argv):
        print(__doc__.strip())
        return 0
    bad = [a for a in argv if a != "--check"]
    if bad:
        say(f"fetch_toolchain: unknown argument {bad[0]!r} (see --help)")
        return 2
    check_only = "--check" in argv
    root = home()
    dl = os.path.join(root, "dl")
    tb = os.path.join(dl, ZIG_TARBALL)
    sig = tb + ".minisig"
    out = os.path.join(root, f"zig-x86_64-linux-{ZIG_VERSION}")
    zig = os.path.join(out, "zig")
    if not check_only:
        os.makedirs(dl, exist_ok=True)
        for u, p in ((ZIG_URL, tb), (ZIG_URL + ".minisig", sig)):
            if not os.path.isfile(p):
                say(f"fetching {u}")
                try:
                    fetch(u, p)
                except OSError as e:
                    say(f"fetch_toolchain: could not download {u}: {e}")
                    return 1
    for p in (tb, sig):
        if not os.path.isfile(p):
            say(f"fetch_toolchain: {p} is missing (run without --check to fetch it)")
            return 1
    if os.path.getsize(tb) != ZIG_SIZE or sha256(tb) != ZIG_SHA256:
        say(f"fetch_toolchain: {tb} does not match the pinned sha256 {ZIG_SHA256} / size {ZIG_SIZE}")
        return 1
    try:
        ok = minisign_verify(tb, open(sig).read(), ZIG_PUBKEY)
    except (ValueError, ImportError) as e:
        say(f"fetch_toolchain: cannot verify the signature: {e}")
        return 1
    if not ok:
        say(f"fetch_toolchain: the minisign signature of {tb} does not verify against the pinned key")
        return 1
    if not os.path.isfile(zig):
        if check_only:
            say(f"fetch_toolchain: {zig} is not unpacked (run without --check)")
            return 1
        tmp = out + ".unpack"
        shutil.rmtree(tmp, ignore_errors=True)
        os.makedirs(tmp)
        with tarfile.open(tb) as t:
            t.extractall(tmp, filter="data")
        inner = os.path.join(tmp, f"zig-x86_64-linux-{ZIG_VERSION}")
        if not os.path.isfile(os.path.join(inner, "zig")):
            say("fetch_toolchain: the tarball has no zig binary where expected")
            return 1
        os.replace(inner, out)
        shutil.rmtree(tmp, ignore_errors=True)
    r = subprocess.run([zig, "version"], capture_output=True, text=True)
    if r.returncode != 0 or r.stdout.strip() != ZIG_VERSION:
        say(f"fetch_toolchain: {zig} version answers {r.stdout.strip()!r} (rc {r.returncode}), expected {ZIG_VERSION}")
        return 1
    print(zig)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
