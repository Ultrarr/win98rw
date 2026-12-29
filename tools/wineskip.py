#!/usr/bin/env python3
"""Leaves parts of Wine's conformance tests out (tests/wine/skip.lst).

Each line of the list names a module, a test (a file of its tests folder)
and a function its START_TEST calls, then why it is left out:

    kernel32 locale test_FoldStringW  Windows 98 has no FoldStringW ...

The call in START_TEST becomes `if (0) f(...); else skip(...)`: the rest of
the test still runs, and the log says what was left out. Only parts that
fail on Windows 98 too belong in the list (docs/directx/winetest.md).

A test that gives up before its first check, because its set-up needs a
call Windows 98 fails, is let on by a line of edit.lst next to the skip
list: module, test and a text in the test's file, ` => `, what stands
there instead (each text must be there exactly once).

For tree builds, winese.py also adapts specific checks to observed
Windows 98 SE results (docs/directx/winetest.md).

    wineskip.py tree TREE SKIP.LST MODULE...  patch the tests of Wine's git
        tree in place, each file from its committed text, so that running it
        again changes nothing and an entry taken out of the list restores it
    wineskip.py copy SRC OUT MODULE SKIP.LST  write SRC to OUT with the
        skips of SRC's test; exit 1 when there are none (OUT not written)

SPDX-License-Identifier: GPL-2.0-or-later
"""
import os
import re
import subprocess
import sys

import winese


def read_list(path):
    skips = {}
    for n, line in enumerate(open(path, encoding='utf-8'), 1):
        line = line.split('#', 1)[0].strip()
        if not line:
            continue
        parts = line.split(None, 3)
        if len(parts) < 4:
            sys.exit(f'{path}:{n}: module, test, function and a reason expected')
        mod, test, func, why = parts
        skips.setdefault((mod, test), []).append((func, why))
    return skips


def read_edits(path):
    """edit.lst: {(module, test): [(old, new)]}"""
    edits = {}
    if not os.path.exists(path):
        return edits
    for n, line in enumerate(open(path, encoding='utf-8'), 1):
        line = line.strip()
        if not line or line.startswith('#'):
            continue
        parts = line.split(None, 2)
        if len(parts) < 3 or ' => ' not in parts[2]:
            sys.exit(f'{path}:{n}: module, test and "old => new" expected')
        old, new = parts[2].split(' => ', 1)
        edits.setdefault((parts[0], parts[1]), []).append((old.strip(), new.strip()))
    return edits


def edit(text, pairs, where):
    """the text with each old text, there exactly once, replaced"""
    for old, new in pairs:
        if text.count(old) != 1:
            sys.exit(f'{where}: "{old}" is there {text.count(old)} times, not once')
        text = text.replace(old, new)
    return text


def patch(text, test, funcs, where):
    """the text with the calls of funcs in START_TEST(test) left out"""
    m = re.search(r'^START_TEST\(\s*%s\s*\)\s*\n\{' % re.escape(test), text, re.M)
    if not m:
        sys.exit(f'{where}: no START_TEST({test})')
    # the body: up to the brace that closes it, at the start of a line
    end = text.index('\n}', m.end())
    body = text[m.end():end]
    for func, why in funcs:
        call = re.compile(r'^(\s*)(%s\s*\([^;]*\)\s*;)' % re.escape(func), re.M)
        why_c = why.replace('\\', '\\\\').replace('"', '\\"')
        body, n = call.subn(lambda c: f'{c.group(1)}if (0) {c.group(2)} else '
                            f'skip("{func} left out by win98rw: {why_c}\\n");', body)
        if not n:
            sys.exit(f'{where}: START_TEST({test}) does not call {func}')
    return text[:m.end()] + body + text[end:]


def tree(root, listpath, modules):
    skips = read_list(listpath)
    edits = read_edits(os.path.join(os.path.dirname(listpath), 'edit.lst'))
    for mod in modules:
        d = f'dlls/{mod}/tests'
        files = subprocess.run(['git', '-C', root, 'ls-files', d], check=True,
                               capture_output=True, text=True).stdout.split()
        for rel in files:
            if not rel.endswith('.c'):
                continue
            test = os.path.basename(rel)[:-2]
            want = subprocess.run(['git', '-C', root, 'show', f'HEAD:{rel}'], check=True,
                                  capture_output=True, text=True, errors='surrogateescape').stdout
            if (mod, test) in skips:
                want = patch(want, test, skips[(mod, test)], rel)
            if (mod, test) in edits:
                want = edit(want, edits[(mod, test)], rel)
            if (mod, test) in winese.checks:
                want = winese.checks[mod, test](want)
            path = os.path.join(root, rel)
            have = open(path, encoding='utf-8', errors='surrogateescape').read()
            if have != want:
                with open(path, 'w', encoding='utf-8', errors='surrogateescape') as f:
                    f.write(want)
    for (mod, test) in [*skips, *edits, *winese.checks]:
        if mod in modules and not os.path.exists(os.path.join(root, f'dlls/{mod}/tests/{test}.c')):
            sys.exit(f'{listpath}, edit.lst or winese.py: no test {mod} {test}')


def copy(src, out, mod, listpath):
    test = os.path.basename(src)[:-2]
    funcs = read_list(listpath).get((mod, test))
    if not funcs:
        return 1
    text = open(src, encoding='utf-8', errors='surrogateescape').read()
    with open(out, 'w', encoding='utf-8', errors='surrogateescape') as f:
        f.write(patch(text, test, funcs, src))
    return 0


if __name__ == '__main__':
    if len(sys.argv) >= 4 and sys.argv[1] == 'tree':
        tree(sys.argv[2], sys.argv[3], sys.argv[4:])
    elif len(sys.argv) == 6 and sys.argv[1] == 'copy':
        sys.exit(copy(*sys.argv[2:]))
    else:
        sys.exit(__doc__)
