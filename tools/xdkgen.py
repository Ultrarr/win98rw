#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Expands ReactOS's DDK header templates (sdk/include/xdk/*.template.h)
into headers, as ReactOS's own build does: lines starting with $include(f)
insert file f, $define(NAME) or $define(NAME=value) define a name,
$if(expression) ... $endif keep their lines when the expression of defined
names, !, && and || holds, and $$ starts a comment; $NAME in other lines
is replaced by its value. Usage: xdkgen.py template output (scripts/reactos.sh)."""
import re, sys, os
defs = {}
def ev(expr):
    s = expr.strip()
    s = re.sub(r'[A-Za-z_]\w*', lambda m: str(1 if m.group(0) in defs else 0), s)
    s = s.replace('&&', ' and ').replace('||', ' or ').replace('!', ' not ')
    return bool(eval(s))
def parse(path, out):
    lines = open(path, encoding='latin-1').read().split('\n')
    lvl = copy = 0
    for ln in lines:
        if not ln.startswith('$'):
            if copy == lvl:
                out.append(re.sub(r'\$([A-Za-z_]\w*)', lambda m: defs.get(m.group(1)) or m.group(0), ln))
            continue
        if ln.startswith('$endif'):
            if copy == lvl: copy -= 1
            lvl -= 1; continue
        if copy < lvl:
            if ln.startswith('$if'): lvl += 1
            continue
        if ln.startswith('$define'):
            m = re.match(r'\$define\s*\(\s*(\w+)\s*(?:=\s*(\w*))?\s*\)', ln)
            defs[m.group(1)] = m.group(2) or ''
        elif ln.startswith('$if'):
            lvl += 1
            e = ln[3:]; e = e[:e.rfind(')')+1]
            if ev(e): copy = lvl
        elif ln.startswith('$include'):
            f = re.match(r'\$include\s*\(([^)]*)\)', ln).group(1).strip()
            parse(os.path.join(os.path.dirname(path) or '.', f), out)
out = []
parse(sys.argv[1], out)
open(sys.argv[2], 'w', encoding='latin-1').write('\n'.join(out))
