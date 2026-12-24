#!/usr/bin/env python3
# Static compatibility survey of a Windows 95/98 driver pack against
# win98rw (docs/DRIVERPACK.md, "Compatibility survey"): for every driver
# binary of the pack, what it needs from the system and whether win98rw
# has it, without running anything.
#
#   drvsurvey.py PACK [--ddk DIR] [--names DIR] [--label TEXT]
#                [--json OUT] [--md OUT]
#
# --ddk DIR    DDK .INC files (device ids and service names for the
#              report; e.g. the ddk/ of github.com/jhrobotics/vmdisp9x)
# --names DIR  Wine's dlls/ (or just its *.exe16/*.dll16 .spec files):
#              names for 16-bit ordinals in the report
#
# PACK is a driver pack tree (C:\DRIVERS as driverpack.sh makes it, or the
# driver libraries themselves). Run from the win98rw tree after the
# Win32 DLLs, W16HOST.DLL, NTOSKRNL.EXE and HAL.DLL are built (make), and
# scripts/reactos.sh for the PortCls/KS/DRMK export lists.
#
# What is read, per file kind (compressed SZDD files are expanded first):
#   LE (VxD)      the import side of a VxD: its dynamic links, the
#                 "INT 20h; dd device<<16|service" pairs the VxD loader
#                 patches, and its own device id from its DDB; compared
#                 with the services win98rw's kernel registers
#                 (kernel/*.c) and the devices the pack itself provides
#   NE (16-bit)   the module reference table and the imported ordinals and
#                 names in the segments' relocation records; compared
#                 with W16HOST's built-in modules (w16/*.c)
#   PE            the import directory; for native (kernel-mode, WDM)
#                 files against NTOSKRNL/HAL and the ReactOS PortCls,
#                 KS and DRMK, for Win32 files against our DLLs
#   INF           the directives of every install section, against those
#                 DRVINST handles
# Only interface data is read: import tables, relocation records and the
# 6-byte dynamic-link sequences. Files whose version information names
# Microsoft as the company are not examined at all (docs/CLEANROOM.md).
#
# --ddk names the services: a directory with the Windows 95 DDK's .INC
# files (Begin_Service_Table lists; the public mirror
# github.com/JackTrapper/WindowsInclude). Without it services are numbers.
import argparse, collections, json, os, re, struct, sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD = os.path.join(ROOT, 'build')

# ------------------------------------------------------------ helpers

def szdd(data):
    if data[:8] != b'SZDD\x88\xf0\x27\x33' or len(data) < 14:
        return data
    size = struct.unpack_from('<I', data, 10)[0]
    win = bytearray(b' ' * 4096)
    pos, i, out = 4096 - 16, 14, bytearray()
    while len(out) < size and i < len(data):
        flags = data[i]; i += 1
        for b in range(8):
            if len(out) >= size or i >= len(data):
                break
            if flags >> b & 1:
                c = data[i]; i += 1
                out.append(c); win[pos] = c; pos = (pos + 1) & 4095
            else:
                if i + 1 >= len(data):
                    break
                src = data[i] | (data[i + 1] & 0xF0) << 4
                n = (data[i + 1] & 0x0F) + 3
                i += 2
                for k in range(n):
                    c = win[(src + k) & 4095]
                    out.append(c); win[pos] = c; pos = (pos + 1) & 4095
    return bytes(out[:size])

def u16(d, o): return struct.unpack_from('<H', d, o)[0]
def u32(d, o): return struct.unpack_from('<I', d, o)[0]

def company(data):
    """CompanyName of the version information (ASCII for NE/LE, UTF-16 for PE)."""
    for key, enc in ((b'CompanyName\x00', 'latin-1'), ('CompanyName\x00'.encode('utf-16-le'), 'utf-16-le')):
        k = data.find(key)
        if k < 0:
            continue
        p = k + len(key)
        step = 2 if enc == 'utf-16-le' else 1
        while p < len(data) and data[p] == 0:      # padding to the value
            p += 1
        if step == 2 and p % 2 != k % 2:
            p -= 1
        end = data.find(b'\x00\x00\x00' if step == 2 else b'\x00', p)
        try:
            return data[p:end + (1 if step == 2 else 0)].decode(enc, 'replace')
        except Exception:
            return ''
    return ''

# ------------------------------------------------------------ what we have

class SurveyError(Exception):
    """The kernel sources could not be read as the survey expects."""

NUM = r'(?:0[xX][0-9A-Fa-f]+|\d+)[uUlL]*'
ARG = r'(' + NUM + r'|[A-Za-z_]\w*)'     # a service number: literal or name
MACRO = re.compile(r'[A-Z_][A-Z0-9_]*')

def strip_comments(t, strings=True):
    """C text with comments (and, with strings, the insides of string and
    character literals) blanked out, so that neither looks like a
    registration; line numbers are kept."""
    def blank(m):
        s = m.group(0)
        if s[0] in '"\'':
            if not strings:
                return s
            return s[0] + re.sub(r'[^\n]', ' ', s[1:-1]) + s[-1]
        return re.sub(r'[^\n]', ' ', s)
    return re.sub(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|/\*.*?\*/|//[^\n]*', blank, t, flags=re.S)

def c_defines(path, seen=None):
    """{name: (value text, file:line)} of the object-like #defines of a C
    file and of the "..." headers it includes, the file's own last."""
    seen = set() if seen is None else seen
    path = os.path.normpath(path)
    if path in seen or not os.path.exists(path):
        return {}
    seen.add(path)
    with open(path, encoding='latin-1') as fh:
        t = strip_comments(fh.read(), strings=False)
    defs = {}
    for m in re.finditer(r'^\s*#\s*include\s+"([^"]+)"', t, re.M):
        defs.update(c_defines(os.path.join(os.path.dirname(path), m.group(1)), seen))
    for m in re.finditer(r'^[ \t]*#[ \t]*define[ \t]+(\w+)[ \t]+([^\n]*?)[ \t]*$', t, re.M):
        defs[m.group(1)] = (m.group(2), '%s:%d' % (os.path.basename(path), t.count('\n', 0, m.start()) + 1))
    return defs

def service_number(arg, defs, where, errors):
    """The number a registration's first argument names, or None when it
    is no constant (a run-time index such as svc_tab[n] in a loop). A
    macro name that is not defined, or not as a number, is an error."""
    chain = []
    while True:
        arg = arg.strip()
        while arg.startswith('(') and arg.endswith(')'):
            arg = arg[1:-1].strip()
        if re.fullmatch(NUM, arg):
            literal = arg.rstrip('uUlL')
            # C octal literals have a leading zero, without Python's 'o'.
            base = 8 if len(literal) > 1 and literal[0] == '0' and literal[1].isdigit() else 0
            try:
                return int(literal, base)
            except ValueError:
                errors.append(f'{where}: invalid service number {arg}')
                return None
        if not chain and not MACRO.fullmatch(arg):
            return None
        if not MACRO.fullmatch(arg) or arg in chain:
            errors.append('%s: %s is not a service number' % (where, ' -> '.join(chain + [arg])))
            return None
        if arg not in defs:
            errors.append('%s: unknown service name %s' % (where, ' -> '.join(chain + [arg])))
            return None
        chain.append(arg)
        arg = defs[arg][0]

def our_vxd_services(root=None):
    """{device id: set(service numbers)} the kernel registers. Service
    numbers may be written as literals or as #define names (the file's
    own or those of headers it includes, common/vendor/*.h among them);
    names are resolved only where a service is registered. Raises
    SurveyError when a registration names a number that cannot be
    resolved."""
    root = root or ROOT
    have = collections.defaultdict(set)
    errors = []
    kdir = os.path.join(root, 'kernel')

    def source(f):
        path = os.path.join(kdir, f)
        with open(path, encoding='latin-1') as fh:
            return strip_comments(fh.read()), c_defines(path)

    def location(match, group=0):
        line = match.string.count('\n', 0, match.start(group)) + 1
        return f'{f}:{line}'

    def add(dev, match, group=1):
        if 'unimpl' in match.group(group + 1):
            return
        n = service_number(match.group(group), defs, location(match, group), errors)
        if n is not None:
            have[dev].add(n)

    # Match in the complete source, even inside an array or after a
    # macro definition, so every diagnostic uses the file's line numbers.
    entry = re.compile(r'\{\s*' + ARG + r'\s*,\s*(\w+)\s*\}')

    def add_array(dev, name, use, prefix):
        pattern = re.compile(prefix + re.escape(name) + r'\s*\[\s*\]\s*=\s*\{(.*?)\};', re.S)
        arrays = list(pattern.finditer(t, 0, use.start()))
        if not arrays:
            errors.append(f'{location(use)}: array {name} not found')
            return
        for item in entry.finditer(t, *arrays[-1].span(1)):
            add(dev, item)

    # The built-in VxDs: every "struct ddb X = { .req_device = N }" whose
    # table a vmm_builtin(&X, TAB, n, ARRAY, ns) or VMM_BUILTIN(&X, TAB,
    # ARRAY) call fills. A service is
    # there when ARRAY (the builtin_svc array defined last before the
    # call) lists it, or when the file stores a handler into TAB[N]
    # directly, through a function-like macro whose body does (TAB_FN,
    # C(n, f)), or from a { N, fn } array in a loop (TAB[A[i].n] = ...).
    # Handlers named *unimpl* are the kernel's "not implemented" thunks.
    vmm = {'vmm.c', 'vmmpage.c', 'vmmev.c', 'vmmfault.c', 'vmmv86.c', 'vmmsched.c', 'config.c'}
    sources = {name for name in os.listdir(kdir) if name.endswith('.c')}
    for f in sorted(sources | vmm):
        t, defs = source(f)
        if f in vmm:
            for m in re.finditer(r'\bc?reg\s*\(\s*' + ARG + r'\s*,\s*(\w+)', t):
                add(1, m)
            for m in re.finditer(r'\bsvc_tab\s*\[\s*' + ARG + r'\s*\]\s*=(?!=)\s*([^;]+);', t):
                add(1, m)

        ddbs = {}
        for m in re.finditer(r'\bstruct\s+ddb\s+(\w+)\s*=\s*\{([^;]*?)\};', t, re.S):
            r = re.compile(r'\.req_device\s*=\s*' + ARG).search(t, *m.span(2))
            if r:
                ddbs[m.group(1)] = r
        tabs = {}
        for m in re.finditer(r'\b(?:vmm_builtin\s*\(\s*&(\w+)\s*,\s*(\w+)\s*,[^,]+,\s*(\w+)\s*,|'
                             r'VMM_BUILTIN\s*\(\s*&(\w+)\s*,\s*(\w+)\s*,\s*(\w+)\s*\))', t):
            ddb, tab, array = m.group(1, 2, 3) if m.group(1) else m.group(4, 5, 6)
            if ddb not in ddbs:
                continue
            dm = ddbs[ddb]
            dev = service_number(dm.group(1), defs, location(dm, 1), errors)
            if dev is None or dev == 1:
                continue                # VMM: reg/creg/svc_tab above
            tabs[tab] = dev
            add_array(dev, array, m, r'\bbuiltin_svc\s+')
        if not tabs:
            continue
        tabre = '|'.join(map(re.escape, tabs))
        # TAB[N] = handler;
        for m in re.finditer(r'(?<![\w.>])(' + tabre + r')\s*\[\s*' + ARG + r'\s*\]\s*=(?!=)\s*([^;]+);', t):
            add(tabs[m.group(1)], m, 2)
        # TAB_FN(TAB, N, fn) and #define M(n, f) TAB[n] = ...
        for m in re.finditer(r'\bTAB_FN\s*\(\s*(' + tabre + r')\s*,\s*' + ARG + r'\s*,\s*(\w+)', t):
            add(tabs[m.group(1)], m, 2)
        for d in re.finditer(r'^[ \t]*#[ \t]*define[ \t]+(\w+)\((\w+)\s*,\s*(\w+)\)\s*\(?\s*(' +
                             tabre + r')\s*\[\s*\2\s*\]\s*=', t, re.M):
            if d.group(1) == 'TAB_FN':
                continue
            call = re.compile(r'\b' + re.escape(d.group(1)) + r'\s*\(\s*' + ARG + r'\s*,\s*(\w+)')
            for m in call.finditer(t, d.end()):
                add(tabs[d.group(4)], m)
        # TAB[A[i].n] = A[i].fn; over "{ N, fn }" entries of A
        for m in re.finditer(r'(?<![\w.>])(' + tabre + r')\s*\[\s*(\w+)\[\s*\w+\s*\]\.\w+\s*\]\s*=(?!=)', t):
            add_array(tabs[m.group(1)], m.group(2), m, r'\b')
    # NTKERN.VXD's service table (ntkern/vxd/ddb.asm), which the kernel
    # loads for a VxD that links to it
    with open(os.path.join(root, 'ntkern', 'vxd', 'ddb.asm')) as fh:
        t = fh.read()
    tab = re.search(r'^services:\n(.*?)^NSERVICES', t, re.M | re.S)
    if tab:
        for i, _ in enumerate(re.findall(r'^\s+dd\s+\w+', tab.group(1), re.M)):
            have[0x4B].add(i)
    if errors:
        raise SurveyError('\n'.join(errors))
    return have

def our_vmm_names():
    t = open(os.path.join(ROOT, 'kernel', 'vmmsvc.h')).read()
    return re.findall(r'"([^"]*)"', t)

def ddk_names(ddk):
    """({device id: name}, {device id: [service names]}) from DDK .INC files."""
    ids, svcs = {}, {}
    if not ddk:
        return ids, svcs
    for f in sorted(os.listdir(ddk)):
        if not f.lower().endswith('.inc'):
            continue
        t = open(os.path.join(ddk, f), encoding='latin-1').read()
        for m in re.finditer(r'^\s*(\w+?)_DEVICE_ID\s+EQU\s+0*([0-9A-Fa-f]+)H\b', t, re.M | re.I):
            ids.setdefault(int(m.group(2), 16), m.group(1).upper())
        for m in re.finditer(r'^Begin_Service_Table\s+(\w+)(.*?)^End_Service_Table', t, re.M | re.S):
            dev = m.group(1)
            names = re.findall(r'^\s*' + re.escape(dev) + r'_Service\s+(\w+)', m.group(2), re.M | re.I)
            if not names:
                names = re.findall(r'^\s*\w+_Service\s+(\w+)', m.group(2), re.M)
            svcs[dev.upper()] = names
    byid = {}
    for i, n in ids.items():
        if n in svcs:
            byid[i] = svcs[n]
    return ids, byid

def pe_exports(path):
    d = open(path, 'rb').read()
    pe = u32(d, 0x3C)
    nsec, opt = u16(d, pe + 6), u16(d, pe + 20)
    secs = []
    for i in range(nsec):
        o = pe + 24 + opt + 40 * i
        secs.append((u32(d, o + 12), u32(d, o + 8), u32(d, o + 20)))
    def off(rva):
        for va, vs, raw in secs:
            if va <= rva < va + max(vs, 1):
                return raw + rva - va
        return None
    magic = u16(d, pe + 24)
    dd = pe + 24 + (96 if magic == 0x10B else 112)
    erva = u32(d, dd)
    names, ords = set(), set()
    if not erva:
        return names, ords
    e = off(erva)
    base, nfun, nnam = u32(d, e + 16), u32(d, e + 20), u32(d, e + 24)
    fa, na, oa = off(u32(d, e + 28)), off(u32(d, e + 32)), off(u32(d, e + 36))
    for i in range(nfun):
        if u32(d, fa + 4 * i):
            ords.add(base + i)
    for i in range(nnam):
        p = off(u32(d, na + 4 * i))
        names.add(d[p:d.index(b'\0', p)].decode('latin-1'))
    return names, ords

def spec_exports(path):
    names = set()
    for line in open(path):
        line = line.split('#')[0].strip()
        m = re.match(r'(@|\d+)\s+\w+\s+(?:-[\w=]+\s+)*([\w@?$]+)', line)
        if m:
            names.add(m.group(2))
    return names

def our_dlls():
    """{UPPER module: (names, ordinals)} for Win32 and kernel-mode imports."""
    mods = {}
    for f in os.listdir(BUILD):
        if f.upper().endswith(('.DLL', '.DRV', '.EXE')) and not f.upper().endswith('TEST.EXE'):
            p = os.path.join(BUILD, f)
            try:
                if open(p, 'rb').read(2) == b'MZ' and open(p, 'rb').read(0x40)[0x3C:0x40]:
                    mods[f.upper()] = pe_exports(p)
            except Exception:
                pass
    ros = os.path.join(BUILD, 'reactos-src')
    for name, rel in (('PORTCLS.SYS', 'drivers/wdm/audio/backpln/portcls/portcls.spec'),
                      ('KS.SYS', 'drivers/ksfilter/ks/ks.spec'),
                      ('DRMK.SYS', 'drivers/wdm/audio/drm/drmk/drmk.spec')):
        p = os.path.join(ros, rel)
        if os.path.exists(p):
            mods[name] = (spec_exports(p), set())
    return mods

# Microsoft's Visual C++ runtime: not ours, it comes from the installers
# `make system VCREDIST=1` puts on the system disk (docs/VCREDIST.md).
# Imports from these count as there, and the report lists who needs them.
VC_RUNTIME = {'MFC42.DLL', 'MSVCP60.DLL', 'MSVCIRT.DLL', 'ATL.DLL', 'OLEPRO32.DLL',
              'MSVCR80.DLL', 'MSVCP80.DLL', 'MSVCM80.DLL', 'MFC80.DLL', 'ATL80.DLL'}

W16_DECLARED, W16_UNIMPL = {}, {}

def our_w16():
    """{module: {ordinal: (name, stub)}} of W16HOST's built-in modules."""
    mods = {}
    for f in os.listdir(os.path.join(ROOT, 'w16')):
        if not f.endswith('.c'):
            continue
        t = open(os.path.join(ROOT, 'w16', f)).read()
        arrays = {}
        for m in re.finditer(r'static const struct w16entry (\w+)\[\]\s*=\s*\{(.*?)\n\};', t, re.S):
            ents = {}
            for e in re.finditer(r'(?:\{|\bE\()\s*(\d+)\s*,\s*\d+\s*,\s*"([^"]*)"\s*,\s*(\w+)', m.group(2)):
                if e.group(3) == 'unimpl':
                    W16_DECLARED[int(e.group(1))] = e.group(2)
                    continue          # declared but not implemented: missing
                ents[int(e.group(1))] = (e.group(2), e.group(3) in ('ret_zero', 'ret_one'))
            arrays[m.group(1)] = ents
        for m in re.finditer(r'const struct w16builtin \w+\s*=\s*BUILTIN\(\s*"(\w+)"\s*,\s*(\w+)', t):
            mods[m.group(1).upper()] = arrays.get(m.group(2), {})
            if W16_DECLARED:
                W16_UNIMPL.setdefault(m.group(1).upper(), {}).update(W16_DECLARED)
        W16_DECLARED.clear()
    return mods

def spec_names(d):
    """{MODULE: {ordinal: name}} from Wine .spec files (names only)."""
    out = {}
    if not d:
        return out
    mods = {'krnl386.exe16': 'KERNEL', 'user.exe16': 'USER', 'gdi.exe16': 'GDI',
            'mmsystem.dll16': 'MMSYSTEM', 'setupx.dll16': 'SETUPX'}
    for dp, _, fn in os.walk(d):
        for f in fn:
            mod = mods.get(f[:-5]) if f.endswith('.spec') else None
            if not mod:
                continue
            for line in open(os.path.join(dp, f), encoding='latin-1'):
                m = re.match(r'\s*(\d+)\s+\w+\s+(?:-\S+\s+)*([A-Za-z_]\w*)', line)
                if m:
                    out.setdefault(mod, {})[int(m.group(1))] = m.group(2)
    return out

# ------------------------------------------------------------ the pack's files

def le_info(d, lx):
    """(own device id or None, {(dev, svc)}) of a VxD."""
    nobj, objtab = u32(d, lx + 0x44), u32(d, lx + 0x40) + lx
    pagemap, datapages = u32(d, lx + 0x48) + lx, u32(d, lx + 0x80)
    psize, lastp = u32(d, lx + 0x28), u32(d, lx + 0x2C)
    npages = u32(d, lx + 0x14)
    links = set()
    objs = []
    for i in range(nobj):
        o = objtab + 24 * i
        vsize, base, flags, pidx, pcnt = u32(d, o), u32(d, o + 4), u32(d, o + 8), u32(d, o + 12), u32(d, o + 16)
        data = bytearray()
        for p in range(pidx, pidx + pcnt):
            # the page map entry's page number; pages are stored in order
            ent = d[pagemap + 4 * (p - 1): pagemap + 4 * p]
            num = (ent[0] << 16 | ent[1] << 8 | ent[2]) if len(ent) == 4 else p
            start = datapages + (num - 1) * psize
            size = lastp if num == npages else psize
            data += d[start:start + size]
        objs.append(bytes(data))
        for m in re.finditer(rb'\xcd\x20', data):
            k = m.start()
            if k + 6 <= len(data):
                v = u32(data, k + 2)
                dev, svc = v >> 16, v & 0x7FFF
                if 0 < dev < 0x8000 and svc < 0x400:
                    links.add((dev, svc))
    own = None
    try:     # the DDB: the first entry of the entry table, a 32-bit entry
        et = u32(d, lx + 0x5C) + lx
        cnt, typ = d[et], d[et + 1]
        if cnt and typ == 3:
            obj = u16(d, et + 2)
            ofs = u32(d, et + 5)
            own = u16(objs[obj - 1], ofs + 6)
    except Exception:
        pass
    return own, links

def ne_imports(d, ne):
    """{(module, ordinal or name)} a 16-bit module imports."""
    modref, impnames = u16(d, ne + 0x28) + ne, u16(d, ne + 0x2A) + ne
    nmod = u16(d, ne + 0x1E)
    mods = []
    for i in range(nmod):
        p = impnames + u16(d, modref + 2 * i)
        mods.append(d[p + 1:p + 1 + d[p]].decode('latin-1').upper())
    segtab, nseg, shift = u16(d, ne + 0x22) + ne, u16(d, ne + 0x1C), u16(d, ne + 0x32) or 9
    imps = set()
    for s in range(nseg):
        o = segtab + 8 * s
        sec, length, flags = u16(d, o), u16(d, o + 2), u16(d, o + 4)
        if not sec or not flags & 0x100:
            continue
        r = (sec << shift) + (length or 0x10000)
        if r + 2 > len(d):
            continue
        n = u16(d, r)
        for k in range(n):
            e = r + 2 + 8 * k
            if e + 8 > len(d):
                break
            kind = d[e + 1] & 3
            if kind == 1:
                imps.add((mods[u16(d, e + 4) - 1] if 0 < u16(d, e + 4) <= nmod else '?', u16(d, e + 6)))
            elif kind == 2:
                p = impnames + u16(d, e + 6)
                imps.add((mods[u16(d, e + 4) - 1] if 0 < u16(d, e + 4) <= nmod else '?', d[p + 1:p + 1 + d[p]].decode('latin-1')))
    return mods, imps

def pe_imports(d, pe):
    nsec, opt = u16(d, pe + 6), u16(d, pe + 20)
    secs = [(u32(d, pe + 24 + opt + 40 * i + 12), u32(d, pe + 24 + opt + 40 * i + 8),
             u32(d, pe + 24 + opt + 40 * i + 20)) for i in range(nsec)]
    def off(rva):
        for va, vs, raw in secs:
            if va <= rva < va + max(vs, 1):
                return raw + rva - va
        return None
    magic = u16(d, pe + 24)
    subsys = u16(d, pe + 24 + 68)
    dd = pe + 24 + (96 if magic == 0x10B else 112)
    irva = u32(d, dd + 8)
    imps = set()
    mods = []
    if irva and off(irva) is not None:
        i = off(irva)
        while i + 20 <= len(d) and any(d[i:i + 20]):
            name = d[off(u32(d, i + 12)):].split(b'\0', 1)[0].decode('latin-1').upper()
            mods.append(name)
            t = u32(d, i) or u32(d, i + 16)
            p = off(t) if t else None
            while p is not None and p + 4 <= len(d) and u32(d, p):
                v = u32(d, p)
                if v & 0x80000000:
                    imps.add((name, v & 0xFFFF))
                else:
                    q = off(v)
                    if q is not None:
                        imps.add((name, d[q + 2:].split(b'\0', 1)[0].decode('latin-1')))
                p += 4
            i += 20
    return subsys, mods, imps

def classify(data):
    if data[:2] != b'MZ' or len(data) < 0x40:
        return None, 0
    o = u32(data, 0x3C)
    if o + 4 > len(data):
        return None, 0
    sig = data[o:o + 2]
    if sig in (b'LE', b'LX'):
        return 'LE', o
    if sig == b'NE':
        return 'NE', o
    if data[o:o + 4] == b'PE\0\0':
        return 'PE', o
    return None, 0

# ------------------------------------------------------------ INF directives

DRVINST_DIRECTIVES = {'COPYFILES', 'DELFILES', 'RENFILES', 'UPDATEINIS', 'ADDREG', 'DELREG',
                      'INCLUDE', 'NEEDS', 'ALSOINSTALL', 'UPDATEINIFIELDS', 'UPDATEAUTOBAT',
                      'UPDATECFGSYS', '[HW section]', 'REBOOT', 'RESTART',
                      # at removal, DRVINST /R
                      'UNINSTALLFILES', 'CLEANFILES', 'UNINSTALLREG', 'CLEANREG',
                      'UNINSTALLUPDATEINIS'}
# LogConfig and DriverVer need no action; AddService (.Services), BusType,
# Characteristics and DeviceID are Windows NT's and Windows 98 ignores them
IGNORED_OK = {'LOGCONFIG', 'DRIVERVER', '[SERVICES section]', 'BUSTYPE', 'CHARACTERISTICS', 'DEVICEID'}

def inf_copied(path):
    """Names of the files a Windows 95/98 INF copies (all CopyFiles lists)."""
    try:
        text = szdd(open(path, 'rb').read()).decode('latin-1')
    except Exception:
        return set()
    sects, cur = {}, None
    for raw in text.splitlines():
        line = raw.split(';')[0].strip()
        m = re.match(r'\[(.+)\]', line)
        if m:
            cur = m.group(1).strip().lower()
            sects.setdefault(cur, [])
        elif cur is not None and line:
            sects[cur].append(line)
    if any('$windows nt$' in l.lower() for l in sects.get('version', [])):
        return set()
    names = set()
    for lines in sects.values():
        for l in lines:
            if '=' in l and l.split('=', 1)[0].strip().lower() == 'copyfiles':
                for sec in l.split('=', 1)[1].split(','):
                    sec = sec.strip()
                    if sec.startswith('@'):
                        names.add(sec[1:].upper())
                    for fl in sects.get(sec.lower(), []):
                        parts = [x.strip() for x in fl.split(',')]
                        names.update(x.upper() for x in parts[:2] if x and '.' in x)
    return names

def inf_directives(path):
    """{directive: count} of the install sections the models name."""
    try:
        text = szdd(open(path, 'rb').read()).decode('latin-1')
    except Exception:
        return {}
    sects = collections.OrderedDict()
    cur = None
    for raw in text.splitlines():
        line = raw.split(';')[0].strip()
        m = re.match(r'\[(.+)\]', line)
        if m:
            cur = m.group(1).strip().lower()
            sects.setdefault(cur, [])
        elif cur is not None and line:
            sects[cur].append(line)
    if 'version' in sects and any('$windows nt$' in l.lower() for l in sects['version']):
        return {}
    installs = set()
    for l in sects.get('manufacturer', []):
        v = l.split('=', 1)[-1].split(',')[0].strip().strip('"').lower()
        for ml in sects.get(v, []):
            if '=' in ml:
                installs.add(ml.split('=', 1)[1].split(',')[0].strip().lower())
    out = collections.Counter()
    for s in installs:
        for extra in ('', '.hw', '.services', '.ntservices'):
            if s + extra in sects:
                if extra:
                    out['[' + extra[1:].upper() + ' section]'] += 1
                for l in sects[s + extra] if not extra else []:
                    if '=' in l:
                        out[l.split('=', 1)[0].strip().upper()] += 1
    return out

# ------------------------------------------------------------ survey

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('pack')
    ap.add_argument('--ddk')
    ap.add_argument('--json')
    ap.add_argument('--md')
    ap.add_argument('--label', help='what the pack is, for the report header')
    ap.add_argument('--names', help='directory with Wine .spec files of the 16-bit modules, for ordinal names')
    a = ap.parse_args()

    try:
        vxd_have = our_vxd_services()
    except SurveyError as e:
        sys.exit('drvsurvey: kernel service registrations:\n%s' % e)
    vmm_names = our_vmm_names()
    dev_names, svc_names = ddk_names(a.ddk)
    dlls = our_dlls()
    w16 = our_w16()

    # ids the DDK headers do not list, as the Windows 98 DirectX DDK has them
    extra_ids = {0x4A: 'DDRAW (DirectDraw VxD)', 0x4B: 'NTKERN', 0x357E: 'DSOUND (DirectSound VxD)'}
    def dev_label(dev):
        return '%s %04Xh' % (dev_names.get(dev) or extra_ids.get(dev, 'unknown'), dev)

    def svc_label(dev, svc):
        dn = dev_names.get(dev) or extra_ids.get(dev, '%04Xh' % dev).split(' ')[0]
        if dev == 1 and svc < len(vmm_names):
            return 'VMM.' + vmm_names[svc]
        names = svc_names.get(dev)
        if names and svc < len(names):
            return '%s.%s' % (dn, names[svc])
        return '%s.%X' % (dn, svc)

    # every file once, by driver folder (the first level below a pack)
    folders = collections.OrderedDict()
    for dp, dn, fn in os.walk(a.pack):
        dn[:] = sorted(x for x in dn if not x.startswith('.'))
        for f in sorted(fn):
            rel = os.path.relpath(os.path.join(dp, f), a.pack)
            parts = rel.split(os.sep)
            key = os.sep.join(parts[:2]) if len(parts) > 2 and parts[0].upper() in ('BASE', 'EXTRA', 'LOCAL') else parts[0]
            if len(parts) > 2 and parts[0].lower() in ('base', 'extra'):
                key = os.sep.join(parts[:2])
            folders.setdefault(key, []).append(os.path.join(dp, f))

    files = []
    pack_vxd_ids = set()
    pack_modules = collections.defaultdict(set)   # folder -> module names it brings
    copied = collections.defaultdict(set)         # folder -> files its Windows 98 INFs copy
    for folder, paths in folders.items():
        for p in paths:
            raw = open(p, 'rb').read()
            data = szdd(raw)
            kind, o = classify(data)
            name = os.path.basename(p).upper()
            if name.endswith('_'):
                lc = chr(raw[9]).upper() if raw[:4] == b'SZDD' and raw[9] else ''
                if lc:
                    name = name[:-1] + lc
            if kind:
                pack_modules[folder].add(os.path.splitext(name)[0])
                pack_modules[folder].add(name)
            if name.endswith('.INF'):
                files.append({'folder': folder, 'file': name, 'kind': 'INF', 'directives': inf_directives(p)})
                copied[folder] |= inf_copied(p)
                continue
            if not kind:
                continue
            ent = {'folder': folder, 'file': name, 'kind': kind}
            co = company(data)
            if 'microsoft' in co.lower():
                ent['kind'] = 'skipped'
                ent['why'] = 'Microsoft file (%s), not examined' % co.strip()
                files.append(ent)
                continue
            try:
                if kind == 'LE':
                    own, links = le_info(data, o)
                    ent['own'] = own
                    ent['links'] = sorted(links)
                    if own and own != 0 and own != 0xFFFF:  # UNDEFINED_DEVICE_ID
                        pack_vxd_ids.add(own)
                elif kind == 'NE':
                    mods, imps = ne_imports(data, o)
                    ent['modules'] = mods
                    ent['imports'] = sorted(imps, key=str)
                else:
                    subsys, mods, imps = pe_imports(data, o)
                    ent['kind'] = 'SYS' if subsys == 1 else 'PE'
                    ent['modules'] = mods
                    ent['imports'] = sorted(imps, key=str)
            except Exception as e:
                ent['kind'] = 'broken'
                ent['why'] = 'cannot parse: %s' % e
            files.append(ent)

    # the files a Windows 98 INF of their folder installs: the drivers
    # themselves; the rest are setup programs, tools and NT drivers
    for ent in files:
        if ent['kind'] not in ('INF',):
            f = ent['file']
            if f.endswith('_'):
                # compressed without the last character in its header:
                # any copied name that differs only there
                ent['used'] = any(c[:-1] == f[:-1] for c in copied[ent['folder']])
            else:
                ent['used'] = f in copied[ent['folder']]
    # judge every file
    missing_vxd = collections.Counter()      # (dev, svc) -> files
    missing_dev = collections.Counter()      # dev -> files (device not there at all)
    missing_w16 = collections.Counter()
    missing_w32 = collections.Counter()
    missing_sys = collections.Counter()
    missing_mod = collections.Counter()
    vc_needed = collections.Counter()        # Visual C++ runtime DLL -> files
    devs_seen = set()                        # (file, dev): a device counts once per file
    for ent in files:
        if ent['kind'] in ('INF', 'skipped', 'broken'):
            continue
        miss = []
        count = ent['used']
        brought = pack_modules[ent['folder']]
        if ent['kind'] == 'LE':
            for dev, svc in ent['links']:
                if dev in vxd_have:
                    if svc not in vxd_have[dev]:
                        miss.append(svc_label(dev, svc)); missing_vxd[(dev, svc)] += count
                elif dev in pack_vxd_ids:
                    continue                    # a VxD of the pack provides it
                else:
                    miss.append(dev_label(dev) + ' (device)')
                    if (id(ent), dev) not in devs_seen:
                        devs_seen.add((id(ent), dev))
                        missing_dev[dev] += count
        elif ent['kind'] == 'NE':
            for mod, what in ent['imports']:
                if mod in w16:
                    if isinstance(what, int):
                        if what not in w16[mod]:
                            miss.append('%s.%d' % (mod, what)); missing_w16[(mod, what)] += count
                    elif not any(n.upper() == what.upper() for n, _ in w16[mod].values()):
                        miss.append('%s.%s' % (mod, what)); missing_w16[(mod, what)] += count
                elif mod in brought or mod + '.DLL' in brought or mod + '.DRV' in brought:
                    continue
                else:
                    miss.append(mod + ' (module)')
        else:
            for mod, what in ent['imports']:
                key = mod if '.' in mod else mod + '.DLL'
                have = dlls.get(key)
                if have is None and ent['kind'] == 'SYS' and key == 'NTOSKRNL.EXE':
                    have = dlls.get('NTOSKRNL.EXE')
                if have is not None:
                    names, ords = have
                    ok = (what in ords) if isinstance(what, int) else (what in names)
                    if not ok:
                        miss.append('%s!%s' % (key, what))
                        (missing_sys if ent['kind'] == 'SYS' else missing_w32)[(key, what)] += count
                elif key in brought or os.path.splitext(key)[0] in brought:
                    continue
                elif key in VC_RUNTIME:
                    if ent.setdefault('vcredist', []).count(key) == 0:
                        ent['vcredist'].append(key)
                        vc_needed[key] += count
                else:
                    miss.append(key + ' (module)')
        ent['missing'] = sorted(set(miss))
        for m in ent['missing']:
            if m.endswith(' (module)'):
                missing_mod[m[:-9]] += count

    # INF directives
    inf_dir = collections.Counter()
    for ent in files:
        if ent['kind'] == 'INF':
            for k, v in ent['directives'].items():
                inf_dir[k] += 1

    # by driver folder and class
    def cls_of(folder):
        base = folder.split(os.sep)[-1]
        m = re.match(r'\[(\w+)\]', base)
        if m:
            return m.group(1)
        m = re.match(r'([A-Z]+)\d+$', base)
        return m.group(1) if m else base
    per_folder = collections.OrderedDict()
    for ent in files:
        if ent['kind'] in ('INF',):
            continue
        f = per_folder.setdefault(ent['folder'], {'files': 0, 'ok': 0, 'skipped': 0, 'missing': collections.Counter()})
        if ent['kind'] in ('skipped', 'broken'):
            f['skipped'] += 1
            continue
        if not ent['used']:
            continue
        f['files'] += 1
        if not ent['missing']:
            f['ok'] += 1
        for m in ent['missing']:
            f['missing'][m] += 1
    by_class = collections.OrderedDict()
    for folder, f in per_folder.items():
        c = by_class.setdefault(cls_of(folder), {'folders': 0, 'clean': 0, 'files': 0, 'ok': 0})
        c['folders'] += 1
        c['files'] += f['files']
        c['ok'] += f['ok']
        if f['files'] and f['ok'] == f['files']:
            c['clean'] += 1

    kinds = collections.Counter(e['kind'] for e in files)
    kinds_used = collections.Counter(e['kind'] for e in files if e.get('used'))
    kinds_ok = collections.Counter(e['kind'] for e in files if e.get('used') and e.get('missing') == [])

    out = []
    w = out.append
    w('# Driver pack compatibility survey\n')
    w('Pack: %s. Static: import tables and VxD dynamic links only (tools/drvsurvey.py).\n' % (a.label or os.path.basename(os.path.abspath(a.pack))))
    w('## Files\n')
    w('Only the files a Windows 98 INF of their folder installs are judged below; '
      'the others (setup programs, tools, drivers for NT) are counted here and left out.\n')
    w('| Kind | Files in the pack | Installed by a Windows 98 INF | Of those, everything they import is there |')
    w('|---|---|---|---|')
    for k, label in (('LE', 'VxD (LE)'), ('NE', '16-bit (NE: .DRV, .DLL)'), ('PE', 'Win32 (PE: .DLL, .EXE, .CPL)'),
                     ('SYS', 'kernel mode (PE: .SYS, .MPD)'), ('skipped', 'Microsoft files, not examined'), ('broken', 'not parsed')):
        if kinds[k]:
            if k in ('skipped', 'broken'):
                w('| %s | %d | - | - |' % (label, kinds[k]))
            else:
                w('| %s | %d | %d | %d |' % (label, kinds[k], kinds_used[k], kinds_ok[k]))
    w('\n## By class\n')
    w('| Class | Driver folders | Folders with every file complete | Files complete |')
    w('|---|---|---|---|')
    for c, v in by_class.items():
        w('| %s | %d | %d | %d of %d |' % (c, v['folders'], v['clean'], v['ok'], v['files']))

    def table(title, counter, label, limit=60):
        counter = collections.Counter({k: n for k, n in counter.items() if n})
        if not counter:
            return
        w('\n## %s\n' % title)
        w('| Missing | Files that need it |')
        w('|---|---|')
        for k, n in counter.most_common(limit):
            w('| %s | %d |' % (label(k), n))
        if len(counter) > limit:
            w('| ... %d more | |' % (len(counter) - limit))
    table('VxD devices that are not there at all', missing_dev, dev_label)
    table('VxD services of our devices that are missing', missing_vxd, lambda k: svc_label(*k))
    w16names = spec_names(a.names)
    for mod, ents in w16.items():
        for o, (n, _) in ents.items():
            w16names.setdefault(mod, {}).setdefault(o, n)
    for mod, ents in W16_UNIMPL.items():
        for o, n in ents.items():
            w16names.setdefault(mod, {}).setdefault(o, n)
    def w16_label(k):
        mod, what = k
        n = w16names.get(mod, {}).get(what) if isinstance(what, int) else None
        return '%s.%s%s' % (mod, what, ' (%s)' % n if n else '')
    table('16-bit imports missing from W16HOST', missing_w16, w16_label)
    table('Win32 imports missing from our DLLs', missing_w32, lambda k: '%s!%s' % k)
    table('Kernel-mode imports missing (NTOSKRNL, HAL, PortCls, KS, DRMK)', missing_sys, lambda k: '%s!%s' % k)
    table('Modules that are not there', missing_mod, lambda k: k)
    if vc_needed:
        w('\n## Microsoft Visual C++ runtime (VCREDIST=1)\n')
        w('Counted as there: these DLLs come from the installers that `make system VCREDIST=1` '
          'puts on the system disk (docs/VCREDIST.md); DRVINST says so when one is missing.\n')
        w('| DLL | Files that need it |')
        w('|---|---|')
        for k, n in vc_needed.most_common():
            w('| %s | %d |' % (k, n))
    if inf_dir:
        w('\n## INF install-section directives\n')
        w('| Directive | INFs | DRVINST |')
        w('|---|---|---|')
        for k, n in inf_dir.most_common():
            st = 'handled' if k in DRVINST_DIRECTIVES else 'not needed' if k in IGNORED_OK else 'ignored'
            w('| %s | %d | %s |' % (k, n, st))
    w('\n## By driver folder\n')
    w('| Folder | Files | Complete | Most needed missing |')
    w('|---|---|---|---|')
    for folder, f in per_folder.items():
        top = ', '.join('%s' % m for m, _ in f['missing'].most_common(4))
        w('| %s | %d | %d | %s |' % (folder.replace(os.sep, '\\'), f['files'], f['ok'], top))
    report = '\n'.join(out) + '\n'
    if a.md:
        open(a.md, 'w').write(report)
    else:
        sys.stdout.write(report)
    if a.json:
        json.dump({'files': files}, open(a.json, 'w'), indent=1, default=str)

if __name__ == '__main__':
    main()
