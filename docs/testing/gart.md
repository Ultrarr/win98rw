# AGP memory

[Manual testing](../TESTING.md) · [What to send](../TESTING.md#what-to-send)

## AGP GART on 86Box

This checks the kernel's GART services with the chipset miniport of
Windows 98 itself ([cleanroom/gart.md](../cleanroom/gart.md)). QEMU has no
AGP chipset, so CI runs a fake miniport (`TESTMP.PCI` on `wdm.img`);
the real one needs 86Box with an Intel 440BX board (for example the ASUS
P3B-F) and an AGP card such as the ATI Rage Pro AGP.

1. Copy `PCIMP.PCI` from `C:\WINDOWS\SYSTEM` of your own Windows 98 to
   `C:\WINDOWS\SYSTEM` of the win98rw disk. It is not part of win98rw.
2. Make sure the disk's registry has the key
   `HKLM\System\CurrentControlSet\Services\VxD\PCI\GARTMiniports\71908086`
   (`Name`, `Path` = `PCIMP.PCI`, `Instance` = `00 00 00 00`). Images
   built from `tests/registry/base.reg` have the keys of all nine
   chipsets of Windows 98's `MACHINE.INF`.
3. `GARTTEST.EXE` and `NLPROBE.EXE` are in `C:\TESTS` on `system.img`. Boot. The kernel log must show
   `gart: Intel 440BX (PCIMP.PCI) for host bridge 71908086`.
4. Run `GARTTEST /T` (reserve, commit, free through the vendor API) and
   `GARTTEST /A`: it commits four pages, maps the AGP aperture and
   checks that the aperture shows the same memory as the committed
   pages, both ways. It prints `GARTTEST: PASS`.

Result on 86Box (build 11669, P3B-F, Rage Pro AGP, 2026-12-16): the log
shows `gart: Intel 440BX (PCIMP.PCI) for host bridge 71908086, instance
0, features 0, aperture base e4000000`, `GARTTEST /A` passes (aperture
E6000000h, four pages both ways), and `GARTTEST /T` passes with a
chipset miniport since the test stopped expecting the two reservations
to be adjacent.

`NLPROBE.EXE` (`tools/nlprobe/`) shows what DirectDraw makes of the
driver's nonlocal heap on either system: HAL caps, local and nonlocal
total and free bytes, surfaces created in each heap (caps, pitch,
address, a pattern written and read back) and the `GARTAddress` and
`GARTPhysAddress` values ATI's drivers write under
`HKLM\Software\ATI Technologies\Driver\NNNN\3DHAL`. It appends to
`C:\NLPROBE.LOG`. It also lists DirectDraw's heap list for the driver
(on Windows 98 from the global object, `ddrawi.h` layout); `/R` first
lists the display class and ATI registry keys with their values; `/P`
dumps the PCI configuration space of buses 0 and 1 before and after
`DirectDrawCreate` (the bridge's aperture registers and both AGP
capability blocks, ports CF8h/CFCh, which Windows 98 SE also lets a
Win32 program use). In CI the same path runs with a test driver
(`HALTEST /N` on `wdm.img`, [cleanroom/gart.md](../cleanroom/gart.md#7-directdraw-nonlocal-heaps)).

With full BASE the kernel log fills with VDD traces and loses its
middle; send COM1 to a pipe to keep the `gart:` lines. 86Box has no
debug port, so set `W98RW_TRACE=2` to get the DDRAW and Win16 traces
into the same log (`w32: ...` lines) and `W98RW_REGTRACE=1` for the
registry reads of the 32-bit driver DLLs. Together with
`W98RW_W16TRACE=1` the log overflows; `W98RW_TRACE=2` with
`W98RW_DDTRACE=1` alone keeps COM1 complete. `W98RW_ESCTRACE=1` logs
each display escape a 32-bit caller sends (code, first input and output
words, result; for ATI's 7306h requests also the buffers they point to)
and every `GetPrivateProfileInt` read with its default. `NLPROBE /E`
replays the read escapes of the ATI DLLs (7302h, 73F0h, 7306h, 7313h)
and `DDVERSIONINFO` before and after `DirectDrawCreate`; `NLPROBE /D`
saves the 16-bit driver's data segment (base from the 73F0h reply,
7F00h bytes) to `C:\NLDS-BEFORE.BIN` and `C:\NLDS-CREATED.BIN`, for a
word-by-word comparison with SE. `NLPROBE /B` logs the blit caps for
each direction, copies a pattern with `Blt` and `BltFast` between
system, local and nonlocal memory and reads it back, then shows where
textures and plain surfaces land with and without a memory kind, also
after local memory is filled (C06c). `PCIMP.PCI`
needs `PCI.DLL` in `C:\WINDOWS\SYSTEM` (`ntkern: PCIMP.PCI needs
PCI.dll` otherwise).

`W98RW_GART` (page "win98rw Settings", row GART) is `AUTO` by default:
the miniport loads when the system has an AGP display adapter. `ON`
loads it on any board with a known host bridge, `OFF` never.

## The nonlocal heap under random load (A08)

`VMPROBE /A` works in the driver's nonlocal heap: it makes and releases textures, mipmap chains and plain surfaces in random
order (`/An` sets the sequence, `/D` 16 bpp), leaves holes of equal size, loses and restores surfaces, asks
for every kind of surface with every kind of memory, and repeats that with local memory full. 25 December 2026, 86Box P3B-F with a Rage Pro AGP, SE against win98rw
([#806](https://github.com/Ultrarr/win98rw/pull/806)):

| Probe | BASE | ATIR3 |
|---|---|---|
| `/A`, `/A /D`, `/A1` | 9,990 lines equal | 10,017 lines equal |
| `/L`, `/L /D` | equal but for the heap's address in four lines | 3,874 lines equal |
| `/C`, `/C /D` | YUY2 with a wrong bit count, driver's caps | YUY2 with a wrong bit count, driver's caps |

Before, the heap took the lowest of equal blocks and rounded to 8 bytes, nonlocal surfaces were never lost, mipmap levels were placed
one by one, and ATIR3's textures went to nonlocal memory first. The [rules](../cleanroom/gart.md#7-directdraw-nonlocal-heaps) are in the specification.

`HALTEST /T` passes with BASE.

## Direct3D through BASE and ATIR3

`D3DTEST` used to end with FAIL 1168 with BASE ("DirectDraw caps disagree with the HAL device list"): BASE draws only through
`DrawPrimitives2`, and win98rw listed a HAL device for execute-buffer drivers alone. The test was right. With the
[DrawPrimitives2 path](../directx/d3d.md#display-driver-hal) `D3DTEST /T` and `D3DTEST /T /H` pass with BASE and ATIR3 on Rage Pro PCI and AGP
(86Box, 25 December 2026), and `D3DPROBE /T` and `/T /3` give SE's lines but for the [known differences](../cleanroom/d3dhal.md#what-still-differs).
