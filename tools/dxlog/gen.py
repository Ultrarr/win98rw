#!/usr/bin/env python3
"""Generates the interface wrappers of the DirectX call logger (tools/dxlog,
docs/directx/dxlog.md) from MinGW's DirectX headers.

    gen.py [--count] OUT.c CC HEADER.h...

CC is the MinGW compiler, asked where its headers are.

For every interface the headers declare (DECLARE_INTERFACE_), it writes a
wrapper vtable whose methods log their arguments and result, call the real
object, unwrap the interface pointers the program passes in and wrap the
ones it gets back (out parameters of a known interface type, and void **
next to an IID, as QueryInterface has).

With --count the wrappers do not log. They pass the calls that show a
frame to the frame counter (tools/fpscount) after they were made.

SPDX-License-Identifier: GPL-2.0-or-later
"""
import re
import subprocess
import sys

count = sys.argv[1] == '--count'
if count:
    del sys.argv[1]
out_path, cc, names = sys.argv[1], sys.argv[2], sys.argv[3:]
deps = subprocess.run([cc, '-xc', '-E', '-M', '-'], input=''.join('#include <%s>\n' % n for n in ['windows.h'] + names),
                      capture_output=True, text=True, check=True).stdout.replace('\\\n', ' ').split()
headers = [next(d for d in deps if d.replace('\\', '/').lower().endswith('/' + n.lower())) for n in names]

ifaces = {}      # name -> [(ret, method, [(type, name)])]
order = []
ptr_alias = {}   # LPFOO -> IFoo, also IFoo* spelled as a type name
pp_alias = {}    # LPLPFOO -> IFoo

decl = re.compile(r'DECLARE_INTERFACE_\(\s*(\w+)\s*,\s*\w+\s*\)\s*\{(.*?)\};', re.S)
meth = re.compile(r'STDMETHOD(?:_\(\s*([\w ]+?)\s*,\s*(\w+)\s*\)|\(\s*(\w+)\s*\))\s*\((.*?)\)\s*PURE\s*;', re.S)

for h in headers:
    text = open(h, encoding='latin-1').read()
    text = re.sub(r'/\*.*?\*/', '', text, flags=re.S)
    for m in re.finditer(r'typedef\s+struct\s+(\w+)\s*\*\s*(\w+)\s*(?:,\s*\*\*\s*(\w+))?\s*;', text):
        ptr_alias[m.group(2)] = m.group(1)
        if m.group(3):
            pp_alias[m.group(3)] = m.group(1)
    for m in decl.finditer(text):
        name, body = m.group(1), m.group(2)
        if name in ifaces:
            continue
        methods = []
        for mm in meth.finditer(body):
            ret = mm.group(1) or 'HRESULT'
            mname = mm.group(2) or mm.group(3)
            args = mm.group(4).strip()
            args = re.sub(r'^THIS_?\s*', '', args).strip().strip(',').strip()
            params = []
            if args and args != 'void':
                for i, a in enumerate(a.strip() for a in args.split(',')):
                    a = re.sub(r'\s+', ' ', a)
                    am = re.match(r'(.*?)(\w+)$', a)
                    t, n = (am.group(1).strip(), am.group(2)) if am and am.group(1).strip() else (a, 'a%d' % i)
                    params.append((t, n))
            methods.append((ret, mname, params))
        ifaces[name] = methods
        order.append(name)


def norm(t):
    return re.sub(r'\b(const|CONST|struct)\b', '', t).replace(' ', '')


def iface_in(t):
    """the interface an argument of type t points to, if any"""
    t = norm(t)
    if t in ptr_alias and ptr_alias[t] in ifaces:
        return ptr_alias[t]
    if t.endswith('*') and t[:-1] in ifaces:
        return t[:-1]
    return None


def iface_out(t):
    """the interface an out parameter of type t returns, if any"""
    t = norm(t)
    if t in pp_alias and pp_alias[t] in ifaces:
        return pp_alias[t]
    if t.endswith('**') and t[:-2] in ifaces:
        return t[:-2]
    if t.endswith('*') and iface_in(t[:-1]):
        return iface_in(t[:-1])
    return None


def is_iid(t):
    return norm(t) in ('REFIID', 'REFGUID', 'REFCLSID', 'GUID*', 'LPGUID', 'LPCGUID', 'IID*', 'LPIID')


def is_voidpp(t):
    return norm(t) in ('void**', 'LPVOID*', 'PVOID*')


def fmt(t, n):
    """printf conversion and argument for logging parameter n of type t"""
    nt = norm(t)
    if is_iid(t):
        return '%s', 'log_guid(%s)' % n
    if nt in ('LPRECT', 'LPCRECT', 'RECT*', 'LPRECTL', 'D3DRECT*', 'LPD3DRECT'):
        return '%s', 'log_rect((const RECT *)%s)' % n
    if nt in ('LPDDSURFACEDESC', 'DDSURFACEDESC*'):
        return '%s', 'log_ddsd((const DDSURFACEDESC *)%s)' % n
    if nt in ('LPDDSURFACEDESC2', 'DDSURFACEDESC2*'):
        return '%s', 'log_ddsd2((const DDSURFACEDESC2 *)%s)' % n
    if nt in ('LPDDCOLORKEY', 'DDCOLORKEY*'):
        return '%s', 'log_ckey((const DDCOLORKEY *)%s)' % n
    if nt in ('LPDWORD', 'DWORD*'):
        return '%s', 'log_dword((const DWORD *)%s)' % n
    if nt in ('LPDDCAPS', 'DDCAPS*'):
        return '%s', 'log_ddcaps((const DDCAPS *)%s)' % n
    if nt in ('LPDDBLTFX', 'DDBLTFX*'):
        return '%s', 'log_bltfx((const DDBLTFX *)%s)' % n
    if nt in ('LPCDSBUFFERDESC', 'LPDSBUFFERDESC', 'DSBUFFERDESC*'):
        return '%s', 'log_dsbd((const DSBUFFERDESC *)%s)' % n
    if nt in ('D3DVALUE', 'float', 'FLOAT'):
        return '%g', '(double)%s' % n
    if nt in ('double', 'DOUBLE'):
        return '%g', n
    if nt in ('LPCSTR', 'LPSTR') :
        return '%s', 'log_str(%s)' % n
    if nt in ('D3DVECTOR', 'D3DMATRIX', 'D3DCOLORVALUE', 'D3DVIEWPORT', 'D3DLIGHT', 'DIPROPHEADER'):
        return '{%s}', '"..."'
    if '*' in nt or nt.startswith('LP') or nt.startswith('P') or nt in ('HWND', 'HANDLE', 'HDC', 'HINSTANCE', 'REFIID'):
        return '%p', '(const void *)%s' % n
    if nt in ('LONGLONG', 'ULONGLONG', 'LARGE_INTEGER'):
        return '{64}', '"..."'
    return '%lx', '(unsigned long)%s' % n


# the calls tools/fpscount/fpscount.c hears of, the names as in MinGW's headers
COUNTED = {
    ('IDirectDraw', 'SetCooperativeLevel'): 'count_level(dwFlags)',
    ('IDirectDraw', 'RestoreDisplayMode'): 'count_level(0)',
    ('IDirectDrawSurface', 'Flip'): 'count_flip(t)',
    ('IDirectDrawSurface', 'Blt'): 'count_blt(t, lpDestRect, lpDDSrcSurface != NULL)',
    ('IDirectDrawSurface', 'BltFast'): 'count_bltfast(t, dwX, dwY, lpDDSrcSurface, lpSrcRect)',
    ('IDirectDrawSurface', 'Lock'): 'count_lock(t, lpDestRect, dwFlags)',
    ('IDirectDrawSurface', 'Unlock'): 'count_unlock(t)',
    ('IDirectDrawSurface', 'ReleaseDC'): 'count_dc(t)',
}

o = []
w = o.append
w('/* Generated by tools/dxlog/gen.py from MinGW\'s DirectX headers. */')
w('#define INITGUID         /* the IIDs, also those MinGW\'s libdxguid lacks */')
w('#include "dxlog.h"')
if count:
    w('#include "../fpscount/fpscount.h"')
w('')
for name in order:
    w('static const void *const vt_%s[];' % name)
w('')
w('const struct iface dxlog_ifaces[] = {')
for name in order:
    w('    { "%s", &IID_%s, vt_%s },' % (name, name, name))
w('    { 0, 0, 0 }')
w('};')
w('')
for name in order:
    idx = order.index(name)
    for ret, mname, params in ifaces[name]:
        decl_args = ''.join(', %s %s' % (t, n) for t, n in params)
        call_args = []
        pre = []
        post = []
        iid_param = next((n for t, n in params if is_iid(t)), None)
        for t, n in params:
            if iface_in(t):
                call_args.append('(%s)dxlog_unwrap(%s)' % (t, n))
            else:
                call_args.append(n)
            io = iface_out(t)
            if io:
                post.append('if (SUCCEEDED(r) && %s && *%s) *(void **)%s = dxlog_wrap(&dxlog_ifaces[%d], *(void **)%s);'
                            % (n, n, n, order.index(io), n))
            elif is_voidpp(t) and iid_param:
                post.append('if (SUCCEEDED(r) && %s && *%s) *%s = dxlog_wrap_iid(%s, *%s);'
                            % (n, n, n, iid_param, n))
        # an out interface pointer is logged as what the program got
        def show(t, n):
            if iface_out(t) or (is_voidpp(t) and iid_param):
                return '*%s=%%p' % n, '(%s ? *(void **)%s : NULL)' % (n, n)
            c, v = fmt(t, n)
            return '%s=%s' % (n, c), v
        convs = [show(t, n)[0] for t, n in params]
        vals = [show(t, n)[1] for t, n in params]
        rtype = 'ULONG' if ret.strip() == 'ULONG' else ret.strip()
        w('static %s WINAPI w_%s_%s(struct wrap *t%s)' % (rtype, name, mname, decl_args))
        w('{')
        if mname == 'Release':
            w('    ULONG r = dxlog_release(t);')
        else:
            w('    %s r = ((%s (WINAPI *)(void *%s))((void *const *)*(void **)t->real)[%d])(t->real%s);'
              % (rtype, rtype, ''.join(', ' + tt for tt, _ in params), ifaces[name].index((ret, mname, params)),
                 ''.join(', ' + a for a in call_args)))
        for p in post:
            w('    ' + p)
        fmtstr = ', '.join(convs)
        if count:
            hook = COUNTED.get((re.sub(r'\d$', '', name), mname))
            if hook:
                w('    if (SUCCEEDED(r)) %s;' % hook)
        elif rtype in ('HRESULT',):
            w('    dxlog_call(t, "%s::%s(%s) = %%s"%s, dxlog_hr(r));' % (name, mname, fmtstr, ''.join(', ' + v for v in vals)))
        else:
            w('    dxlog_call(t, "%s::%s(%s) = %%lu"%s, (unsigned long)r);' % (name, mname, fmtstr, ''.join(', ' + v for v in vals)))
        w('    return r;')
        w('}')
    w('static const void *const vt_%s[] = {' % name)
    for ret, mname, params in ifaces[name]:
        w('    w_%s_%s,' % (name, mname))
    w('};')
    w('')
open(out_path, 'w').write('\n'.join(o) + '\n')
print('%s: %d interfaces, %d methods' % (out_path, len(order), sum(len(v) for v in ifaces.values())))
