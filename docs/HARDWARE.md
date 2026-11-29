# Test hardware

| # | Laptop | CPU | RAM | Video | Sound | Tier |
|---|---|---|---|---|---|---|
| 1 | Toshiba Libretto 20CT | AMD 486 DX4 75 | 20 MB | Cirrus Logic CL-GD7548 | none | core |
| 2 | Toshiba Libretto 70CT | Pentium MMX 120 (166) | 32 MB | C&T F65550 | Yamaha YMF711 | core |
| 4 | Sony VAIO PCG-C1X | Pentium MMX 266 | 64 MB | NeoMagic NM2200 | ESS ES1879 | core |
| 7 | Sony VAIO PCG-Z505LE | Pentium III 650 | 64 MB | ATI Rage Mobility M1 | Yamaha YMF744 | core |
| 5 | Sony VAIO PCG-C1VP | Crusoe TM5600 667 | 128 MB | ATI Rage Mobility M1 | Yamaha YMF754 | core, real hardware only |
| 6 | Sony VAIO PCG-C1MW | Crusoe TM5800 867 | 256 MB | ATI Mobility Radeon M6 | Yamaha YMF753 | core, real hardware only |
| 13 | Dialogue Flybook A33i | Crusoe TM5800 1 GHz | 512 MB | ATI Mobility Radeon M6 | ALi AC'97 | core, real hardware only |
| 3 | Toshiba Libretto U100 | Pentium M 753 | 1 GB | Intel Extreme Graphics 2 | AD1981B | stretch |
| 12 | HP Compaq tc1100 | Pentium M ULV | 512 MB | GeForce4 420 Go | Conexant CX20468 | stretch |
| 8 | Sony VAIO VGN-UX50 | Core Solo U1300 | 512 MB | Intel GMA 950 | Realtek ALC262 | stretch |
| 11 | Fujitsu LOOX U50X/V | Intel A110 | 1 GB | Intel GMA 950 | Realtek ALC262 | stretch |
| 9 | Sony VAIO VGN-TT2WRN | Core 2 Duo SU9400 | 4 GB | Intel GMA 4500MHD | Realtek HDA | stretch |
| 10 | Sony VAIO P VPCP11S1R | Atom Z540 | 2 GB | Intel GMA 500 | Realtek ALC275 | stretch |
| 14 | Apple iBook G4 | PowerPC G4 | 512 MB | Radeon 9550 | Apple I2S | out of scope (not x86) |

Core: 486 to Pentium III class plus Transmeta Crusoe. The Libretto 20CT
(486, 20 MB, no sound) sets the floor for speed and memory.

Stretch: the CPUs run the same code, but ACPI, SATA, USB 2.0 and HD Audio
have no good Windows 98 VxDs; postponed to step 4.

86Box does not emulate the Crusoe or these exact laptops. The 86Box
profiles in `86box/` use machines of the same CPU and chipset generation and the
closest emulated video and sound; the automated QEMU profiles in `scripts/test-qemu.sh` cover only
CPU class and RAM size.
