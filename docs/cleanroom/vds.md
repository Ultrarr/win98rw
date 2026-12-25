# Virtual DMA Services (VDS) for Windows code

[Rules](../CLEANROOM.md) · [Specifications](README.md)

Implemented in `kernel/vdmad.c` (`vds_call`), reached from the DPMI host
(`kernel/dpmi.c`) for INT 4Bh with AH=81h from the system VM's
protected-mode code: 16-bit drivers loaded by W16HOST and Win32 programs.
DOS machines' programs do not get it yet (their memory is translated by the
DMA port traps instead).

## Sources

- The Virtual DMA Services specification as summarised in Ralf Brown's
  Interrupt List (INT 4Bh, AX=8102h-810Ch): function numbers, registers,
  the DMA descriptor (DDS) and extended DDS layouts, flags and error codes.
- VDSPROBE (`tools/vdsprobe`) on Windows 98 SE in 86Box (G09b run 12):
  the Get Version registers and 40:7Bh below.
- Behaviour seen in 86Box (G09b, `docs/plan/vxd.md`): ES1688.DRV's LibMain
  calls INT 4Bh AX=8102h with nothing else in between and gives up (its
  "Driver Alert", string 3) when the call returns unchanged. On Windows 98
  SE on the same machine it starts, so VDMAD answers it there.

## The descriptor

ES:(E)DI points to the DDS: region size (dword, 0), offset (dword, 4),
segment or selector (word, 8), buffer id (word, 0Ah), physical address
(dword, 0Ch). The region's linear address is the selector's base plus the
offset. The extended DDS used by scatter/gather adds the number of entries
available (word, 0Ch), the number used (word, 0Eh) and from 10h either
pairs of physical address and size, or page table entries (DX bit 6, BX =
offset into the first page).

## Functions

| AX | Function | What we do |
|---|---|---|
| 8102h | Get Version | as Windows 98 SE answers a Win16 program (VDSPROBE): AX = 0100h (1.0), BX = 3 (product), CX = 0200h (revision), SI:DI = 1FE00h (largest buffer), DX = 0 flags; CF clear |
| 8103h | Lock DMA Region | the region's pages are pinned; if they are physically contiguous below 16 MiB and do not cross the boundary DX asks for (bit 4: 64 KiB, bit 5: 128 KiB) the DDS gets their physical address and buffer id 0. Otherwise, unless DX bit 2 forbids it, the region goes through the DMA buffer (id 1, copied in with DX bit 1). Errors 1 (not contiguous) and 2 (crosses the boundary) put the usable size in the DDS |
| 8104h | Unlock DMA Region | with a buffer: copied out with DX bit 1, then freed |
| 8105h | Scatter/Gather Lock | the region's physical runs (or page table entries); error 9 when the table is too short, the used count tells how many are needed |
| 8106h | Scatter/Gather Unlock | nothing (pages stay pinned) |
| 8107h | Request DMA Buffer | the 64 KiB buffer below 16 MiB, id 1; error 5 if larger, 6 if in use |
| 8108h | Release DMA Buffer | copied out with DX bit 1; error 0Ah for a buffer not held |
| 8109h, 810Ah | Copy into / out of the buffer | BX:CX = offset in the buffer, size and region from the DDS; error 0Bh out of range |
| 810Bh, 810Ch | Disable / Enable translation | nothing is translated for the system VM; error 0Ch for a channel above 7 |

Errors: CF set, AL = code. Other functions are reflected as before.

The buffer is the one VDMAD gives VxDs (`VDMAD_Request_Buffer`), 128 KiB
below 16 MiB, so one user at a time between both. Ours is made with the
first VDS call, or the first VxD that virtualizes a channel, asks for
VDMAD's version or requests the buffer, and then kept.

## The BIOS data byte 40:7Bh

On Windows 98 SE a Win16 program reads 3Ch there (bits 3 and 5 set, bit 5
= VDS present); win98rw leaves the BIOS's value (14h on 86Box). Setting the
bits would make DOS programs call VDS in V86 mode, which is not answered,
so `W98RW_VDSBDA=1` sets them only as an experiment.
