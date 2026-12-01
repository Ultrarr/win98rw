# Проверочное железо

| # | Ноутбук | Процессор | ОЗУ | Видео | Звук | Ряд |
|---|---|---|---|---|---|---|
| 1 | Toshiba Libretto 20CT | AMD 486 DX4 75 | 20 МБ | Cirrus Logic CL-GD7548 | нет | основной |
| 2 | Toshiba Libretto 70CT | Pentium MMX 120 (166) | 32 МБ | C&T F65550 | Yamaha YMF711 | основной |
| 4 | Sony VAIO PCG-C1X | Pentium MMX 266 | 64 МБ | NeoMagic NM2200 | ESS ES1879 | основной |
| 7 | Sony VAIO PCG-Z505LE | Pentium III 650 | 64 МБ | ATI Rage Mobility M1 | Yamaha YMF744 | основной |
| 5 | Sony VAIO PCG-C1VP | Crusoe TM5600 667 | 128 МБ | ATI Rage Mobility M1 | Yamaha YMF754 | основной, только на железе |
| 6 | Sony VAIO PCG-C1MW | Crusoe TM5800 867 | 256 МБ | ATI Mobility Radeon M6 | Yamaha YMF753 | основной, только на железе |
| 13 | Dialogue Flybook A33i | Crusoe TM5800 1 ГГц | 512 МБ | ATI Mobility Radeon M6 | ALi AC'97 | основной, только на железе |
| 3 | Toshiba Libretto U100 | Pentium M 753 | 1 ГБ | Intel Extreme Graphics 2 | AD1981B | дополнительный |
| 12 | HP Compaq tc1100 | Pentium M ULV | 512 МБ | GeForce4 420 Go | Conexant CX20468 | дополнительный |
| 8 | Sony VAIO VGN-UX50 | Core Solo U1300 | 512 МБ | Intel GMA 950 | Realtek ALC262 | дополнительный |
| 11 | Fujitsu LOOX U50X/V | Intel A110 | 1 ГБ | Intel GMA 950 | Realtek ALC262 | дополнительный |
| 9 | Sony VAIO VGN-TT2WRN | Core 2 Duo SU9400 | 4 ГБ | Intel GMA 4500MHD | Realtek HDA | дополнительный |
| 10 | Sony VAIO P VPCP11S1R | Atom Z540 | 2 ГБ | Intel GMA 500 | Realtek ALC275 | дополнительный |
| 14 | Apple iBook G4 | PowerPC G4 | 512 МБ | Radeon 9550 | Apple I2S | вне проекта (не x86) |

**Основной ряд:** от 486 до Pentium III и Transmeta Crusoe. Libretto 20CT
(486, 20 МБ, без звука) задаёт нижнюю планку по скорости и памяти.

**Дополнительный ряд:** процессоры выполняют тот же код, но для ACPI,
SATA, USB 2.0 и HD Audio нет хороших VxD Windows 98; отложено до этапа 7
([PLAN.md](PLAN.md)).

86Box не эмулирует ни Crusoe, ни сами эти ноутбуки. Профили в `86box/`
([../86box/README.md](../86box/README.md)) берут машины того же поколения
процессора и чипсета и самые близкие видео- и звуковые карты.
Автоматические профили QEMU в `scripts/test-qemu.sh` повторяют только
класс процессора и объём памяти. Какие чипы какой уровень DirectX
получат: [directx/hardware.md](directx/hardware.md).
