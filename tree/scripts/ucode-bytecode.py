#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""ucode-bytecode.py — compile every ucode program in a package install root to stripped ucode BYTECODE. This is the ONE
helper: the package build runs it on a package's install root (IDIR) through include/ucode-bytecode.mk, and the image's checks
and the equivalence tests run it on other roots.

WHAT IT DECIDES, PER FILE — from the CONSUMER that loads the file on the unit, because bytecode freezes the compile-time options
(DATA, ucode 2026.06.03 program.c write_function: the strict flag is per function; lexer.c: template vs raw is lexing; a precompiled
file ignores the loader's raw_mode/strict):
  - template (-T) or raw script;  - strict (-S) or not (a 'use strict' pragma in the file wins either way);
  - module (-cmodule: a file with exports, loaded by name through a static import or a dynload) or plain program;
  - the interpreter line of an executable is kept exactly as it was (-cinterp=…), every other file gets none.
  The consumers (DATA, their sources): ucode(1) main.c and a shebang exec = raw, non-strict, lstrip+trim; rpcd ucode.c = raw,
  non-strict; uhttpd ucode.c (the uhttpd handler) = TEMPLATE, non-strict; netifd ucode.c (main.uc, and proto.uc through its
  loadfile) = raw, STRICT; `utpl -S` (fw4) = template, STRICT, and include()/require() inherit the VM's options (lib.c
  uc_include_common, uc_require_ucode); LuCI's runtime.uc loadfile(path, {raw_mode:false}) = template, non-strict (its VM is
  ucode(1) or uhttpd, both non-strict); a static import compiles the module raw + strict (compiler.c
  uc_compiler_compile_module_source) and a dynload of a precompiled module loads it by NAME through REQUIRE_SEARCH_PATH.
  A file no rule knows is LEFT AS SOURCE and reported (until a rule decides it).

WHAT IT KEEPS AS SOURCE, BY RULE: a library (a file with `export`s) OUTSIDE the module search path (usr/share/ucode). Such a file
can only be imported by PATH ('./utils.uc', '/usr/share/…/model.uc'); every importer we ship is compiled with the library
embedded (that is what a static import does), and a bytecode copy would turn an on-unit SOURCE importer's static import into a
by-name dynload that cannot resolve a path (compiler.c: "We do not yet support linking precompiled modules at compile time").

LIBRARIES — ONE COPY EACH: a library on the search path (usr/share/ucode/a/b.uc, module `a.b`) ships as ONE precompiled
module file, and every file of the same root (package) that imports it BY THAT NAME is compiled with `-c dynlink=a.b`: the import becomes a run-time load of that file
(I_DYNLOAD — the same instruction an on-unit source importer of a precompiled module gets), cached per VM by name, so one instance
per VM and live export bindings, as with a static import. A by-name import that resolves only RELATIVE to the importer ('./*.uc'
in the search path: http.uc's 'luciplugins') cannot be loaded by name at run time and stays compiled in; so do imports by PATH.
This needs a libucode that binds a precompiled module's exports correctly when the module has another module compiled into it:
package/utils/ucode/patches/120-*.patch. The helper PROVES its host ucode has the fix before it relies on it (rc 2 otherwise),
and every package it compiles depends on our libucode's loader revision (include/ucode-bytecode.mk UCODE_BYTECODE_GUARD).

HOW IT COMPILES: the host ucode (ucode/host, built from the same source as the target's; host and target output are
byte-identical) with `-s` (stripped: no line numbers, no function or argument
names in a traceback or a function's string form — the accepted cost). Every file is compiled from the PRISTINE root before any
output replaces a source, so a static import of a path-imported library always embeds its source. Native modules (uci, ubus, luci.core, …) resolve to their .so in the root or in --native-root (the host ucode lacks
them): the compiler then emits a runtime load, as the unit's own compiler does. An ABSOLUTE static import ('/usr/share/…') is
resolved inside the root: the file is compiled from a copy whose specifier is replaced by an EQUAL-LENGTH relative path to a
symlink (the bytecode records source offsets, so the length must not change). An absolute import that the root does not hold is an
error — it would otherwise embed a file of the BUILD MACHINE. Every output is checked: magic, UCODE_BYTECODE_VERSION, module flag.

USAGE
  ucode-bytecode.py --ucode HOST_UCODE --root DIR [--native-root DIR]... [--expect-version N] [--package NAME] [--dry-run] [-q]
EXIT 0 done (unknown files reported, left as source) · 1 a compile or a check failed (nothing is replaced) · 2 usage/environment (a host ucode without
     the loader fix above, when this root needs it, included)
LIMITATIONS
  - The consumer table is by INSTALL PATH: a file loaded by a consumer other than the one its path implies (e.g. a LuCI controller
    require()d from a strict VM) gets the wrong strictness. A 'use strict' pragma in the file makes strictness moot.
  - Detection of a ucode file here = shebang naming ucode/utpl, a .uc/.ut name, or a file under usr/share/rpcd/ucode/. A ucode
    program with none of those is not seen.
  - ONE COPY PER LIBRARY holds within a root = one PACKAGE: a by-name import of a library that ANOTHER package ships (found
    through --native-root) is still compiled in, so that library then exists twice on the unit (and two instances if both are
    loaded in one VM). DATA: every by-name import of a ucode library in the image is inside luci-base.
  - A by-name import that resolves only through './*.uc' (relative to the importer: http.uc's 'luciplugins') stays compiled in,
    and that library's own file ships too — a second copy (luci/luciplugins.uc, 1,144 B) nobody loads by name today.
  - Imports are found by a regex over the source text with comments removed (embedded_imports), not by the compiler: an import
    the regex misses is compiled in as before (a duplicate, never a broken load).
"""
import argparse, os, re, shutil, subprocess, sys, tempfile

MAGIC = b'\x1bucb'
F_EXPORTS = 1 << 3                       # program.c UC_PROGRAM_F_EXPORTS
RX_SHEBANG = re.compile(rb'^#!\s*(\S+)(?:\s+(\S+))?(.*)$')
RX_EXPORT = re.compile(r'(?m)^[ \t]*export\b')
RX_ABS_IMPORT = re.compile(r'''(\bimport\b[^;'"]*?\bfrom\s*|\bimport\s*)(['"])(/[^'"\n]+)\2''')


def bytecode_header(data):
    """(version, flags) when data is ucode bytecode (after an optional #! line), else None."""
    off = 0
    if data[:2] == b'#!':
        nl = data.find(b'\n')
        if nl < 0:
            return None
        off = nl + 1
    if data[off:off + 4] != MAGIC or len(data) < off + 8:
        return None
    flags = int.from_bytes(data[off + 4:off + 8], 'big')
    return flags >> 24, flags & 0xffffff


def shebang_interp(data):
    """The interpreter text of a ucode/utpl shebang ('/usr/bin/ucode', '/usr/bin/env ucode'), '' if the shebang names another
    interpreter, None without a shebang. Raises ValueError for a ucode shebang with arguments (its options would be frozen)."""
    if data[:2] != b'#!':
        return None
    line = data.split(b'\n', 1)[0]
    m = RX_SHEBANG.match(line)
    if not m:
        return ''
    prog, arg, rest = m.group(1), m.group(2), m.group(3).strip()
    base = os.path.basename(prog)
    if base == b'env':
        if arg is None or os.path.basename(arg) not in (b'ucode', b'utpl'):
            return ''
        if rest:
            raise ValueError('ucode shebang with arguments: %r' % line)
        return (prog + b' ' + arg).decode()
    if base not in (b'ucode', b'utpl'):
        return ''
    if arg is not None or rest:
        raise ValueError('ucode shebang with arguments: %r' % line)
    return prog.decode()


def is_candidate(rel, data):
    """A file this helper looks at: ucode shebang, .uc/.ut, or an rpcd ucode plugin."""
    if bytecode_header(data) is not None:
        return True
    try:
        if shebang_interp(data):
            return True
    except ValueError:
        return True
    return rel.endswith(('.uc', '.ut')) or rel.startswith('usr/share/rpcd/ucode/')


# (rule, predicate(rel, text, interp), mode, strict, consumer). First match wins; library rules come first (see decide()).
RULES = [
    ('exec', lambda r, t, i: bool(i), 'script', False,
     'executed through its shebang, or as `ucode FILE` (ucode main.c: raw, non-strict)'),
    ('rpcd', lambda r, t, i: r.startswith('usr/share/rpcd/ucode/'), 'script', False,
     'rpcd-mod-ucode plugin (rpcd ucode.c config: raw, non-strict)'),
    ('uhttpd-handler', lambda r, t, i: r == 'usr/share/ucode/luci/uhttpd.uc', 'template', False,
     'uhttpd-mod-ucode handler (uhttpd ucode.c config: raw_mode false, non-strict)'),
    ('luci-template', lambda r, t, i: r.startswith('usr/share/ucode/luci/template/') and r.endswith('.ut'), 'template', False,
     "LuCI runtime.uc loadfile(path, {raw_mode:false}) in a non-strict VM"),
    ('fw4-template', lambda r, t, i: r.startswith('usr/share/firewall4/') and r.endswith('.uc'), 'template', True,
     "fw4: `utpl -S main.uc`, include() inherits the VM's template + strict options"),
    ('fw4-module', lambda r, t, i: r == 'usr/share/ucode/fw4.uc', 'script', True,
     "require('fw4') from fw4's `utpl -S` VM (require inherits strict; raw)"),
    ('netifd', lambda r, t, i: re.match(r'lib/netifd/[^/]+\.uc$', r) is not None, 'script', True,
     'netifd ucode.c (main.uc; proto.uc through its loadfile): raw, STRICT'),
    ('ucode-required', lambda r, t, i: r.startswith('usr/share/ucode/') and r.endswith('.uc'), 'script', False,
     "require(name) from a non-strict VM (LuCI's dispatcher: controllers)"),
    ('omci-ng', lambda r, t, i: r.startswith('usr/share/omci-ng/') and r.endswith('.uc'), 'script', False,
     'loadfile() from rpcd (luci.gpon) or from ucode(1) (omci_assist, omci_mib): raw, non-strict'),
]


KEEP = {}


USER_KEEP = {}


# Libraries DROPPED from the package after the compile, by a USER DECISION: the compile needs them (an importer embeds them), the
# unit never reads them. The helper removes one only when a compiled importer in the same package really embedded it, else it is an
# error (a drop that would break a by-path importer on the unit).
DROP_AFTER = {
    'usr/share/omci-ng/assist/model.uc':
        "embedded into model_load.uc's bytecode (and omci_mib's / mib.uc's through it); nothing on the unit reads the file — "
        'kept off the unit (~22 KB)',
}


def decide(rel, data, ignore_keep=False):
    """-> dict(mode=script|template|module|keep|bytecode|unknown|none, strict, interp, rule, consumer)."""
    bc = bytecode_header(data)
    if bc is not None:
        return dict(mode='bytecode', version=bc[0], flags=bc[1], rule='bytecode', consumer='already bytecode')
    try:
        interp = shebang_interp(data)
    except ValueError as e:
        return dict(mode='unknown', rule='shebang-args', consumer=str(e))
    if interp == '':
        return dict(mode='none')      # a shebang naming another interpreter: not a ucode program, whatever its name
    if interp is None and not (rel.endswith(('.uc', '.ut')) or rel.startswith('usr/share/rpcd/ucode/')):
        return dict(mode='none')
    text = data.decode('utf-8', 'replace')
    if rel in KEEP and not ignore_keep:
        return dict(mode='keep', rule='keep-by-name', consumer=KEEP[rel])
    if rel in USER_KEEP:
        return dict(mode='keep', rule='keep-by-decision', consumer=USER_KEEP[rel])
    if RX_EXPORT.search(text) and not interp:
        if rel.startswith('usr/share/ucode/') and rel.endswith('.uc'):
            return dict(mode='module', strict=True, interp=None, rule='library-by-name',
                        consumer='static import by name (compiled in, raw+strict) or a dynload of the precompiled module')
        # (main() demotes it to keep/library-embeds-module when it statically imports another ucode module)
        return dict(mode='keep', rule='library-by-path',
                    consumer='a library outside usr/share/ucode is imported by PATH: every importer we ship embeds it; '
                             'a bytecode copy would break an on-unit source importer (a precompiled import becomes a '
                             'by-name dynload)')
    for name, pred, mode, strict, consumer in RULES:
        if pred(rel, text, interp):
            if name == 'exec' and interp.endswith('utpl'):
                mode = 'template'     # utpl(1) = ucode in template mode (main.c: argv[0] "utpl")
            return dict(mode=mode, strict=strict, interp=interp or None, rule=name, consumer=consumer)
    return dict(mode='unknown', rule='no-consumer-rule', consumer='no rule names the program that loads this file')


def scan(root):
    """[(rel, data, decision)] for every regular file under root that is a ucode candidate."""
    out = []
    for dp, dns, fns in os.walk(root):
        dns.sort()
        for fn in sorted(fns):
            p = os.path.join(dp, fn)
            if os.path.islink(p) or not os.path.isfile(p):
                continue
            rel = os.path.relpath(p, root)
            if rel.startswith(('CONTROL/', 'lib/apk/')):
                continue
            with open(p, 'rb') as f:
                data = f.read()
            if not is_candidate(rel, data):
                continue
            out.append((rel, data, decide(rel, data)))
    return out


RX_IMPORT = re.compile(r'''(?:\bimport\b[^;'"]*?\bfrom\s*|\bimport\s*)(['"])([^'"\n]+)\1''')
HOST_MODDIR = None


def embedded_imports(root, natives, rel, data):
    """the static imports of rel that are ucode MODULES (compiled in), not native .so extensions"""
    out = []
    text = re.sub(r'(?s)/\*.*?\*/', '', data.decode('utf-8', 'replace'))
    text = re.sub(r'(?m)^\s*//.*$', '', text)
    for m in RX_IMPORT.finditer(text):
        name = m.group(2)
        if '/' in name:
            out.append(name)
            continue
        so = name.replace('.', '/') + '.so'
        bases = [root] + natives
        if any(os.path.isfile(os.path.join(b, 'usr/lib/ucode', so)) for b in bases):
            continue
        if HOST_MODDIR and os.path.isfile(os.path.join(HOST_MODDIR, so)):
            continue
        out.append(name)
    return sorted(set(out))


def search_args(root, natives):
    args = []
    for base in [root] + natives:
        args += ['-L', os.path.join(base, 'usr/lib/ucode/*.so')]
    for base in [root] + natives:
        args += ['-L', os.path.join(base, 'usr/share/ucode/*.uc')]
    return args


def compile_one(ucode, root, natives, rel, data, d, outp):
    """Compile root/rel to outp. Returns (ok, message)."""
    src = os.path.join(root, rel)
    srcdir = os.path.dirname(src)
    text = data.decode('utf-8', 'replace')
    made = []
    try:
        absimps = sorted({m.group(3) for m in RX_ABS_IMPORT.finditer(text)})
        compile_src = src
        if absimps:
            new = text
            for n, spec in enumerate(absimps):
                target = os.path.join(root, spec.lstrip('/'))
                if not os.path.isfile(target):
                    return False, 'absolute import %r is not in the root (refusing to compile against the build machine)' % spec
                width = len(spec) - 2
                tag = '.ubc%d_' % n
                if width < len(tag) + 1:
                    return False, 'absolute import %r too short for an equal-length relative path' % spec
                name = (tag + 'x' * width)[:width]
                link = os.path.join(srcdir, name)
                if os.path.lexists(link):
                    return False, 'scratch name %s exists' % link
                os.symlink(target, link)
                made.append(link)
                new = re.sub(r'''(['"])%s\1''' % re.escape(spec), lambda m: m.group(1) + './' + name + m.group(1), new)
            compile_src = os.path.join(srcdir, '.ubc_src_' + os.path.basename(src))
            with open(compile_src, 'w', encoding='utf-8') as f:
                f.write(new)
            made.append(compile_src)
            if len(new.encode('utf-8')) != len(data):
                return False, 'internal: the import rewrite changed the source length'
        cflags = ['module'] if d['mode'] == 'module' else []
        cflags.append('interp=' + d['interp'] if d.get('interp') else 'no-interp')
        cflags += ['dynlink=' + name for name in d.get('dynlink', ())]
        cmd = [ucode] + search_args(root, natives)
        if d.get('strict'):
            cmd.append('-S')
        if d['mode'] == 'template':
            cmd.append('-T')
        cmd += ['-c' + ','.join(cflags), '-s', '-o', outp, compile_src]
        r = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
        if r.returncode != 0 or not os.path.isfile(outp):
            return False, 'ucode rc %d: %s' % (r.returncode, r.stdout.decode('utf-8', 'replace').strip()[:2000])
        return True, ''
    finally:
        for p in made:
            try:
                os.unlink(p)
            except OSError:
                pass


def library_rel(name):
    """the search-path file of a by-name module ('luci.http' -> usr/share/ucode/luci/http.uc), None for a non-name"""
    if not re.match(r'^[A-Za-z0-9_]+(\.[A-Za-z0-9_]+)*$', name):
        return None
    return 'usr/share/ucode/' + name.replace('.', '/') + '.uc'


def plan(root, natives, items, same_owner=None):
    """decide() per file, then (see LIBRARIES) give every compiled file the list of by-name imports to load at run time
    (d['dynlink']): the libraries of this root that ship as their own precompiled module. same_owner(importer, library) -> bool
    restricts that to one package when root is a whole rootfs; per package the root IS the package."""
    items = list(items)
    modules = {rel for rel, data, d in items if d['mode'] == 'module' or
               (d['mode'] == 'bytecode' and d['flags'] & F_EXPORTS and rel.startswith('usr/share/ucode/'))}
    for n, (rel, data, d) in enumerate(items):
        if d['mode'] not in ('script', 'template', 'module'):
            continue
        dyn = []
        for name in embedded_imports(root, natives, rel, data):
            lib = library_rel(name)
            if lib and lib in modules and lib != rel and (same_owner is None or same_owner(rel, lib)):
                dyn.append(name)
        if dyn:
            d = dict(d, dynlink=sorted(dyn))
            items[n] = (rel, data, d)
    return items


_EXPORT_PROBE = {
    'n.uc': "export const NN = 7;\nexport function helper() { return 'helper'; }\n",
    'm.uc': "import { NN, helper } from './n.uc';\nexport let X = 1;\nexport function bump() { X++; }\n"
            "export default function f() { return 'f:' + NN; };\n",
    'main.uc': "import f, { X, bump } from 'm';\nlet a = (type(f) == 'function') ? f() : f;\nlet b = X;\n"
               "if (type(bump) == 'function') bump();\nprint(a, ' ', b, ' ', X, '\\n');\n",
}


def host_binds_exports(ucode):
    """True when `ucode` binds the exports of a precompiled module with a module compiled into it correctly (the loader fix of
    package/utils/ucode/patches/120-*.patch)"""
    with tempfile.TemporaryDirectory(prefix='ucode-bytecode-probe.') as tmp:
        for d in ('src', 'bc', 'main'):          # main.uc apart: './*.uc' must not find the source m.uc for the bytecode run
            os.makedirs(os.path.join(tmp, d))
        for fn, text in _EXPORT_PROBE.items():
            with open(os.path.join(tmp, 'main' if fn == 'main.uc' else 'src', fn), 'w') as f:
                f.write(text)
        shutil.copyfile(os.path.join(tmp, 'src/n.uc'), os.path.join(tmp, 'bc/n.uc'))
        r = subprocess.run([ucode, '-cmodule', '-s', '-o', os.path.join(tmp, 'bc/m.uc'), os.path.join(tmp, 'src/m.uc')],
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60)
        if r.returncode or not os.path.isfile(os.path.join(tmp, 'bc/m.uc')) or \
                bytecode_header(open(os.path.join(tmp, 'bc/m.uc'), 'rb').read(64)) is None:
            return False
        outs = []
        for d in ('src', 'bc'):
            r = subprocess.run([ucode, '-L', os.path.join(tmp, d, '*.uc'), os.path.join(tmp, 'main/main.uc')],
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60)
            outs.append(r.stdout if r.returncode == 0 else None)
        return outs[0] == b'f:7 1 2\n' and outs[1] == outs[0]


def main():
    ap = argparse.ArgumentParser(description=__doc__.split('\n')[0])
    ap.add_argument('--ucode', help='the HOST ucode binary (staging_dir/hostpkg/bin/ucode)')
    ap.add_argument('--root', required=True, help='the root to compile in place (a package IDIR, or a rootfs copy)')
    ap.add_argument('--native-root', action='append', default=[], help='a root whose usr/lib/ucode/*.so resolve native modules')
    ap.add_argument('--expect-version', type=int, help='UCODE_BYTECODE_VERSION every output must carry')
    ap.add_argument('--package', default='', help='name for the log lines')
    ap.add_argument('--dry-run', action='store_true', help='print the decisions, compile nothing')
    ap.add_argument('-q', '--quiet', action='store_true')
    a = ap.parse_args()
    root = os.path.abspath(a.root)
    tag = 'ucode-bytecode: %s' % (a.package or root)
    if not os.path.isdir(root):
        print('%s: no such root %s' % (tag, root), file=sys.stderr)
        return 2
    items = scan(root)
    natives = [os.path.abspath(n) for n in a.native_root if os.path.isdir(n)]
    global HOST_MODDIR
    if a.ucode:
        HOST_MODDIR = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(a.ucode))), 'lib/ucode')
    items = plan(root, natives, items)
    if a.dry_run:
        for rel, data, d in items:
            print('%s %s %s%s%s [%s]' % (rel, d['mode'], 'strict ' if d.get('strict') else '', d.get('rule'),
                                         (' dynlink=' + ','.join(d['dynlink'])) if d.get('dynlink') else '', d.get('consumer')))
        return 0
    if not a.ucode or not os.access(a.ucode, os.X_OK):
        print('%s: host ucode %r is not executable (build ucode/host first)' % (tag, a.ucode), file=sys.stderr)
        return 2
    need = sorted({rel for rel, data, d in items if d.get('dynlink') or (d['mode'] == 'module' and
                   set(embedded_imports(root, natives, rel, data)) - set(d.get('dynlink', ())))})
    if need and not host_binds_exports(a.ucode):
        print('%s: host ucode %s binds the exports of a precompiled module with a module compiled into it at the WRONG offset '
              '(the export-table defect): it lacks package/utils/ucode/patches/120-*.patch, and so would the target libucode — rebuild '
              'ucode (host and target) with it (needed here by %s)' % (tag, a.ucode, ', '.join(need)), file=sys.stderr)
        return 2
    todo = [(rel, data, d) for rel, data, d in items if d['mode'] in ('script', 'template', 'module')]
    errors, done = [], []
    with tempfile.TemporaryDirectory(prefix='ucode-bytecode.') as tmp:
        for n, (rel, data, d) in enumerate(todo):
            outp = os.path.join(tmp, '%04d' % n)
            ok, msg = compile_one(a.ucode, root, natives, rel, data, d, outp)
            if not ok:
                errors.append('%s: %s' % (rel, msg))
                continue
            with open(outp, 'rb') as f:
                out = f.read()
            hdr = bytecode_header(out)
            if hdr is None:
                errors.append('%s: output is not bytecode' % rel)
            elif a.expect_version is not None and hdr[0] != a.expect_version:
                errors.append('%s: bytecode version %d, expected %d (UCODE_BYTECODE_VERSION in include/ucode-bytecode.mk)'
                              % (rel, hdr[0], a.expect_version))
            elif d['mode'] == 'module' and not hdr[1] & F_EXPORTS:
                # (the flag is also set on a program that statically imports a module: its export table is the program's,
                #  program.c uc_program_write — so only module => flag is checkable)
                errors.append('%s: compiled as a module but carries no export table' % rel)
            elif d.get('interp') and not out.startswith(('#!' + d['interp'] + '\n').encode()):
                errors.append('%s: interpreter line lost' % rel)
            else:
                done.append((rel, outp, len(data), len(out), d))
        for n, (rel, data, d) in enumerate(items):
            if d.get('rule') != 'keep-by-name':
                continue
            d2 = decide(rel, data, ignore_keep=True)
            if d2['mode'] in ('script', 'template', 'module'):
                ok, _ = compile_one(a.ucode, root, natives, rel, data, d2, os.path.join(tmp, 'keep%04d' % n))
                if ok:
                    errors.append('%s: a KEEP row exempts it, but it now compiles (%s): delete the row in KEEP' % (rel, d2['rule']))
        # DROP_AFTER: prove each listed file present here is embedded by a file compiled in this run, before replacing anything
        drops = []
        for rel_d in sorted(DROP_AFTER):
            if not os.path.isfile(os.path.join(root, rel_d)):
                continue
            emb = False
            for rel_i, data_i, d_i in items:
                if d_i.get('mode') not in ('script', 'template', 'module'):
                    continue
                for name in embedded_imports(root, natives, rel_i, data_i):
                    if name in d_i.get('dynlink', ()):
                        continue                # loaded at run time, not embedded: dropping it would break the importer
                    p_i = os.path.normpath(os.path.join(os.path.dirname(rel_i), name)) if name.startswith('.') else name.lstrip('/')
                    if p_i == rel_d:
                        emb = True
            if emb:
                drops.append(rel_d)
            else:
                errors.append('%s: in DROP_AFTER but no file compiled here embeds it — dropping it would break its importer' % rel_d)
        if errors:
            for e in errors:
                print('%s: ERROR %s' % (tag, e), file=sys.stderr)
            print('%s: %d error(s): nothing replaced' % (tag, len(errors)), file=sys.stderr)
            return 1
        if not a.quiet:
            for rel, data, d in items:
                if d.get('dynlink'):
                    print('%s: %s loads %s at run time (one copy per library)' % (tag, rel, ', '.join(d['dynlink'])))
        for rel, outp, n0, n1, d in done:
            dst = os.path.join(root, rel)
            mode = os.stat(dst).st_mode & 0o7777
            shutil.copyfile(outp, dst + '.ubc-new')
            os.chmod(dst + '.ubc-new', mode)
            os.replace(dst + '.ubc-new', dst)
            if not a.quiet:
                print('%s: %s %s%s %d -> %d B' % (tag, rel, d['mode'], ',strict' if d.get('strict') else '', n0, n1))
        for rel_d in drops:
            os.remove(os.path.join(root, rel_d))
            print('%s: %s DROPPED (embedded by its importer; %s)' % (tag, rel_d, DROP_AFTER[rel_d]))
    gone = [rel for rel, data, d in items if rel in DROP_AFTER and not os.path.exists(os.path.join(root, rel))]
    for rel, data, d in items:
        if d['mode'] in ('keep', 'unknown') and rel not in gone:
            print('%s: %s left as SOURCE (%s: %s)' % (tag, rel, d['rule'], d['consumer']))
    if not a.quiet:
        print('%s: %d compiled, %d already bytecode, %d left as source%s' % (
            tag, len(done), sum(1 for i in items if i[2]['mode'] == 'bytecode'),
            sum(1 for i in items if i[2]['mode'] in ('keep', 'unknown') and i[0] not in gone),
            (', %d dropped' % len(gone)) if gone else ''))
    return 0


if __name__ == '__main__':
    sys.exit(main())
