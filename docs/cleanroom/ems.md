# Expanded memory (LIM EMS 4.0) and upper memory blocks

Specification for `kernel/ems.c`, written under [CLEANROOM.md](../CLEANROOM.md)
from the published Lotus/Intel/Microsoft Expanded Memory Specification 4.0
and the documented DOS interfaces (memory control blocks, the List of
Lists, INT 21h AX=58xxh). No Microsoft code was looked at.

## Finding the manager

A program finds an expanded memory manager in one of two ways, both
supported:

- the segment of the INT 67h vector holds a character device header whose
  name (offset 0Ah) is `EMMXXXX0`;
- `EMMXXXX0` opens as a file (INT 21h AH=3Dh) and IOCTL AX=4400h says it is
  a character device (bit 7 of DX), then AX=4407h may ask if it is ready.

The header is a normal DOS device header (next pointer, attribute 8000h,
strategy and interrupt entry points, name) linked into DOS's device chain
after `NUL` (List of Lists + 22h). Its strategy routine keeps the request
pointer; its interrupt routine answers every request "done" (status
0100h).

## Functions

AH = function, status in AH (0 = success). Handles are per VM; handle 0
is the system's, always open, with 0 pages unless reallocated.

| AH | What | In | Out |
|---|---|---|---|
| 40h | status | | |
| 41h | page frame | | BX = segment |
| 42h | page counts | | BX = free pages, DX = all pages |
| 43h | allocate | BX = pages (0 refused: 89h) | DX = handle |
| 44h | map | AL = physical page, BX = logical page (FFFFh unmaps), DX = handle | |
| 45h | release | DX = handle (86h if a map is saved for it) | |
| 46h | version | | AL = 40h |
| 47h / 48h | save / restore the map for a handle | DX | (8Dh already saved, 8Eh none saved) |
| 4Bh | handles open | | BX |
| 4Ch | pages of a handle | DX | BX |
| 4Dh | all handles' pages | ES:DI = array | BX = count; entries (handle, pages) |
| 4E00h–03h | get / set / get and set / size of the whole map | ES:DI, DS:SI | AL = size (4Eh03h) |
| 4F00h–02h | the same for a list of segments | DS:SI = count, segments | AL = size for BX entries |
| 50h | map several | AL = 0 pairs (logical, physical number), 1 pairs (logical, segment); CX = count; DS:SI; DX | |
| 51h | reallocate | DX, BX = pages | BX = pages |
| 52h | attributes | volatile only: 5201h with BL=1 is 91h | AL = 0 |
| 53h | handle name get / set | 8 bytes at ES:DI / DS:SI (A1h if taken) | |
| 54h | handle directory / search / total | | AL = entries; DX = handle (A0h not found); BX |
| 55h | map and jump | AL = 0 numbers, 1 segments; DS:SI = target, count, map | the target runs with AH = 0 |
| 56h | map and call | as 55h plus the old map; 5602h | the target's far return maps the old pages and returns from INT 67h; BX = stack needed |
| 57h | move (00h) / exchange (01h) | DS:SI = length, source and destination (type 0 conventional seg:off, 1 expanded handle, offset, page) | 92h moved with overlap, 97h overlapping exchange refused |
| 58h | mappable pages | ES:DI = array of (segment, number) | CX = count |
| 5Ah | allocate, 0 pages allowed | BX | DX |
| 5Ch | prepare for a warm boot | | |
| 59h, 5Bh, 5Dh | functions for an operating system | | A4h: the operating system keeps them, as under Windows |
| others, DEh (VCPI) | | | 84h |

Errors used: 80h internal, 83h no such handle, 84h no such function, 85h no
free handle, 86h a saved map, 87h more pages than exist, 88h more pages
than are free, 89h zero pages, 8Ah logical page out of range, 8Bh physical
page out of range, 8Dh, 8Eh, 8Fh no such subfunction, 93h a region past
the handle's pages, 95h offset past 16 KiB, 96h region over 1 MiB, 98h bad
memory type, A0h, A1h, A2h a conventional region past 1 MiB, A3h a bad map
to restore, A4h.

The format of a saved map (4Eh, 4Fh) is the manager's own; ours is a
(handle, logical page) word pair per physical page.

## Upper memory blocks in DOS

DOS (version 5 and later, FreeDOS too) keeps upper memory as a
continuation of the memory control block chain:

- List of Lists + 66h: the segment of the link block, the last paragraph
  of conventional memory, FFFFh when there are no UMBs; + 63h: 1 if the
  chain is linked (INT 21h AX=5803h sets it, 5802h reads it).
- The link block is an `M` block owned by 0008h (name `SC`) that spans
  from the end of conventional memory to the first UMB; another such block
  spans each hole between UMBs; the last UMB's block is `Z`.
- Unlinked, the last conventional block is `Z`; linked, it is `M` and
  the walk goes on into upper memory.
- The allocation strategy (AX=5801h, 40h = upper memory only, 80h = upper
  first) and the link flag decide where AH=48h allocates.
