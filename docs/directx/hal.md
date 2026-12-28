# Chip drivers: our own HAL for the display chips

Stage DX-5 (existing 2D support) of [plan.md](plan.md). Sources:
`w32/gdi32/accel.c` (the common part, PCI, the lock), one file per chip
family (`w32/gdi32/cirrus.c`, `radeon.c`, `mach64.c`, `ct.c`, `neomagic.c`), `w32/ddraw/hal.c` (the DirectDraw side),
the interface `struct w98rw_accel` in `w32/lib/w98disp.h`. Written from
the chip makers' public documentation and from emulators' and free
drivers' sources as descriptions of the hardware (QEMU, 86Box, XFree86 /
X.org, Mesa); no vendor driver was looked at
([CLEANROOM.md](../CLEANROOM.md)).

## Where the drivers live

```
 game                      GDI drawing (USER32, programs)
  |                           |
 DDRAW.DLL front end          |
  |  struct dd_driver *ddrv   |
 hal.c: the chip driver       |
  |  (the HEL's table, with   |
  |   Blt/Lock/Flip/           |
  |   GetBltStatus of its own) |
  |                           |
  +----- W98RW_DispAccel ---> GDI32.DLL accel.c: struct w98rw_accel
                                |  fill, copy (+ source key), busy, sync
                                |  one lock for every process
                              cirrus.c (...): registers only
```

As on Windows 98, the display driver owns the chip: GDI32 is our display
driver, so the 2D accelerator is driven from GDI32, whose data every
process shares. GDI's own solid fills and screen to screen copies
(`fill_rect`, `blit` in `draw.c`, the same places where a hosted
Windows 98 driver draws, `drv.c`) and DirectDraw's blits go to the same
blitter, serialised by one lock. A chip file only programs registers:
`accel.c` checks every rectangle against the card's memory and the
chip's limits, and refuses what the chip cannot do, so the caller draws
with the CPU instead. A chip file may also draw text (`expand`,
[below](#text)), which only GDI uses.

The blitter works while the CPU goes on. Whoever touches the card's
memory with the CPU first calls `sync`: GDI32 in `drv_sync` (which it
already calls before drawing on the screen), DDRAW in `dd_sync` before
`Lock`, `GetDC`, a flip, a flip by copying, the clearing of a new video
memory surface and before Direct3D's software rasterizer draws (it asks
`W98RW_DDSurfaceLost` first). The chips have no command queue, so each
blit waits for the one before it; `GetBltStatus` answers
`DDERR_WASSTILLDRAWING` while the blitter is busy.

## DirectDraw

`hal.c` starts from the HEL's table (`struct dd_driver chip = hel`) and
replaces `Lock`, `Flip` and `GetBltStatus`. For `Blt` and `BltFast`,
`surfblt.c` calls `chip_blt` directly with the validated rectangles and
colour keys. Only hosted drivers need a `DDHAL_BLTDATA` packet. GDI32
checks both memory spans under its accelerator lock before starting a
copy. The chip handles these operations:

- colour and depth fills (`DDBLT_COLORFILL`, `DDBLT_DEPTHFILL`) of video
  memory surfaces;
- copies from video memory to video memory of the same size, overlapping
  in either direction, with a source colour key (`DDBLT_KEYSRC`,
  `DDBLT_KEYSRCOVERRIDE`, `DDBLTFAST_SRCCOLORKEY`) where the chip has one.

Stretching, mirroring, destination keys, raster operations other than
`SRCCOPY`, and copies from system to video memory go to `hel_blt` after
`dd_sync`. Copies to system memory go straight to the HEL, waiting for
the chip if either surface can be in video memory. On this path the HEL and GDI32's VBE code handle mode
setting and palettes. For mode changes through an installed Windows 98
driver see [DX-10](plan.md#dx-10-hosting-native-windows-98-drivers).
Flipping (the display start) uses the chip driver's
`set_start` where it has one, otherwise VBE 4F07h. The Cirrus driver sets
CR0C/CR0D/CR1B/CR1D itself: the call costs no trip to real mode, and
QEMU's Cirrus VGA BIOS puts bits 17-18 of the start address in the wrong
place, so pages past 512 KiB (the second back buffer of a 640x480x16
triple-buffered chain) showed the wrong memory.

`GetDeviceIdentifier` names the chip ([a display driver's answers](ddraw.md#the-device-identifier)). `HKLM\Software\Microsoft\DirectDraw`
`EmulationOnly` = 1 (as on Windows 98) or `W98RW_DDHAL=0` leaves the chip
driver out of DirectDraw (GDI still uses the blitter); `W98RW_ACCEL=0`
leaves it out of the whole system. The choice is made once per process;
`DirectDrawCreate` with `DDCREATE_EMULATIONONLY` does not change it yet.

## Cirrus Logic

`cirrus.c`: the BitBLT engine of the CL-GD5446 (QEMU's `-vga cirrus`, so
the whole path is tested in CI), the CL-GD5430/5434/5436 and the
CL-GD7548 of the Libretto 20CT. Found by PCI id (vendor 1013h, devices
00B8h, 00ACh, 00A8h, 00A0h, 0038h); the frame buffer is BAR 0.

The engine is programmed through the graphics controller registers
(GR20-GR39 through port 3CEh, one `OUTW` per register), which the whole
family has; memory-mapped I/O would take away the last 256 bytes of the
frame buffer or the B8000h window, which DOS programs in windows may
still write, so it is not used.

| | 5436, 5446 | 5430, 5434, 7548 |
|---|---|---|
| fills | solid fill mode (GR33 bit 2), 8/16/24/32 bpp | an 8x8 pattern of ones expanded in the foreground colour, 8/16 bpp; the pattern takes the last 64 bytes of the video memory |
| copies | any depth (byte wide), both directions | the same |
| source colour key | 8 and 16 bpp (GR34-35) | not used |
| text | bits in the video memory expanded to two colours, 8 and 16 bpp; without the background: the transparent mode | the same, with the background colour set to the one GR34-35 leave out |

Limits: 8192 bytes per row, 2048 rows, pitches below 8192, 4 MiB of
address. `W98RW_ACCEL=compat` makes a 5446 use the older chips' subset,
so CI tests that path too. Whether the 7548 has everything the 5430
subset assumes is still to be checked on the Libretto 20CT
([Chip driver tests](../testing/drivers.md#chip-drivers-on-the-laptops)).

## Text

GDI32 puts a string together in the processor's memory, a bit for a pixel
([textrows.inc](../../w32/gdi32/draw/textrows.inc)), at most 992 pixels wide
and 32 rows high at a time. `accel_expand` copies these bits behind the part
of the video memory that DirectDraw may use (4 KiB are kept for it and for
the start-up check) and has the chip give them the text's colours, with the
background in the same pass or without one. So the processor writes a 1/8
of the pixels, reads none back from the video memory, and a string's
background is never on the screen without its text. Text that lies wholly in one
visible rectangle, as most does, takes a shorter way there (`text_plain`), and up to 32 pixels wide
a shorter one still (`plain_short`).

Where there is no such chip (another one, a bitmap, `W98RW_ACCEL=0`), the
same bits become whole dwords with the CPU if the background is drawn too;
text without a background goes character by character as before, and so
does everything with a Windows 98 display driver, underlined text, text at
an angle and characters above 255 pixels. The pixels are the same on every
way: STRINGS ([strings.c](../../tests/strings.c)).

## A DOS program on the screen

While a DOS VM has the screen, the kernel points the desktop's frame
buffer at a scratch page, but the blitter writes video memory directly.
So before USER32 hands the screen over it calls GDI32's
`W98RW_GdiScreenAway`: the accelerator finishes what it has queued, the
hardware cursor is hidden, and GDI draws (into the scratch page) with
the CPU until `W98RW_GdiRestoreMode` brings the desktop back. Without
it, a window repainting under a full-screen game draws rectangles over
the game's picture.

## The start-up check

Before the first blit (and before DirectDraw gets the accelerator), with
the desktop's graphics mode set, `accel.c` makes the chip fill, copy,
copy with a source key and draw text with 16-bit pixels in the last 4 KiB of
the memory it reaches, and reads them back. What does not come out as it should is not
used, and the log says so (`gdi: <chip>: fills do not work`, `copies do
not work`, `no source colour key`, `no text`). So a chip that differs from what its
driver expects falls back to the CPU instead of drawing garbage; for the
chips we have no emulator for, that is the first line of defence.

## ATI Radeon

`radeon.c`: the 2D engine of the Radeon R100 family: the Radeon (R100),
the Radeon 7000/VE (RV100, QEMU's `ati-vga` model `rv100`, so it is
tested in CI), the Radeon 7500 (RV200) and the Mobility M6 and M7 (the
VAIO PCG-C1MW and the Flybook A33i have an M6). Its registers are
memory-mapped (PCI BAR 2), mapped uncached with the kernel's 40Ch.

| | |
|---|---|
| fills | 8, 16, 32 bpp (the engine has no 24-bit fill) |
| copies | any depth (as bytes), both directions |
| source colour key | 8, 16, 32 bpp (`CLR_CMP_CNTL`), where the start-up check passes |
| limits | pitches that are multiples of 64 bytes up to 16,320; 16,383 pixels a side |

Offsets in the engine are in 1 KiB units, so a rectangle is given as (x,
y) from the 1 KiB boundary below it. QEMU has no colour compare, so in CI
the start-up check (below) takes the source key away and keyed copies go
to the CPU.

QEMU's VGA BIOS for this card has no 8-bit VBE modes, so GDI32 starts the
desktop at 16 bits there, and it clears the frame buffer with the BIOS
block move (INT 15h AH=87h), which V86 code cannot do: the kernel does
it (`kernel/v86.c`), for the first megabyte and device memory only.
`ati.img` runs ACCTEST (the accelerator against the CPU at 8 to 32 bpp,
and GDI on the 16-bit desktop) and D3DTEST on it.

## ATI Mach64 (Rage Pro, Rage Mobility)

`mach64.c`: the 2D engine of the Mach64 GT family: the 3D Rage Pro, Rage
LT Pro, Rage XL and Rage Mobility M1/P/L (the VAIO PCG-C1VP and
PCG-Z505LE have a Rage Mobility M1). The registers are memory-mapped: in
the auxiliary register aperture (PCI BAR 2) where the card has one, else
in the last kilobyte of the first 8 MiB of the frame buffer aperture.
The driver resets the engine (`GEN_TEST_CNTL`) and sets the scissors,
the write mask and no colour compare once, then programs each blit
whole.

| | |
|---|---|
| fills | 8, 16, 32 bpp (24 would need the engine's rotation) |
| copies | any depth (as bytes), both directions |
| source colour key | 8, 16, 32 bpp (`CLR_CMP_CNTL`, function "equal" on the source) |
| limits | pitches that are multiples of 8 pixels; 8,176 bytes wide; the first 8 MiB |

No emulator in CI has these chips. The host test `chiptest` (`make
hosttest`) runs the driver against a model of the blitter written from
the same register descriptions, pixel by pixel in the order the chip
walks a rectangle, and compares with the CPU: that checks the driver's
arithmetic (offsets, pitches, coordinates, the direction of overlapping
copies, the key). Whether the chip agrees, the start-up check finds on
the laptop ([Chip driver tests](../testing/drivers.md#chip-drivers-on-the-laptops)).

## C&T HiQV (65550, 69000)

`ct.c`: the BitBLT engine of the Chips and Technologies HiQV chips: the
65550 (Libretto 70CT), 65554, 65555, 68554, 69000 and 69030. Its
registers are memory-mapped 4 MiB after the start of the frame buffer
(PCI BAR 0 + 400000h) and are only written: some chips before the 69000
lock up when they are read, so those report busy through the extension
register XR20 (ports 3D6h/3D7h), which also holds the engine's depth. The
driver sets that depth for each blit: the pixels' for a fill or a keyed
copy, 8 bpp for a plain copy, which it does as bytes.

| | |
|---|---|
| fills | 8, 16 bpp (a solid pattern in the foreground colour) |
| copies | any depth (as bytes), both directions |
| source colour key | 8, 16 bpp; overlapping keyed copies that must run backwards go to the CPU |
| limits | 65,535 bytes wide and high, pitches up to 65,535 bytes; the first 8 MiB |

## NeoMagic (NM2200)

`neomagic.c`: the BitBLT engine of the NeoMagic MagicMedia chips: the
NM2200 (VAIO PCG-C1X), NM2230, NM2360 and NM2380. The registers are
memory-mapped at PCI BAR 1, after the extended registers are unlocked
(GR09 = 26h); the engine takes linear byte addresses, one pitch for both
sides and widths in pixels. X.org's driver found that it copies some
rectangles wider than 64 pixels wrong near the ends of the lines, so
copies are done in strips of 64 pixels, in the order that reads each
strip before another overwrites it.

| | |
|---|---|
| fills | 8, 16 bpp |
| copies | 8, 16 bpp; 24 bpp as bytes; both directions; the same pitch on both sides |
| source colour key | 8, 16 bpp (`SRC_TRANS`: whether the engine compares colour sources too, the start-up check finds out) |
| limits | 65,535 pixels wide and high, pitches up to 65,535 bytes |

`chiptest` has models of both engines too, and checks the ports and
registers each driver leaves (XR20's depth, GR09's unlock, NeoMagic's
strips of at most 64 pixels).

## Speed

CI runs `video.img` on QEMU's 5446 (`scripts/test-qemu.sh`, 486 and
Pentium III profiles): GUITEST, DXTEST and D3DTEST with the chip driver,
GUITEST and DXTEST as the older chips, and DXTEST on the HEL.

DXTEST on the Pentium MMX profile with the benchmark's deterministic
clock (`-icount shift=3`, 125 million instructions per second), 640x480
at 16 bits:

| | HEL (`W98RW_DDHAL=0`) | 5446 |
|---|---:|---:|
| fills of the back buffer | 816/s | 70,000/s |
| whole-screen copies from video memory | 540/s | 95,000/s |
| 32x32 keyed sprites from video memory | 15,600/s | 134,000/s |
| 32x32 keyed sprites, older chips' subset (no key: the CPU) | 15,600/s | 15,300/s |

QEMU does a blit at once and counts no time for it, so the right column
is the cost of programming the blitter only; on a real chip the blit
itself takes time as well (numbers from real hardware are still to be
measured). The left column is the real cost of the same work with the CPU on
that profile.

GDI on the same card (`make bench`, Pentium MMX profile): creating,
painting and closing a window 0.94 to 0.71 ms, a program that opens a
window 2.89 to 2.52 ms, FM.EXE until it is ready 12.2 to 11.8 ms.

## Hardware cursor

Where the chip driver has a hardware cursor (`cur_load` and `cur_set` in
`struct accel_ops`), GDI32's mouse arrow is drawn by the chip, not into
the screen: GDI no longer hides it before each drawing and puts it back
after (`cursor_hide` has nothing to do), and moving it is two register
writes. The image is a Windows cursor, 32x32 AND and XOR masks, which
the chip file turns into its own format in 1 KiB of the card's memory
(`cur_off`); `accel.c` keeps the blitter and DirectDraw below it. A
cursor partly off the left or top edge is loaded again shifted (the chips
take only positions from 0). After a mode change the image and the
registers are set again, and while DirectDraw has the display the cursor
is hidden, as GDI's own was. `W98RW_HWCURSOR=0` makes GDI draw it itself.

| Chip | Registers | Image |
|---|---|---|
| Cirrus Logic | SR10-SR13 (sequencer), the cursor colours in the DAC's two hidden entries (SR12 bit 1) | 32x32: two planes of 128 bytes, at the memory's end - 16 KiB + SR13 x 256 (we take 2 KiB below the end) |
| ATI Radeon | `CRTC_GEN_CNTL` bit 16, `CUR_OFFSET`, `CUR_HORZ_VERT_POSN`, `CUR_CLR0/1` | 64x64: rows of 8 bytes AND, 8 bytes XOR (16 KiB below the end, or below the 64 MiB GDI32 maps) |
| ATI Mach64 (Rage Pro, Rage Mobility) | `GEN_TEST_CNTL` bit 7, `CUR_OFFSET` (8-byte units), `CUR_HORZ_VERT_POSN`, `CUR_CLR0/1` | 64x64, 2 bits a pixel, the leftmost pixel in bits 0-1: AND << 1 \| XOR (4 KiB below the end, clear of the register block at the end of an 8 MiB card) |
| C&T HiQV | XRA0 (5 shown), XRA2-A3 address, XRA4-A7 position; colours in DAC entries 4 and 5 (XR80 bit 0) | 64x64, as the Radeon's (1 KiB below the end) |
| NeoMagic | MMIO 1000h-1014h: control, x, y, colours, address in KiB | 64x64, two planes a row: NOT (AND XOR XOR), NOT AND (1 KiB below the end); not on a stretched panel (GR25), where GDI draws it |

The Mach64, C&T and NeoMagic chips have no emulator: `chiptest` loads
random cursors through their files and reads the images back the way
each chip reads them (from the X.org and Linux drivers' descriptions),
with the registers left behind. NeoMagic's fourth pixel value (inverted)
is not used by X.org and is our assumption; the arrow does not use it.

In CI, ACCTEST shows the arrow over a blue square on QEMU's Cirrus card
and on its Radeon (`guest_hwcursor=true`, so that QEMU draws the cursor
into the screen instead of handing it to the host's window), and
`scripts/cursorshot.py` takes a screenshot through the monitor and checks
every pixel of the 32x32 square. QEMU never draws a chip's cursor into
the video memory, so the screenshot is the only place to see it.

## Video overlays

Where the chip has a video overlay (`ovl_set` in `struct accel_ops`;
`overlay` and the `ovl_*` limits in `struct w98rw_accel`), DirectDraw's
overlay surfaces ([ddraw.md](ddraw.md#overlays)) are shown by it: a
YUY2 or UYVY picture in the card's memory, scaled by the chip onto the
screen where the screen has the colour key, without touching the
screen's pixels. DDRAW's chip driver (`hal.c`) clips the overlay to the
screen (which part of the source stays visible, the scale as source
pixels per screen pixel in 16.16) and GDI32 checks that the picture lies
in the card's memory and within the chip's limits before the chip file
writes the registers. One overlay at a time; it is hidden when its
surface goes, on a mode change and when the program ends.
`W98RW_OVERLAY=0` turns the chips' overlays off.

| Chip | Formats | Scaling | Registers |
|---|---|---|---|
| ATI Mach64 (Rage Pro, Rage Mobility) | YUY2, UYVY; 720 pixels wide (768 on the Rage Pro and LT Pro) | 2:1 down to 16:1 up | the scaler in register block 1: `OVERLAY_Y_X_START/END`, `OVERLAY_SCALE_INC` (4.12, x shifted by the PLL's `ECP_DIV`), `SCALER_BUF0_OFFSET`, `SCALER_BUF_PITCH`, `VIDEO_FORMAT`, `OVERLAY_KEY_CNTL` (with or without the key), the filter coefficients the free drivers use |
| NeoMagic (NM2200 and later) | YUY2; 1024 pixels wide | up only, to 16:1 | GRB0-GRC7 (graphics controller): the window, offset, pitch, 4.12 scales, the key as red, green and blue; always through the key, at 15 bpp and more, not on a stretched panel |
| C&T HiQV (65550, 69000) | YUY2; 1024 pixels wide | up only, to 8:1 (the zoom in 1/256, 1/64 on the first 65550s) | the multimedia engine's MR registers (3D2h/3D3h) with XRD0 bit 4: buffer addresses, line length, the window counted from the panel's or CRTC's "skew" (FR20-FR36 or CR00-CR11), zoom, the key and its ignored low bits; always through the key |
| ATI Radeon (R100, RV100, RV200, M6, M7) | YUY2, UYVY; 1528 pixels wide | 4:1 down (pixels skipped by `OV0_STEP_BY` past 2:1) to 16:1 up | the overlay scaler OV0 (`OV0_Y_X_START/END` with x + 8, `OV0_H_INC` 4.12 shifted by the PLL's ECP divider, `OV0_V_INC` 12.20, `OV0_VID_BUF*_BASE_ADRS` from `OV0_BASE_ADDR`, the first pixel within 16 bytes in `OV0_P1/P2/P3_X_START_END`, `OV0_GRAPHICS_KEY_CLR_LOW/HIGH`, `OV0_KEY_CNTL` with or without the key), locked by `OV0_REG_LOAD_CNTL` while written; set up once with X.org's YUV matrix, gamma 1.0 and its shrinking filter (every tenth row of its table). Only when the registers hold what is written: QEMU's `ati-vga` has no overlay |
| Cirrus Logic | not yet | | |

The registers come from the X.org drivers' Xv code (`atimach64xv.c`,
`neo_video.c`, `ct_video.c` with the skew from `ct_driver.c`, and
`radeon_video.c` of xf86-video-ati 6.14, whose later versions dropped
it) as descriptions of the hardware. No emulator has these
overlays: `chiptest` shows random pictures, places and scales through
the chip files and reads them back from the modelled registers; in CI
DirectDraw's side runs on the CPU's stand-in (`W98RW_DDOVERLAY=soft`,
OVLTEST on `video.img`). What only the laptops can tell: whether the
picture is where it should be on the panel (a mode smaller than a C&T
panel and centred on it would need the centring added; the NeoMagic
refuses stretched panels), and the colours.

## Kernel services

A chip driver runs in ring 3 and asks the kernel (`kernel/kdrv.c`, the
vendor entry of INT 2Fh AX=168Ah "W98RW") for what it cannot do there:

| | |
|---|---|
| 403h, 404h, 405h | take an IRQ with a short acknowledge program, give it back, read its counter. Besides port reads and writes the program can read and write a 64 KiB window of memory-mapped registers (EDX = its physical address): op 7 reads a dword, 8 writes one, 9 writes back what it read (status registers cleared by writing ones), 10 writes the value read at one offset to another (read the status, write it to the acknowledge register). The counter is also on the scheduler's read-only hint page (31Ch): KERNEL32's `W98RW_IrqCountAddr` gives its address, and WINMM reads it there without a call |
| 40Ch | map device memory: EBX = physical address, ECX = size, EDX = 0 uncached, 1 write combining, 2 the default caching; returns EBX = linear address in the shared arena (every process sees it) and ECX = the caching it got |
| 40Dh | physically contiguous memory for a bus master: ECX = size (at most 4 MiB), EDX = the highest address the device reaches (0: 4 GiB); returns EBX = linear address, ECX = physical address, zeroed |
| 40Eh | free what 40Ch or 40Dh gave |

Write combining uses the PAT where the CPU has one (Pentium III, Pentium M
and later): the kernel makes entry 1 write combining the first time a
driver asks, so only pages asked for it get it. Without a PAT (Pentium
Pro, Pentium II) it takes variable MTRRs, one for each aligned power of two
in the range. With neither (486, Pentium, Pentium MMX), or with too few
free MTRRs, the memory
is mapped uncached and 40Ch says so.

KDRVTEST checks all of it in CI: the Cirrus card's frame buffer in the
three cachings, and on the Pentium III profile QEMU's `edu` test device
(an interrupt it raises, acknowledged by the kernel through its registers,
and 4 KiB copied by its DMA engine into the device and back).

## Limits of the built-in path

- Video overlays on the Cirrus chips.
- Cursors other than the arrow (USER32's `SetCursor` shapes).
- [Text by the chip](#text) on chips other than the Cirrus ones.

Check these capabilities through installed Windows 98 drivers.
[Hardware 3D](plan.md#dx-7-hardware-3d) works in part, through the
installed driver's own [Direct3D HAL](d3d.md#display-driver-hal), not
through these chip drivers.
