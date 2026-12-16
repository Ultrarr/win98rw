# NEFIX: NE fixup types 11 and 13

Probe used to measure how Windows 98 SE applies NE relocations of
source types 11 (16:32 pointer) and 13 (32-bit offset). Results and
method: [win16-display.md, "NE fixups of types 11 and
13"](../../docs/cleanroom/win16-display.md#ne-fixups-of-types-11-and-13).

    nasm -f bin -o NEFIX.DLL nefix.asm
    nasm -f bin -o NEFIX9.DLL nefix9.asm   # type 9 slots; copy as C:\NEFIX.DLL
    i686-w64-mingw32-gcc -O2 -march=i486 -o NEFIXP.EXE nefixp.c

Copy NEFIX.DLL to C:\ and run NEFIXP.EXE (for example from StartUp).
It writes each slot's 8 bytes to C:\NEFIX.LOG and to port E9h
(QEMU `-debugcon file:...`).
