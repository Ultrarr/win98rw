# Video and sound hardware for DirectX

The chips of the test laptops ([HARDWARE.md](../HARDWARE.md)), what
DirectX level each can reach, what our drivers must do for them, and how
to test them without the laptop. Register-level sources are listed for
the implementer; vendor datasheets are preferred where they exist.

Facts that come from memory and need checking against a datasheet, a
driver or the hardware are marked **(verify)**. What our drivers do with
these chips today is in [hal.md](hal.md) (video) and
[dsound.md](dsound.md) (sound).

## 1. Video

### Summary

| Laptop (tier) | Chip | VRAM | 2D blitter | Overlay (YUV) | 3D | Best DirectX level | Public register sources |
|---|---|---|---|---|---|---|---|
| Libretto 20CT (core) | Cirrus CL-GD7548 | 1 MB | yes | yes **(verify)** | no | DirectDraw HAL, D3D software only | Cirrus 754x databook **(verify availability)**, X.Org `cirrus` driver (alp) **(verify 7548 support)** |
| Libretto 70CT (core) | C&T F65550 | 1 MB **(verify, 2 MB on some models)** | yes (HiQV) | yes | no | DirectDraw HAL | C&T 65550 databook, X.Org `chips` driver |
| VAIO C1X (core) | NeoMagic NM2200 (MagicMedia 256AV) | 2.5 MB | yes | yes | no | DirectDraw HAL | X.Org `neomagic` driver, Linux `neofb` |
| VAIO Z505LE, C1VP (core) | ATI Rage Mobility M1 (Mach64 core with Rage Pro 3D) | 8 MB | yes | yes | Rage Pro: 1 texture, bilinear, mipmaps, fog, alpha, 16-bit Z, triangle setup | Direct3D HAL DX6 DDI (no T&L), DX8/9 with software vertex processing and no pixel shaders | X.Org `ati`/`mach64` driver, Mesa `mach64` DRI driver (Mesa 7.x), Linux `atyfb`, Utah-GLX |
| VAIO C1MW, Flybook A33i (core) | ATI Mobility Radeon M6 (RV100) | 8 MB / 16 MB | yes | yes | DX7 class: multitexture (2 or 3 units **(verify)**), DOT3, cube maps, EMBM, 24-bit Z + 8-bit stencil, **no T&L unit** (RV100 lacks TCL) | Direct3D HAL DX7 DDI without T&L | Mesa `r100` (classic `radeon` driver, Mesa "amber" branch), Linux `radeon` DRM, X.Org `radeon` |
| HP tc1100 (stretch) | NVIDIA GeForce4 420 Go (NV17M) | 32 MB | yes | yes | DX7 class with hardware T&L, 2 textures, register combiners (no D3D pixel shaders) | DX7 DDI with T&L | nouveau (envytools/rnndb documentation, `nouveau_vieux` in Mesa amber) |
| Libretto U100 (stretch) | Intel Extreme Graphics 2 (855GM) | shared | yes | yes | DX7 class, no T&L | DX7 DDI | Mesa `i830` classic driver (amber), Linux `i915`, Intel PRM **(verify which volumes are public)** |
| VGN-UX50, LOOX U50X (stretch) | Intel GMA 950 (945GM) | shared | yes | yes | Pixel shaders 2.0, no hardware vertex shaders | DX9 SM2 with software vertex processing | Intel 945 PRM, Mesa `i915` |
| VGN-TT (stretch) | Intel GMA 4500MHD | shared | | | DX10 hardware | as GMA 950 at most | Intel G45 PRM |
| VAIO P (stretch) | Intel GMA 500 (PowerVR SGX) | shared | | | no public documentation | VBE only | none |

### Per chip notes

**Cirrus CL-GD7548 (Libretto 20CT).** The floor of the project: 486 DX4
75, 20 MB, 1 MB video memory. Targets: DirectDraw 640x480x8 and
320x200/240 (Mode X and linear 8 bpp) with a fast HEL; the BitBLT engine
for video-to-video blits, colour fills and transparent blits, which
frees the CPU. The 754x family is described as register compatible with
the desktop 543x/5446 BitBLT engine **(verify)**; if so, one Cirrus driver
serves the laptop and QEMU's `cirrus-vga` (5446). The VBE BIOS of the
laptop may not offer a linear frame buffer **(verify on the hardware)**:
then our driver either enables the chip's linear aperture itself (from
the register documentation) or uses banked access with VFLATD-style page
fault banking in the kernel. No software Direct3D on this machine (a 486
cannot run Direct3D games at playable speed); `GetCaps` reports no 3D.

**C&T F65550 (Libretto 70CT).** HiQV family: BitBLT with colour expansion
and transparency, hardware cursor, a video overlay with YUV scaling (MPEG
playback). Same driver family as the 65554, 69000 and 69030; 86Box
emulates the 69000 (used in our 70CT profile), which makes it the test
vehicle **(verify that 86Box emulates the HiQV blitter)**. 1 MB limits
640x480x16 to a single page; flipping in 16 bpp needs a system memory back
buffer and a fast copy, which is the HEL's job.

**NeoMagic NM2200 (VAIO C1X).** 128-bit memory-integrated chip with a
blitter and video overlay; no 3D. The C1X's odd 1024x480 panel is a real
display mode that games will not ask for; full-screen modes are centred
or stretched by the chip **(verify the panel stretching registers)**.
Pentium MMX 266: this machine can run DirectX 5/6 games with the software
rasterizer at low resolution, so the MMX rasterizer matters here. Not
emulated by QEMU or 86Box: register work is tested on the real laptop only
(the 86Box profile uses a Cirrus 5446 instead).

**ATI Rage Mobility M1 (VAIO Z505LE, C1VP).** The first real Direct3D
target and the most important 3D chip of the collection (two core
laptops). Mach64 2D engine plus the Rage Pro 3D engine: one texture per
pass (multitexture through multiple passes), perspective-correct texture
mapping, bilinear and trilinear **(verify)** filtering, mipmapping, fog,
alpha blending, specular, 16-bit Z (no stencil), texture formats 8-bit
palettized, 16-bit (565, 1555, 4444) and 32-bit, triangle setup in
hardware, a command FIFO and bus-mastered command buffers. DX6 DDI
without T&L. The Mesa `mach64` DRI driver (removed from Mesa in 2011,
MIT) shows how the 3D engine is programmed, including the bus-master
DMA path. 86Box emulates a desktop Rage Pro (`mach64_ragepro`) for 2D
**(verify whether the 3D engine is emulated)**; the C1VP is a Crusoe and
real hardware only.

**ATI Mobility Radeon M6 (VAIO C1MW, Flybook A33i).** DX7 class, the
best 3D chip of the core set, but with no hardware T&L (RV100 has no TCL
unit, unlike the desktop Radeon 7200), so the CPU (Crusoe TM5800) does all
vertex work. Command processor with ring buffer and indirect buffers
(needs a microcode upload for the CP **(verify: the R100 CP microcode is
in Linux firmware under a redistributable licence?)**); without the CP,
registers can be written through MMIO directly (slower, simpler; good for
the first version). Both laptops are Crusoe: real hardware only.

**GeForce4 420 Go, Intel 855GM, GMA 950 (stretch).** Planned after the
core chips. The GeForce4 Go is the only chip of the collection with
hardware T&L that fits Windows 98's period. The GMA 950 is the only one
with pixel shaders 2.0. NVIDIA and Intel documentation came late or only
partly; nouveau and Mesa are the main sources.

### Generic paths, no chip driver

- **VBE 2.0+ linear frame buffer.** What GDI32 uses on a chip without a
  driver of ours. Enough for
  a complete DirectDraw HEL: mode set through VBE 4F02h, `Lock` on the
  linear frame buffer, flipping with VBE 4F07h (set display start, with
  the "wait for vertical retrace" subfunction 80h) when the BIOS supports
  it, otherwise copy-to-front ("blt-flip").
- **VBE 1.2 banked.** GDI and DirectDraw share a linear page in RAM.
  The driver copies changed rows through writable window A at A0000h
  (64 KiB with a granularity that divides 64 KiB). It sets the mode
  with VBE 4F02h without the linear bit and selects banks with 4F05h.
  DirectDraw reports one visible page and flips by copying. On the
  GD5429 in 86Box, a full 640x480x8 frame uses five windows with
  positions 0, 16, 32, 48 and 64 in units of 4 KiB.
- **VGA.** Mode 13h and Mode X (planar 320x200/240/400) for `DDSCL_ALLOWMODEX`
  games; Mode X flipping by changing the start address, all through
  standard VGA registers.
- **Vertical blank.** VGA input status register 1 (3DAh, bit 3) works on
  every chip; good enough for `WaitForVerticalBlank` and flip timing.

## 2. Sound

| Laptop | Chip | Bus | Interfaces | DirectSound | Sources | Emulated by |
|---|---|---|---|---|---|---|
| Libretto 20CT | none (PC speaker) | | | DirectSound plays on the PC speaker: 8-bit mono up to 18.6 kHz by pulse width (`kernel/pcspk.c`, `w32/winmm/spk.c`) | | |
| Libretto 70CT | Yamaha YMF711 (OPL3-SA2) | ISA PnP | WSS codec (AD1848/CS4231 compatible), SB Pro, OPL3, MPU-401 | software mixing into the WSS DMA buffer, 16-bit stereo | Linux `opl3sa2`, `cs4231`/`wss` drivers | QEMU `cs4231a` (WSS), 86Box `ymf719` |
| VAIO C1X | ESS ES1879 | ISA PnP | SB Pro, ESS extended 16-bit mode, ESFM (OPL3 compatible), MPU-401 | software mixing, 16-bit through the ESS mode | Linux `es18xx` | 86Box `ess_es1869` (close relative) |
| VAIO Z505LE, C1VP, C1MW | Yamaha YMF744 / YMF754 / YMF753 (DS-XG / DS-1E) | PCI | Native PCI (bus master, many hardware voices with per-voice volume, pan and rate), legacy SB Pro / OPL3 / MPU-401 block for DOS, AC'97 codec | **hardware mixing** of secondary buffers; falls back to software mixing into one voice | Linux/ALSA `ymfpci` | none (86Box profile uses SB Pro 2 for the legacy mode) |
| Flybook A33i | ALi AC'97 (M5451 or the M1535 AC'97 controller **(verify)**) | PCI | AC'97 | software mixing | ALSA `ali5451` or `intel8x0`-like **(verify)** | |
| Libretto U100, tc1100 | Intel ICH4 AC'97 + AD1981B / CX20468 | PCI | ICH AC'97 bus master | software mixing | ALSA `intel8x0`, Intel ICH datasheet | **QEMU `ac97`** (ICH AC'97) |
| UX50, LOOX, TT, VAIO P | Intel HD Audio | PCI | HDA | software mixing (stretch) | Intel HDA specification (public) | QEMU `intel-hda` |
| (emulator only) | Sound Blaster 16 | ISA | SB16 DSP 4.x, 8/16-bit DMA | software mixing | Creative's SB hardware programming guide | QEMU `sb16`, 86Box |

Notes:

- The DS-XG chips need DSP and controller **microcode** loaded at start.
  The microcode is Yamaha's; whether it may be redistributed is unclear
  **(verify the licence of the files in linux-firmware)**. If it may not,
  our driver loads it from the user's own copy of the Yamaha driver files
  at install time (never from the repository).
- The DS-XG legacy block (SB Pro/OPL3/MPU-401) must be enabled through PCI
  configuration registers by a driver; without that, DOS games have no
  sound. The native Windows 98 VxD does it; so must ours **(verify the
  registers in the datasheet or ALSA)**.
- Sound Blaster Pro compatibility gives only 8-bit mono 22 kHz or stereo
  11 kHz; our DirectSound should use the native 16-bit mode of each chip.

### 2.1 No sound card

DirectSound on a machine without a sound driver returns `DSERR_NODRIVER`
from `DirectSoundCreate`, as on Windows 98. Most games then run silently,
but some refuse to start. The one laptop without a sound chip, the
Libretto 20CT, plays through the PC speaker, so its games get a device.

## 3. Input

- **Keyboard and PS/2 mouse/touchpad/trackpoint:** all laptops; already
  handled by the kernel and USER32.
- **Game port:** none of the laptops has one built in; docking stations
  and port replicators of the era sometimes did **(verify for the
  Libretto and VAIO port replicators)**. USB joysticks need USB (stretch).
  The kernel reads the analog game port ([dinput.md](dinput.md)) for
  86Box and for desktop machines.

## 4. Testing in emulators

| What | QEMU (CI) | 86Box (manual, Egor) |
|---|---|---|
| DirectDraw HEL, all modes | `-vga std` (Bochs VBE: linear frame buffer, 8/16/24/32 bpp, display start for flipping) | any profile |
| DirectDraw HAL blits | `-vga cirrus` (CL-GD5446 BitBLT engine): our Cirrus driver, close to the 7548 | `libretto-20ct` (GD5428), `vaio-c1x` (GD5446) |
| HiQV blitter | none | `libretto-70ct` (C&T 69000) |
| Mach64/Rage Pro 2D (and 3D if emulated) | none | `vaio-z505le` (`mach64_ragepro`) |
| A 3D DDI driver in an emulator | none | Optional: 3dfx Voodoo/Banshee or S3 ViRGE emulation **(verify which have 3D emulation in current 86Box)** to test our DP2 plumbing on emulated hardware before the real Rage/Radeon |
| Mode X, VGA | any `-vga` | any profile |
| DirectSound mixer | `-device sb16`, `-device cs4231a`, `-device ac97`; output recorded with `-audiodev wav,path=...` and compared in CI | `libretto-70ct` (YMF719), `vaio-c1x` (ES1869), `vaio-z505le` (SB Pro 2) |
| DirectInput keyboard/mouse | monitor `sendkey`, `mouse_move`, `mouse_button` | by hand |
| Joystick | none (no game port in QEMU **(verify)**) | 86Box game port joysticks |
| Real speed | no (TCG) | approximate; final numbers on the laptops |

The reference Windows 98 image with DirectX 8.1 runs in the same QEMU
profiles locally to produce expected results (screenshots, recorded
sound, test logs) for the same test programs.
