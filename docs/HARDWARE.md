# Test hardware

| # | Laptop | Processor | RAM | Video | Sound | Tier |
|---|---|---|---|---|---|---|
| 1 | Toshiba Libretto 20CT | AMD 486 DX4 75 | 20 MB | Cirrus Logic CL-GD7548 | none | main |
| 2 | Toshiba Libretto 70CT | Pentium MMX 120 (166) | 32 MB | C&T F65550 | Yamaha YMF711 | main |
| 4 | Sony VAIO PCG-C1X | Pentium MMX 266 | 64 MB | NeoMagic NM2200 | ESS ES1879 | main |
| 7 | Sony VAIO PCG-Z505LE | Pentium III 650 | 64 MB | ATI Rage Mobility M1 | Yamaha YMF744 | main |
| 5 | Sony VAIO PCG-C1VP | Crusoe TM5600 667 | 128 MB | ATI Rage Mobility M1 | Yamaha YMF754 | main, real hardware only |
| 6 | Sony VAIO PCG-C1MW | Crusoe TM5800 867 | 256 MB | ATI Mobility Radeon M6 | Yamaha YMF753 | main, real hardware only |
| 13 | Dialogue Flybook A33i | Crusoe TM5800 1 GHz | 512 MB | ATI Mobility Radeon M6 | ALi AC'97 | main, real hardware only |
| 3 | Toshiba Libretto U100 | Pentium M 753 | 1 GB | Intel Extreme Graphics 2 | AD1981B | secondary |
| 12 | HP Compaq tc1100 | Pentium M ULV | 512 MB | GeForce4 420 Go | Conexant CX20468 | secondary |
| 8 | Sony VAIO VGN-UX50 | Core Solo U1300 | 512 MB | Intel GMA 950 | Realtek ALC262 | secondary |
| 11 | Fujitsu LOOX U50X/V | Intel A110 | 1 GB | Intel GMA 950 | Realtek ALC262 | secondary |
| 9 | Sony VAIO VGN-TT2WRN | Core 2 Duo SU9400 | 4 GB | Intel GMA 4500MHD | Realtek HDA | secondary |
| 10 | Sony VAIO P VPCP11S1R | Atom Z540 | 2 GB | Intel GMA 500 | Realtek ALC275 | secondary |
| 14 | Apple iBook G4 | PowerPC G4 | 512 MB | Radeon 9550 | Apple I2S | out of scope (not x86) |

**Builds** ([BUILD.md](BUILD.md)): the 486 build for #1 (it runs on all
of them), the Pentium MMX build for #2 and #4, the Pentium II/Crusoe
build for #7, #5, #6, #13 and the secondary tier.

**Main tier:** 486 to Pentium III and Transmeta Crusoe. The Libretto 20CT
(486, 20 MB, no sound) sets the lower bound for speed and memory. What
starts with less: [LOW-MEMORY.md](LOW-MEMORY.md).

**Secondary tier:** the processors run the same code, but there are no
good Windows 98 VxDs for ACPI, SATA, USB 2.0 and HD Audio; they come
after the main tier ([Stage 7](plan/hardware.md)).

86Box emulates neither the Crusoe nor these laptops. The profiles in
`86box/` ([../86box/README.md](../86box/README.md)) use machines with the
same generation of processor and chipset and the closest video and sound
cards. The automatic QEMU profiles in `scripts/test-qemu.sh` match only
the processor class and the amount of memory. Which chips get which
DirectX level: [directx/hardware.md](directx/hardware.md). The emulated
ATI cards nearest to the M1 and M6, with their IDs and drivers:
[ATI.md](ATI.md).
