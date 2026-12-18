#!/usr/bin/env python3
"""Summarize a DXLOG.TXT of the DirectX call logger (docs/directx/dxlog.md)
by the DirectDraw features a program used: the interfaces it asked for, the
cooperative level, display modes, the surfaces it created, colour keys,
Blt/BltFast flags with source and destination kind, Flip and Lock flags,
the other calls and the calls that failed.

    python3 tools/dxlog/summary.py DXLOG.TXT [compiler]

The flag names come from MinGW's ddraw.h, found through the compiler
(default i686-w64-mingw32-gcc), as tools/dxlog/gen.py does. A surface's
kind (primary, back, sysmem, vram, overlay, texture) is the one it was
created with; one that reached the program another way shows as "?".
"""
import sys, re, collections, subprocess
cc = sys.argv[2] if len(sys.argv) > 2 else 'i686-w64-mingw32-gcc'
dep = subprocess.run([cc, '-xc', '-E', '-M', '-'], input='#include <windows.h>\n#include <ddraw.h>\n',
                     capture_output=True, text=True, check=True).stdout
H = open(next(p for p in dep.replace('\\\n', ' ').split() if p.endswith('/ddraw.h'))).read()
def defs(prefix):
    d={}
    for m in re.finditer(r'#define\s+(%s\w+)\s+(?:__MSABI_LONG\()?(0x[0-9a-fA-F]+|\d+)' % prefix, H):
        v=int(m.group(2),0)
        if v and (v & (v-1))==0: d.setdefault(v, m.group(1)[len(prefix):])
    return d
SCL=defs('DDSCL_'); CAPS=defs('DDSCAPS_'); CKEY=defs('DDCKEY_'); BLT=defs('DDBLT_'); FAST=defs('DDBLTFAST_'); FLIP=defs('DDFLIP_'); LOCK=defs('DDLOCK_')
def dec(v, tab):
    out=[]; 
    for b in range(32):
        if v>>b & 1: out.append(tab.get(1<<b, hex(1<<b)))
    return '|'.join(out) or '0'
line=re.compile(r'^\s*(\d+)\s+([0-9a-f]+)\s+(?:([0-9a-fA-F]{8})\s+)?(\S+?)\((.*)\) = (\S+)\s*$')
def args(s):
    d={}
    for m in re.finditer(r'(\*?\w+)=(\{[^}]*\}|[^,]+)', s): d[m.group(1).lstrip('*')]=m.group(2).strip()
    return d
surf={}
cnt=collections.Counter(); fails=collections.Counter(); feat=collections.defaultdict(collections.Counter)
rep=re.compile(r'^\s*\d+\s+[0-9a-f]+\s+repeated (\d+) more times')
prev=None
for raw in open(sys.argv[1], encoding='latin1'):
    r=rep.match(raw)
    if r and prev:
        cnt[prev]+=int(r.group(1))
        continue
    m=line.match(raw)
    if not m: continue
    prev=m.group(4)
    _,_,_,meth,a,res=m.groups(); A=args(a); short=meth.split('::')[-1]
    iface=meth.split('::')[0] if '::' in meth else ''
    cnt[meth]+=1
    if res not in ('S_OK',) and not re.fullmatch(r'\d+', res): fails[f'{meth} = {res}']+=1
    if short=='QueryInterface' and m.group(3) in surf: surf[A.get('ppvObject','')]=surf[m.group(3)]
    if short=='QueryInterface': feat['QueryInterface'][f"{iface} -> {A.get('riid')} {res}"]+=1
    if short=='SetCooperativeLevel': feat['cooperative'][dec(int(A['dwFlags'],16), SCL)]+=1
    if short=='SetDisplayMode': feat['SetDisplayMode'][f"{int(A['dwWidth'],16)}x{int(A['dwHeight'],16)}x{int(A['dwBPP'],16)} {res}"]+=1
    if short in('CreateSurface',):
        d=A.get('lpDDSurfaceDesc') or A.get('lpDDSurfaceDesc2') or ''
        mm=re.match(r'\{flags (\w+) (\d+)x(\d+) caps (\w+)(?: (\w+))? bpp (\d+)(.*)\}', d)
        if mm:
            caps=dec(int(mm.group(4),16), CAPS); extra=mm.group(7).strip()
            sz='' if mm.group(2)=='0' else f"{mm.group(2)}x{mm.group(3)} "
            out=A.get('lplpDDSurface','')
            c=int(mm.group(4),16)
            surf[out]='primary' if c&0x200 else ('vram' if c&0x4000 else ('sysmem' if c&0x800 else 'offscreen'))
            if c&0x80: surf[out]='overlay'
            if c&0x1000: surf[out]='texture'
            feat['CreateSurface'][f"{sz}{caps}{' bpp '+mm.group(6) if mm.group(6)!='0' else ''}{' '+extra if extra else ''} {res}"]+=1
    if short=='GetAttachedSurface': surf[A.get('lplpDDAttachedSurface','')]='back'
    if short=='SetColorKey': feat['SetColorKey'][dec(int(A['dwFlags'],16), CKEY)+' '+A.get('lpDDColorKey','')]+=1
    if short=='Blt':
        f=int(A['dwFlags'],16); k=dec(f,BLT)
        if f & 0x400: k+=' (fill)'
        feat['Blt'][k+f" {surf.get(A.get('lpDDSrcSurface'),'-')}->{surf.get(m.group(3),'?')}"]+=1
    if short=='BltFast': feat['BltFast'][dec(int(A['dwTrans'],16),FAST)+f" {surf.get(A.get('lpDDSrcSurface'),'?')}->{surf.get(m.group(3),'?')}"]+=1
    if short=='Flip': feat['Flip'][dec(int(A['dwFlags'],16),FLIP)+(' override' if A.get('lpDDSurfaceTargetOverride','0')not in('00000000','NULL') else '')]+=1
    if short=='Lock' and 'dwFlags' in A: feat['Lock'][surf.get(m.group(3),'?')+' '+dec(int(A['dwFlags'],16),LOCK)+(' rect' if A.get('lpDestRect')!='NULL' else '')]+=1
    if short=='BltBatch' or 'Overlay' in short or 'Gamma' in iface or 'ColorControl' in iface or short in('GetDC','ReleaseDC','IsLost','Restore','RestoreAllSurfaces','WaitForVerticalBlank','GetScanLine','GetVerticalBlankStatus','SetClipper','CreateClipper','SetHWnd','SetClipList','CreatePalette','SetPalette','SetEntries','GetCaps','FlipToGDISurface','EnumDisplayModes','GetAvailableVidMem','GetFourCCCodes','EnumSurfaces','DuplicateSurface','AddAttachedSurface','GetFlipStatus','GetBltStatus','PageLock','SetSurfaceDesc','TestCooperativeLevel','Compact','CreateDevice'):
        feat['other'][f'{meth}'+(f" flags {A['dwFlags']}" if short in('CreatePalette','WaitForVerticalBlank','EnumDisplayModes') and 'dwFlags' in A else '')+(f' = {res}' if res!='S_OK' and not re.fullmatch(r'\d+',res) else '')]+=1
print('# calls', sum(cnt.values()))
for k in ['QueryInterface','cooperative','SetDisplayMode','CreateSurface','SetColorKey','Blt','BltFast','Flip','Lock','other']:
    if feat[k]:
        print('##',k)
        for v,c in feat[k].most_common(): print(f'  {c:7d}  {v}')
if fails:
    print('## failures')
    for v,c in fails.most_common(): print(f'  {c:7d}  {v}')
print('## top methods')
for v,c in cnt.most_common(25): print(f'  {c:7d}  {v}')
