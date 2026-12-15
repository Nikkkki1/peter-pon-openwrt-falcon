#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""erofs_order_resolve.py — turn the checked-in boot order list into the list `mkfs.erofs --order-hints` reads, check it
against the staged root, and write the read-ahead list the boot's read-ahead program reads.

WHY. The falcon root is EROFS whose small files sit in one packed inode, compressed in 512 KiB clusters; a read of any page
decodes its whole cluster (~0.7 s on this CPU). Packed in the order the boot opens the files, the boot decodes far fewer
clusters before the LAN answers. The list says that order; this step makes it exact for the root being packed, and STOPS
THE BUILD when a listed path is no longer a file of the image — the boot changed, and the list must be refreshed — rather
than silently fall back to tree order for the files that moved.

USAGE
  erofs_order_resolve.py [--readahead IMAGE_PATH] LIST ROOT OUT   (falcon.mk's Image/mkfs/erofs, before mkfs.erofs)
  erofs_order_resolve.py --stabilize LIST ROOT OUT                (making the checked-in list from a census list)
  erofs_order_resolve.py --selftest
LIST   one image path per line; '#' starts a comment line; blank lines are skipped. Three directives, each at most once:
         @rest       every regular file of ROOT the list does not name, in mkfs.erofs's own walk order (a directory's
                     files in name order, then its subdirectories), so the paths listed after it are packed LAST
         @readahead  the paths from here to @lan are the read-ahead list
         @lan        end of the read-ahead list: the boot's LAN answers about here
       A path that is a symlink in ROOT is followed inside ROOT (absolute targets and '..' as on the unit), so the list
       can name a library by a link that survives a version bump.
ROOT   the staged root (include/image.mk's mkfs_target_dir).
OUT    the resolved list: every path a regular file of ROOT, each once (its first place), @rest expanded, directives gone.
A list path ending in .* (NAME.so.*) names the ONE regular file of that directory that matches: a library whose file name
carries its ABI date keeps its place in the list when the date moves. Two or no matches: the line is stale.
--readahead IMAGE_PATH  also write ROOT/IMAGE_PATH (IMAGE_PATH itself may be listed although this run creates it): the resolved paths between @readahead and @lan that were not placed
       earlier in the list (written BEFORE the list is resolved, so the list may name it). Both directives are then required.
--stabilize  rewrite LIST into OUT instead, comments and directives in place, each versioned shared library (name.so.N…)
       replaced by the shortest symlink in its directory that resolves to it (none: the path stays as it is).
EXIT   0 resolved (or stabilized) · 1 a listed path is not a regular file of ROOT (each printed; OUT is not written) or a
       directive is misused · 2 usage. --selftest: 0 every case passes, 1 one failed.
LIMITATIONS  The walk order assumes mkfs.erofs sorts a directory's entries by byte order (strcmp), as 1.9.4 does. Special
       files and symlinks are never placed (mkfs puts them after every listed file; they hold no packed data). A path
       listed twice keeps its first place, silently.
"""
import os, sys, tempfile
import fnmatch

DIRECTIVES = ('@rest', '@readahead', '@lan')


class ListError(Exception):
    pass


def in_root(root, path, hops=0):
    """The real path inside ROOT of image path PATH, following symlinks as the unit would (chroot semantics), or None."""
    parts = [p for p in path.split('/') if p and p != '.']
    cur = []
    while parts:
        p = parts.pop(0)
        if p == '..':
            if cur:
                cur.pop()
            continue
        full = os.path.join(root, *cur, p)
        if os.path.islink(full):
            hops += 1
            if hops > 40:
                return None
            t = os.readlink(full)
            if t.startswith('/'):
                cur = []
            parts = [q for q in t.split('/') if q and q != '.'] + parts
            continue
        cur.append(p)
    return '/' + '/'.join(cur)


def regular(root, path):
    """PATH resolved inside ROOT if it is a regular file there, else None."""
    r = in_root(root, path)
    if r is None:
        return None
    full = os.path.join(root, r.lstrip('/'))
    return r if os.path.isfile(full) and not os.path.islink(full) else None


def walk_order(root):
    """Every regular (non-symlink) file of ROOT in mkfs.erofs's dump order: a directory's files by byte order, then its
    subdirectories, depth first."""
    out = []
    for dp, dn, fn in os.walk(root):
        dn.sort(key=os.fsencode)
        for f in sorted(fn, key=os.fsencode):
            q = os.path.join(dp, f)
            if os.path.isfile(q) and not os.path.islink(q):
                out.append('/' + os.path.relpath(q, root))
    return out


def read_list(path):
    lines = [l.strip() for l in open(path)]
    seen = {}
    for l in lines:
        if l in DIRECTIVES:
            if l in seen:
                raise ListError('%s appears twice' % l)
            seen[l] = True
    return lines


def resolve(lines, root, readahead=None):
    """(resolved paths, read-ahead paths, bad lines). Raises ListError on a misused directive."""
    names = [l for l in lines if l and not l.startswith('#')]
    if readahead is not None:
        if '@readahead' not in names or '@lan' not in names:
            raise ListError('--readahead needs both @readahead and @lan in the list')
        if names.index('@lan') < names.index('@readahead'):
            raise ListError('@lan comes before @readahead')
    out, ra, bad, seen = [], [], [], set()
    rest_at, in_ra = None, False
    for l in names:
        if l == '@rest':
            rest_at = len(out)
            continue
        if l == '@readahead':
            in_ra = True
            continue
        if l == '@lan':
            in_ra = False
            continue
        r = regular(root, l)
        if r is None and l.endswith('.*'):
            # a library named by its ABI date (libubox.so.20261127): the list names it as NAME.so.* and it must be ONE file
            d, pat = os.path.split(l)
            dr = in_root(root, d)
            full = os.path.join(root, dr.lstrip('/')) if dr is not None else None
            hits = sorted(f for f in (os.listdir(full) if full and os.path.isdir(full) else ())
                          if fnmatch.fnmatchcase(f, pat) and regular(root, d + '/' + f)) if full else []
            r = regular(root, d + '/' + hits[0]) if len(hits) == 1 else None
        if r is None and readahead is not None and l == readahead:
            r = l                                   # the read-ahead list itself: this run writes it before mkfs.erofs reads the root
        if r is None:
            bad.append(l)
        elif r not in seen:
            seen.add(r)
            out.append(r)
            if in_ra:
                ra.append(r)
    if rest_at is not None:
        out[rest_at:rest_at] = [p for p in walk_order(root) if p not in seen]
    return out, ra, bad


def write_atomic(path, text, mode=0o644):
    d = os.path.dirname(path) or '.'
    fd, tmp = tempfile.mkstemp(dir=d, prefix='.erofs_order.')
    with os.fdopen(fd, 'w') as f:
        f.write(text)
    os.chmod(tmp, mode)
    os.replace(tmp, path)


def stabilize(lines, root):
    out = []
    for l in lines:
        base = os.path.basename(l)
        if not l or l.startswith('#') or l in DIRECTIVES or '.so.' not in base:
            out.append(l)
            continue
        best, d = l, os.path.dirname(l)
        target = regular(root, l)
        try:
            names = sorted(os.listdir(os.path.join(root, d.lstrip('/'))), key=lambda n: (len(n), os.fsencode(n)))
        except OSError:
            names = []
        for n in names:
            q = d.rstrip('/') + '/' + n
            if os.path.islink(os.path.join(root, q.lstrip('/'))) and target and regular(root, q) == target:
                best = q
                break
        out.append(best if len(best) < len(l) else l)
    return out


def main(argv):
    args, ra_path, stab = [], None, False
    it = iter(argv)
    for x in it:
        if x == '--readahead':
            ra_path = next(it, None)
            if not ra_path or not ra_path.startswith('/'):
                print('erofs-order: --readahead needs an absolute image path', file=sys.stderr)
                return 2
        elif x == '--stabilize':
            stab = True
        elif x.startswith('-'):
            print('erofs-order: unknown option %s' % x, file=sys.stderr)
            return 2
        else:
            args.append(x)
    if len(args) != 3 or (stab and ra_path):
        print(__doc__.split('USAGE')[1].split('LIST ')[0].rstrip(), file=sys.stderr)
        return 2
    src, root, out = args
    root = os.path.realpath(root)
    if not os.path.isdir(root):
        print('erofs-order: %s is not a directory' % root, file=sys.stderr)
        return 2
    try:
        lines = read_list(src)
        if stab:
            res = stabilize(lines, root)
            write_atomic(out, '\n'.join(res) + '\n')
            print('erofs-order: %d lines stabilized' % len(res))
            return 0
        if ra_path is not None:
            # the list may name the read-ahead list itself, which does not exist yet on the first build
            _, ra, bad = resolve(lines, root, readahead=ra_path)
            if not [b for b in bad if in_root(root, b) != in_root(root, ra_path)]:
                write_atomic(os.path.join(root, ra_path.lstrip('/')), '\n'.join(ra) + '\n')
        res, ra, bad = resolve(lines, root, readahead=ra_path)
    except ListError as e:
        print('erofs-order: %s: %s' % (src, e), file=sys.stderr)
        return 1
    if bad:
        for b in bad:
            print('erofs-order: not a file in the image: %s' % b, file=sys.stderr)
        print('erofs-order: %s is stale: %d listed paths are not files of %s; refresh it (record the '
              'order a boot opens the files on a unit, then --stabilize)' % (src, len(bad), root), file=sys.stderr)
        if os.path.exists(out):
            os.unlink(out)
        return 1
    write_atomic(out, '\n'.join(res) + '\n')
    print('erofs-order: %d paths resolved%s' % (len(res), (', %d to read ahead (%s)' % (len(ra), ra_path)) if ra_path else ''))
    return 0


def selftest():
    import shutil, subprocess
    fails = []

    def check(name, ok, detail=''):
        print('%s %s%s' % ('PASS' if ok else 'FAIL', name, (': %s' % detail) if detail and not ok else ''))
        if not ok:
            fails.append(name)

    def make_root(r, order):
        # the same tree, its entries created in ORDER (the output must not depend on it)
        files = {'bin/sh': 'sh', 'etc/b': 'b', 'etc/a': 'a', 'etc/c': 'c', 'etc/d/e': 'e', 'lib/libx.so.1.2': 'x',
                 'lib/liby.so.3': 'y', 'usr/share/z': 'z', 'www/w': 'w', 'Zcap': 'Z'}
        links = {'lib/libx.so': 'libx.so.1.2', 'usr/lib/abs': '/lib/liby.so.3', 'lib/up': '../../../etc/a',
                 'lib/loop': 'loop', 'lib/dirlink': '../etc'}
        keys = sorted(files) if order else sorted(files, reverse=True)
        for k in keys:
            os.makedirs(os.path.dirname(os.path.join(r, k)), exist_ok=True)
            with open(os.path.join(r, k), 'w') as f:
                f.write(files[k])
        for k, t in links.items():
            os.makedirs(os.path.dirname(os.path.join(r, k)), exist_ok=True)
            os.symlink(t, os.path.join(r, k))

    def run(*a):
        p = subprocess.run([sys.executable, '-I', os.path.abspath(__file__)] + list(a), capture_output=True, text=True)
        return p.returncode, p.stdout + p.stderr

    t = tempfile.mkdtemp(prefix='erofs_order_selftest.')
    try:
        r1, r2 = os.path.join(t, 'r1'), os.path.join(t, 'r2')
        make_root(r1, True)
        make_root(r2, False)
        lst = os.path.join(t, 'list')
        with open(lst, 'w') as f:
            f.write('# a comment\n/bin/sh\n/lib/libx.so\n/usr/share/ra.list\n@readahead\n/etc/c\n/usr/lib/abs\n/bin/sh\n'
                    '@lan\n/lib/up\n\n@rest\n/www/w\n')
        o1, o2, o3 = (os.path.join(t, n) for n in ('o1', 'o2', 'o3'))
        rc, msg = run('--readahead', '/usr/share/ra.list', lst, r1, o1)
        got = open(o1).read().split() if os.path.exists(o1) else None
        want = ['/bin/sh', '/lib/libx.so.1.2', '/usr/share/ra.list', '/etc/c', '/lib/liby.so.3', '/etc/a',
                '/Zcap', '/etc/b', '/etc/d/e', '/usr/share/z', '/www/w']
        check('resolves: links followed inside the root, duplicates once, @rest in walk order, listed-after-@rest last',
              rc == 0 and got == want, 'rc %d %s got %s' % (rc, msg.strip(), got))
        ra = os.path.join(r1, 'usr/share/ra.list')
        check('the read-ahead list: @readahead..@lan, resolved, minus what was placed before',
              os.path.exists(ra) and open(ra).read().split() == ['/etc/c', '/lib/liby.so.3'],
              open(ra).read() if os.path.exists(ra) else 'missing')
        rc, msg = run('--readahead', '/usr/share/ra.list', lst, r1, o2)
        check('stable: a second run gives the same bytes', rc == 0 and open(o1).read() == open(o2).read(), msg)
        rc, msg = run('--readahead', '/usr/share/ra.list', lst, r2, o3)
        check('stable: a root whose entries were created in another order gives the same bytes',
              rc == 0 and open(o1).read() == open(o3).read(), msg)

        stale = os.path.join(t, 'stale')
        with open(stale, 'w') as f:
            f.write('/bin/sh\n/etc/gone\n/lib/loop\n/lib/dirlink\n@rest\n')
        open(o2, 'w').write('old')
        rc, msg = run(stale, r1, o2)
        check('a stale path fails (rc 1), each one named, OUT not left behind',
              rc == 1 and '/etc/gone' in msg and '/lib/loop' in msg and '/lib/dirlink' in msg and not os.path.exists(o2),
              'rc %d %s' % (rc, msg))
        for name, body, args in (('@rest twice', '/bin/sh\n@rest\n@rest\n', ()),
                                 ('--readahead without @lan', '@readahead\n/bin/sh\n', ('--readahead', '/x')),
                                 ('@lan before @readahead', '@lan\n/bin/sh\n@readahead\n', ('--readahead', '/x'))):
            p = os.path.join(t, 'bad')
            open(p, 'w').write(body)
            rc, msg = run(*(list(args) + [p, r1, o2]))
            check('a misused directive fails: %s' % name, rc == 1, 'rc %d %s' % (rc, msg))
        rc, msg = run(lst, r1)
        check('usage error: rc 2', rc == 2, 'rc %d' % rc)

        st = os.path.join(t, 'st')
        with open(st, 'w') as f:
            f.write('# kept\n/lib/libx.so.1.2\n/lib/liby.so.3\n@rest\n/etc/a\n')
        rc, msg = run('--stabilize', st, r1, o2)
        check('--stabilize: a versioned library becomes its stable link; no link = unchanged; the rest in place',
              rc == 0 and open(o2).read() == '# kept\n/lib/libx.so\n/lib/liby.so.3\n@rest\n/etc/a\n',
              open(o2).read() if os.path.exists(o2) else msg)
    finally:
        shutil.rmtree(t)
    print('erofs_order_resolve selftest: %d failed' % len(fails))
    return 1 if fails else 0


if __name__ == '__main__':
    if sys.argv[1:] == ['--selftest']:
        sys.exit(selftest())
    sys.exit(main(sys.argv[1:]))
