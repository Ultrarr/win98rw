# Minimum memory

How little RAM win98rw starts with, against Windows 95 and Windows 98 SE.
What goes to disk when memory runs short is in [SWAP.md](SWAP.md).

| RAM | win98rw, 486 build |
|---|---|
| 3 MiB | stops at the DOS prompt: `W32RUN: out of memory` |
| 4 MiB | the desktop, FM and the Control Panel start; heavy paging, no DOS window |
| 5 MiB | FM opens without heavy paging; no DOS window |
| 6 MiB | DOS windows open too |
| 8 MiB | the smallest size the [automatic tests](BUILD.md#focused-builds-and-tests) use |

So 4 MiB is the least that reaches the desktop, 5 MiB the least that is
practical and 6 MiB the least with a DOS window. Below 6 MiB the shell answers
"Не удалось запустить сеанс DOS" ("the DOS session could not be started").

## Against Windows

Measured on 2026-12-23, win98rw at 791a48f. "FM" is win98rw's file manager,
"Explorer" the window that Win+E opens.

| | Windows 95 RTM | Windows 95 OSR 2.5 | Windows 98 SE | win98rw |
|---|---:|---:|---:|---:|
| Least RAM for the desktop | 4 MiB | 4 MiB | 6 MiB | 4 MiB |
| Least RAM for a DOS window | 4 MiB | 4 MiB | 6 MiB | 6 MiB |
| Boot at the least RAM | 8.4–9.7 s | 9.1–9.3 s | 8.9–9.1 s | 5.1–5.2 s |
| Boot at 8 MiB | 8.9–9.0 s | 7.5–9.1 s | 8.5–8.7 s | 4.2–4.3 s |
| Explorer or FM at the least RAM | 0.3 s | 0.4 s | 0.4–0.5 s | 1.8–2.8 s |
| Boot at the least RAM, disk at 2 MB/s | 9.1–11.0 s | 12.5 s | 9.6 s | 9.2–9.4 s |
| Explorer or FM at the least RAM, disk at 2 MB/s | 0.3 s | 0.4 s | 0.4 s | 25 s |

With less memory than that:

- Windows 95, both versions, 3 MiB: "Insufficient memory to initialize
  Windows."
- Windows 98 SE, 4 and 5 MiB: "While initializing device IOS: Error: An I/O
  subsystem driver failed to load. Either a file in the .\iosubsys
  subdirectory is corrupt, or the system is low on memory."

On both versions of Windows 95 a DOS window and Notepad were open together
at 4 MiB.

## Where the memory goes

At 4 MiB the kernel counts 3968 KiB (the emulator's BIOS keeps 128) and has
2024 KiB free once it is loaded (1632 KiB when the runs above were made):

- the kernel's image and static data take 884 KiB from 1 MiB up: 608 KiB of
  code and initialised data, 276 KiB of zeroed tables and buffers. When the
  first virtual machine starts, 152 KiB of that are freed: code and data that
  only the start needs, the USB stack without a controller, most of the
  log's ring. It was 1280 KiB, all of it for good, before the
  [kernel was made smaller](structure/kernel.md#memory);
- up to 252 KiB more of the kernel's tables and buffers get memory when they are
  first used. Below 12 MiB the disk's two transfer buffers stay at 16 KiB
  each;
- the first megabyte belongs to DOS and the BIOS;
- the disk cache is already at its floor of 128 KiB.

The desktop uses about 4.8 MB when it has the room
([BENCH.md](BENCH.md#results), 20 MB profile), so at 4 MiB the rest is paged.
Opening FM then read 12 to 18 MB with a fast disk and 38 MB with the slow one:
pages are dropped and read again at once. Explorer read 0.5 MB (RTM) and 1.4 MB
(OSR 2.5). At 5 MiB FM read 0.3 MB and took 0.4 s on the slow disk.

At 3 MiB 608 KiB are free after the kernel, too little for the
[swap file's](SWAP.md) slot table, so there is nothing to page to.

Left to do for 4 MiB, not planned yet: find why FM's start reads so much
again and again, and let a DOS window start with less free memory.

## How it was measured

- QEMU 8.2.2, `-cpu 486 -vga cirrus -icount shift=5,sleep=on` (about
  31 MIPS), 1 MiB steps of `-m`. Not checked in 86Box or on a real machine.
- Times are virtual: the ACPI timer (port 608h) read through QEMU's monitor,
  up to the first picture whose icons, or window, no longer change. The disk
  answers at once, except in the 2 MB/s rows
  (`throttling.bps-total=2000000`). Two or three runs, one in the 2 MB/s rows
  (two for Windows 95 RTM and win98rw).
- Explorer is already in memory as the desktop. FM is a separate program that
  has to be started, so its row is not a like-for-like comparison.
- Windows 98 SE is the QuickInstall micro image
  ([the reference image](BENCH.md#the-reference-image)), a cut-down installation: a full one may
  need more. Windows 95 is the OEM version, set up by its own Setup, OSR 2.5
  without Internet Explorer 4.
- The Windows systems were installed with 64 MiB and then started with less.
