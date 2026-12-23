#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Turns an i386 ELF file into an LE virtual device driver (VxD).

Usage: mkvxd.py [--dynamic] [--real init.bin[@offset]] in.elf out.vxd NAME

in.elf must be linked at address 0 with its relocations kept (ld -q, see
tools/vxd.ld). Every allocated section goes into one 32-bit object; each
R_386_32 relocation becomes an LE internal fixup, R_386_PC32 needs none.
The symbol NAME_DDB (the device descriptor block) is exported as ordinal 1,
which is how Windows and our kernel find a VxD's DDB.

The module flags mark the type of VxD, as the Open Watcom linker writes
them: 28000h for a static Windows 4.x VxD (the default), 38000h with
--dynamic for one that VXDLDR may load. The Windows part of the header
(offsets C0h/C2h) repeats the DDB's device id and SDK version.

--real adds a real-mode initialisation part (VxD_REAL_INIT_SEG): a flat
16-bit image assembled for offset 0, which becomes a second, 16-bit object;
the LE header's entry point is the offset in it."""
import struct
import sys

PAGE = 4096
VXD_STATIC = 0x28000                          # virtual device driver
VXD_DYNAMIC = 0x38000                         # ... and dynamically loadable


def elf_image(data):
    if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
        raise SystemExit("mkvxd: not a 32-bit little-endian ELF file")
    shoff, = struct.unpack_from("<I", data, 0x20)
    shentsize, shnum, shstrndx = struct.unpack_from("<HHH", data, 0x2E)
    secs = [struct.unpack_from("<IIIIIIIIII", data, shoff + i * shentsize) for i in range(shnum)]
    size = 0
    for name, typ, flags, addr, off, sz, *_ in secs:
        if flags & 2:                         # SHF_ALLOC
            size = max(size, addr + sz)
    image = bytearray(size)
    for name, typ, flags, addr, off, sz, *_ in secs:
        if flags & 2 and typ != 8:            # not SHT_NOBITS
            image[addr:addr + sz] = data[off:off + sz]
    fix = []
    syms = None
    for name, typ, flags, addr, off, sz, link, info, align, entsize in secs:
        if typ == 9:                          # SHT_REL
            if not secs[info][2] & 2:
                continue                      # relocations of debug sections
            for k in range(sz // 8):
                r_off, r_info = struct.unpack_from("<II", data, off + k * 8)
                rtype = r_info & 0xFF
                if rtype == 1:
                    fix.append(r_off)
                elif rtype != 2:
                    raise SystemExit("mkvxd: relocation type %d is not supported" % rtype)
        elif typ == 4:
            raise SystemExit("mkvxd: RELA relocations are not supported")
        elif typ == 2:                        # SHT_SYMTAB
            strtab = secs[link]
            syms = []
            for k in range(sz // 16):
                st_name, value, ssize, sinfo, other, shndx = struct.unpack_from("<IIIBBH", data, off + k * 16)
                end = data.index(b"\0", strtab[4] + st_name)
                syms.append((data[strtab[4] + st_name:end].decode(), value))
    return image, sorted(set(fix)), dict(syms or [])


def build(image, fixups, name, ddb, dynamic=False, real=b"", entry=0):
    npages = max(1, (len(image) + PAGE - 1) // PAGE)
    last = len(image) - (npages - 1) * PAGE or PAGE
    vsize = len(image)
    image = bytes(image) + bytes(npages * PAGE - len(image))
    sdk, devid = struct.unpack_from("<HH", image, ddb + 4)  # DDB_SDK_Version, DDB_Req_Device_Number

    recs = [bytearray() for _ in range(npages)]

    def rec(page, srcoff, target):
        recs[page] += struct.pack("<BBhBI", 0x07, 0x10, srcoff, 1, target)

    for v in fixups:
        target, = struct.unpack_from("<I", image, v)
        page, off = divmod(v, PAGE)
        rec(page, off, target)
        if off > PAGE - 4 and page + 1 < npages:
            rec(page + 1, off - PAGE, target)  # the dword runs into the next page

    hdr_size = 0xC4
    objtab = struct.pack("<IIIIII", max(vsize, 1), 0, 0x2047, 1, npages, 0)
    if real:                                  # as the Microsoft linker marks it; no fixups
        rpages = (len(real) + PAGE - 1) // PAGE
        objtab += struct.pack("<IIIIII", len(real), 0, 0x1005, npages + 1, rpages, 0)
        last = len(real) - (rpages - 1) * PAGE
        image += real
        npages += rpages
        recs += [b""] * rpages
    pagemap = b"".join(bytes([(i >> 16) & 0xFF, (i >> 8) & 0xFF, i & 0xFF, 0]) for i in range(1, npages + 1))
    resnames = b""
    for n, ordinal in ((name, 0), (name + "_DDB", 1)):
        resnames += bytes([len(n)]) + n.encode() + struct.pack("<H", ordinal)
    resnames += b"\0"
    entries = struct.pack("<BBHBI", 1, 3, 1, 3, ddb) + b"\0"

    o_obj = hdr_size
    o_map = o_obj + len(objtab)
    o_res = o_map + len(pagemap)
    o_ent = o_res + len(resnames)
    o_fpt = o_ent + len(entries)
    fpt = b""
    pos = 0
    for r in recs:
        fpt += struct.pack("<I", pos)
        pos += len(r)
    fpt += struct.pack("<I", pos)
    o_frt = o_fpt + len(fpt)
    frt = b"".join(recs)
    o_imp = o_frt + len(frt)
    loader_size = o_fpt - o_obj
    fixup_size = o_imp - o_fpt

    mz = bytearray(0x80)
    struct.pack_into("<2sHHHHHHHHHHHHH", mz, 0, b"MZ", 0x80, 1, 0, 4, 0, 0xFFFF, 0, 0xB8, 0, 0, 0, 0x40, 0)
    mz[0x40:0x45] = b"\xB8\x01\x4C\xCD\x21"  # mov ax,4C01h ; int 21h
    struct.pack_into("<I", mz, 0x3C, len(mz))

    lehdr_end = len(mz) + o_imp
    data_off = (lehdr_end + 15) & ~15

    le = bytearray(hdr_size)
    struct.pack_into("<2sBBIHHII", le, 0, b"LE", 0, 0, 0, 2, 4, 0,
                     VXD_DYNAMIC if dynamic else VXD_STATIC)
    struct.pack_into("<IIIIIII", le, 0x14, npages, 2 if real else 0, entry, 0, 0, PAGE, last)
    struct.pack_into("<IIII", le, 0x30, fixup_size, 0, loader_size, 0)
    struct.pack_into("<IIIIIIIIIIIIIIII", le, 0x40, o_obj, 2 if real else 1, o_map, 0, 0, 0, o_res, o_ent,
                     0, 0, o_fpt, o_frt, o_imp, 0, o_imp, 0)
    struct.pack_into("<II", le, 0x80, data_off, npages)
    struct.pack_into("<HH", le, 0xC0, devid, sdk)
    body = bytes(mz) + bytes(le) + objtab + pagemap + resnames + entries + fpt + frt
    body += bytes(data_off - len(body))
    return body + image[:(npages - 1) * PAGE + last]


def main():
    args = sys.argv[1:]
    dynamic = "--dynamic" in args
    real, entry = b"", 0
    if "--real" in args:
        k = args.index("--real")
        path, _, at = args[k + 1].partition("@")
        entry = int(at or "0", 0)
        with open(path, "rb") as f:
            real = f.read()
        del args[k:k + 2]
    args = [a for a in args if a != "--dynamic"]
    if len(args) != 3:
        raise SystemExit(__doc__)
    src, dst, name = args[0], args[1], args[2].upper()
    with open(src, "rb") as f:
        image, fixups, syms = elf_image(f.read())
    if name + "_DDB" not in syms:
        raise SystemExit("mkvxd: no symbol %s_DDB" % name)
    with open(dst, "wb") as f:
        f.write(build(image, fixups, name, syms[name + "_DDB"], dynamic, real, entry))


if __name__ == "__main__":
    main()
