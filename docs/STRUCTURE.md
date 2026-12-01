# Устройство кода

Карта репозитория: как система загружается, где какой модуль, как всё
собирается и проверяется. Статус и планы: [PLAN.md](PLAN.md).

## Как это работает

```
 DOS (FreeDOS)  ──  W98RW.COM [/T] [file.VXD ...]          loader/
                      │ проверяет CPU, A20, нет ли EMM386/HIMEM,
                      │ читает W98RW.SYS, SYSTEM.DAT, USER.DAT
                      ▼
 ядро W98RW.SYS  (кольцо 0, 0xC0100000)                     kernel/
   ├─ VM 1: тот же DOS в V86 (тождественно отображён)
   ├─ VM 2..8: DOS-машины (NEWVM, окна DOS)
   ├─ VxD: свои встроенные + загруженные из Windows 98 (LE)
   └─ хост DPMI ── один 32-битный клиент в VM 1:
                      W32RUN.COM PROG.EXE                   w32/w32run.asm
                        └─ KERNEL32.DLL ── процессы Win32  w32/
                             USER32, GDI32, ADVAPI32, MSVCRT, W16HOST
                             SHELL.EXE, FM.EXE, CONTROL.EXE, ...
```

1. `W98RW.COM` (`loader/w98rw.asm`) запускается из DOS, как `WIN.COM`:
   определяет процессор, отказывается работать под EMM386/JemmEx и
   HIMEM, включает A20, читает ядро и ульи реестра, переходит в
   защищённый режим и прыгает в ядро на 1 МиБ. Небольшая часть остаётся
   резидентной: заглушки вызовов из V86 и буфер V86MMGR.
2. Ядро включает страничную память, отображает всю физическую память с
   0xC0000000 и продолжает DOS в VM 1 в режиме V86. Программные
   прерывания и IRQ отражаются в VM; XMS, DPMI, вызовы VxD и API самого
   ядра (INT 2Fh) обрабатываются в ядре.
3. Win32-программы работают внутри одного DPMI-клиента, как в Windows 9x
   они работают внутри системной VM. `W32RUN.COM` становится этим
   клиентом и отображает наш `KERNEL32.DLL`; дальше KERNEL32 сам грузит
   программу, её DLL и дочерние процессы.

### Адресное пространство

| Диапазон | Что там |
|---|---|
| 00000000–0010FFFF | VM 1 (DOS): 1 МиБ тождественно + HMA |
| 00400000–AFFFFFFF | память Win32-процесса; у каждого процесса своя (DPMI, вендорский API 300h–304h; потоки 310h–315h, исключения 316h/317h, ожидание сообщений 318h/319h); страницы выделяются при первом обращении |
| 78000000 | MSVCRT.DLL (в памяти процесса) |
| B8000000–BFFFFFFF | общая область системных DLL, одна копия на все процессы, общая куча |
| BF700000 | W16HOST.DLL |
| BF800000 | GDI32.DLL |
| BF900000 | USER32.DLL |
| BFE80000 | ADVAPI32.DLL |
| BFF70000 | KERNEL32.DLL (стек загрузки W32RUN прямо под ним) |
| C0000000– | вся физическая память; ядро с C0100000 |

DLL, которая не помещается по своей базе, релоцируется в память процесса
и перестаёт быть общей.

## Каталоги

| Путь | Что | Язык, компилятор |
|---|---|---|
| `loader/` | `W98RW.COM`, загрузчик из DOS | NASM |
| `kernel/` | `W98RW.SYS`, ядро вместо VMM32 | C + NASM, `i686-elf-gcc`, `-march=i486` |
| `common/` | реестр (дерево, текст REGEDIT4, файлы CREG), INI; общий для ядра, Win32 и хост-утилит | C |
| `w32/` | Win32-слой: `W32RUN.COM` и системные DLL | C, `i686-w64-mingw32-gcc` |
| `w16/` | `W16HOST.DLL`: Win16-хост для родных 16-битных драйверов | C + GAS |
| `shell/` | `SHELL.EXE` и `SHELL.INI` | C (MinGW) |
| `apps/` | `FM.EXE`, `DOSPRMPT.EXE/.DLL` | C (MinGW) |
| `tools/` | системные утилиты (`CONTROL`, `DRVINST`, `NEWVM`, `W32PROBE`) и утилиты сборки (`bench/bench.py` таблица замеров, `qprof` профайлер для QEMU, `mkreg`, `mkvxd.py`, `mkres.py`, `mkcp.py` таблицы кодовых страниц, `mkfon.py` шрифты .FON) | C, NASM, Python |
| `tests/` | тестовые программы DOS и Win32, `TESTVXD.VXD`, хост-тесты, тестовые INF и реестр | NASM, C |
| `fonts/` | исходники экранных шрифтов (Terminus Font, SIL OFL 1.1), см. [NLS.md](NLS.md) | BDF |
| `scripts/` | тулчейн, QEMU, FreeDOS, образы дискет, прогон тестов, замеров и профиля (`qprof.sh`) | bash |
| `86box/` | профили 86Box для основных ноутбуков | cfg |
| `docs/` | документация, см. [README.md](README.md) | |

### kernel/

| Файл | Что делает |
|---|---|
| `entry.asm`, `main.c` | вход из загрузчика, переход в верхнюю половину, порядок инициализации |
| `cpu.c`, `pic.c`, `isr.asm` | GDT, TSS с полной картой портов, IDT; PIC на 50h; заглушки прерываний |
| `mm.c`, `heap.c` | физические страницы, таблицы страниц, куча ядра (_HeapAllocate) |
| `v86.c` | монитор V86 для VM 1: отражение INT n и IRQ |
| `vm.c` | несколько VM: память, планировщик, общий DOS, экраны, клавиатура, окна DOS для GUI (INT 2Fh AH=D9h) |
| `vpic.c`, `vtd.c`, `vdmad.c` | виртуальные PIC, таймер и DMA для каждой VM |
| `xms.c` | XMS 3.0 |
| `dpmi.c` | хост DPMI 0.9; адресные пространства процессов; эмуляция P6-инструкций; вендорский вход «W98RW» (INT 2Fh AX=168Ah) |
| `kdrv.c` | службы для драйверов в ring 3 (вендорский API 400h–40Fh): часы, линейный адрес → физический, IRQ с программой подтверждения и счётчиком |
| `le.c` | загрузчик LE (VxD) |
| `vmm.c`, `vmmint.h`, `vmmsvc.h`, `vxdcall.asm` | сервисы VMM для VxD, динамические связи INT 20h, имена сервисов для журнала, PM API |
| `vpicd.c` (03h), `vdmad.c` (04h), `v86mmgr.c` (06h), `vdd.c` (0Ah), `vxdldr.c` (27h), `configmg.c` (33h, и MMDEVLDR 44Ah) | VxD, встроенные в ядро |
| `config.c`, `regapi.c` | SYSTEM.INI и реестр для VxD; ульи SYSTEM.DAT/USER.DAT и реестр для Win32 |
| `console.c`, `lib.c` | журнал ядра (порт E9h в режиме `/T`, кольцо в памяти, `panic`), мелкая libc |

### w32/

| Каталог | Результат | Что внутри |
|---|---|---|
| `w32run.asm` | `W32RUN.COM` | становится 32-битным DPMI-клиентом, отображает KERNEL32 |
| `kernel32/` | `KERNEL32.DLL` | `k32.c` вход и вызовы DOS/DPMI; `pe.c` загрузчик PE; `proc.c` процессы и переключение; `api.c` основной API (файлы, память, модули, синхронизация, CreateProcess); `console.c` консоль; `res.c` ресурсы; `profile.c` INI; `dosvm.c` окна DOS (`W98RW_*`); `nls.c` кодовые страницы и локали |
| `msvcrt/` | `MSVCRT.DLL` | `crt.c` запуск, память, строки, математика; `stdio.c` дескрипторы, FILE, printf/scanf |
| `gdi32/` | `GDI32.DLL` | `disp.c` экран (VBE/VGA); `ddi.c` список режимов VBE и смена режимов для DirectDraw (`W98RW_Disp*`, `w32/lib/w98disp.h`); `obj.c` объекты и DC; `draw.c` рисование, текст и BitBlt; `font.c` растровые шрифты из .FON; `dib.c` DIB |
| `user32/` | `USER32.DLL` | `wnd.c` окна; `msg.c` очередь, ввод, таймеры; `ctl.c` кнопки, статики, диалоги, MessageBox; `edit.c`, `list.c`, `scroll.c`, `menu.c`; `dlg.c` шаблоны диалогов; `res.c` ресурсы; `draw.c` цвета, метрики, текст, буфер обмена |
| `ddraw/` | `DDRAW.DLL` | DirectDraw ([directx/ddraw.md](directx/ddraw.md)): `main.c` экспорты; `ddraw.c` IDirectDraw 1–7; `surface.c` поверхности 1–7; `palette.c`, `clipper.c`; `hel.c` программный драйвер в форме DDHAL; `blt.c` блиттеры 486/Pentium/MMX |
| `advapi32/` | `ADVAPI32.DLL` | Reg*A через реестр ядра |
| `winmm/` | `WINMM.DLL` | `core.c` насос карты, таймеры, заглушки; `card.c` выбор драйвера, кольцевой буфер, ISA DMA, PCI; `sb.c` Sound Blaster, ESS, DS-XG в режиме SB Pro; `wss.c` WSS-кодеки и OPL3-SA; `ac97.c` AC'97; `wave.c` waveOut с переводом формата и частоты; `mixer.c`; `midi.c` midiOut на FM и MPU-401; `fm.c` FM-синтез на OPL2/OPL3; `mstream.c` MIDI-потоки; `mciseq.c` MCI-секвенсор (.MID); `sound.c` PlaySound и mmio; `sndapi.c` карта для DSOUND (`W98RW_Snd*`) |
| `d3dim/` | `D3DIM.DLL` | Direct3D 3–7 ([directx/d3d.md](directx/d3d.md)), грузится из DDRAW, 6C000000h: `main.c` связь с DDRAW, x87-математика; `d3d.c` IDirect3D 1–7, перечисления; `device.c` устройства 1–7, состояния; `objects.c` материалы, свет, вьюпорты, вершинные буферы; `texture.c` текстуры и хэндлы; `exec.c` execute-буферы; `geom.c` преобразования, освещение, отсечение; `pipe.c` команды DP2; `rast/` программный растеризатор (`sw.c` драйвер и разбор DP2, `tri.c` треугольники, `tex.c` текстуры, `span.c` пиксельные циклы) |
| `dsound/` | `DSOUND.DLL` | `ds.c` объекты COM (устройство, буферы, 3D, уведомления); `mix.c` программный микшер; `dsound.def` ординалы |
| `regedit/` | `REGEDIT.EXE` | `regwin.c` окно; `regtext.c` .REG; `regedit.c` командная строка и текстовый режим |
| `lib/` | (в GDI32, USER32, W16HOST) | общие мелкие функции |

### w16/

`W16HOST.DLL`: `ne.c` загрузчик NE, `thunk.S` и `host.c` переходы между
32- и 16-битным кодом и селекторы, `kernel16.c` встроенный модуль KERNEL,
`dibeng.c` встроенный DIBENG. Спецификация:
[cleanroom/win16-display.md](cleanroom/win16-display.md).

## Сборка

Всё собирается в контейнере из `Dockerfile` (тулчейн:
`scripts/toolchain.sh` и `.env`, QEMU: `scripts/qemu.sh` и `.env`,
пакеты хоста: `scripts/deps.sh`). Без контейнера нужен Linux с этими
пакетами и компиляторами в `PATH`.

| Цель `make` | Что делает |
|---|---|
| `all` (по умолчанию) | все программы и образы дискет |
| `images` | `build/test.img`, `build/interactive.img` и жёсткий диск `build/hd.img` (`scripts/mkimages.sh`) |
| `test` | `all` + `hosttest` + прогон `test.img` в QEMU (`scripts/test-qemu.sh`) |
| `hosttest` | модульные тесты на хосте под ASan/UBSan |
| `clean`, `distclean` | удалить собранное (`distclean` — весь `build/`, включая FreeDOS) |

Как собираются части:

- ядро: объекты C и NASM, линковка по `kernel/kernel.ld`, `kernel.map`
  рядом;
- свои VxD (`TESTVXD.VXD`): объект ELF, линковка по `tools/vxd.ld`,
  `tools/mkvxd.py` превращает его в LE;
- Win32: MinGW с `-nostdlib`, системные DLL импортируют только друг друга,
  программы — только наши DLL; ресурсы `.rc` собирает `tools/mkres.py`;
- реестр тестовых дискет: `tests/registry/base.reg` → `tools/mkreg` →
  `SYSTEM.DAT`/`USER.DAT`, затем хостовый `drvinst` ставит
  `tests/drivers/TESTDRV.INF`;
- FreeDOS: `scripts/freedos.sh` собирает ядро из freedos-libretto
  (версия в `scripts/freedos.env`) и берёт FreeCOM.

## Тесты

`test.img` (дискета 2,88 МБ, только для QEMU) выполняет программы по очереди из `AUTOEXEC.BAT` с ключом `/T`;
каждая пишет `ИМЯ: PASS` в отладочную консоль QEMU (порт E9h) или
выключает машину с кодом ошибки. `scripts/test-qemu.sh` грузит дискету в
трёх профилях (486/20 МиБ, Pentium MMX/32 МиБ, Pentium III/64 МиБ, со
звуковой картой SB16 и IDE-диском `hd.img`: 16 МиБ, один раздел FAT16,
это C:) и проверяет, что в журнале есть все строки PASS.

| Тест | Исходник | Что проверяет |
|---|---|---|
| загрузчик | `loader/` | `RESULT: PASS`: ядро запущено |
| `V86TEST` | `tests/v86test.asm` | DOS в V86, тикает таймер, файлы DOS |
| `C:\HDTEST` | `tests/hdtest.asm` (лежит на `hd.img`) | жёсткий диск из VM 1: INT 13h (CHS и LBA) для диска и дискеты, программа с C: запускается, файлы на C: читаются и пишутся |
| `XMSTEST` | `tests/xmstest.asm` | XMS: блоки, перенос, блокировка, HMA, A20 |
| `PICTEST` | `tests/pictest.asm` | перенос базы PIC на 50h и обратно |
| `DPMITEST` | `tests/dpmitest.asm` | 32-битный DPMI-клиент: дескрипторы, память, IRQ, вызовы реального режима |
| `VMTEST` | `tests/vmtest.asm` | две VM: общий DOS, свои таймеры и текущие каталоги, переключение экрана |
| `DOSWTEST` | `tests/doswtest.asm` | окна DOS для GUI (INT 2Fh AH=D9h) |
| `VXDTEST` + `TESTVXD.VXD` | `tests/vxdtest.asm`, `tests/testvxd.asm` | сервисы VMM, V86 API, перехват INT и портов, VPICD, узел Sound Blaster в CONFIGMG, VXDLDR, семафоры, V86MMGR |
| `SBTEST`, `SBTEST /V` | `tests/sbtest.asm` | звук SB16 через DMA и IRQ, в VM 1 и в новой VM |
| `W32TEST` | `tests/w32test.c` | KERNEL32: консоль, память, файлы, модули, дочерние процессы |
| `CONTEST` | `tests/contest.c` | консоль Win32 |
| `CRTTEST` | `tests/crttest.c` | обычная программа на C через MSVCRT |
| `DRVINST /T` | `tools/drvinst/` | установка драйвера из INF |
| `GUITEST` | `tests/guitest.c`, `guitest.rc` | USER32/GDI32: окна, рисование с проверкой пикселей, сообщения, элементы, меню, ресурсы, процесс с окном |
| `DOSPRMPT /T` | `apps/dosprmpt/` | окно DOS |
| `CONTROL /T` | `tools/control/` | панель управления |
| `SHELL /T` | `shell/` | кнопки задач, Ctrl+Esc, меню «Пуск», запуск программ DOS и Win32 |
| `REGTEST` | `tests/regtest.c`, `tests/registry/REGTEST.REG` | реестр из Win32, импорт и экспорт REGEDIT |
| `REGEDIT /T` | `w32/regedit/` | окно REGEDIT |
| `W16TEST` + `W16TEST.DRV` | `tests/w16test.c`, `tests/w16drv.asm` | Win16-хост: загрузка NE, вызовы 32↔16, импорт KERNEL, рисование DIBENG |
| `DXTEST` | `tests/dxtest.c` | DirectDraw: интерфейсы, режимы, поверхности, Blt с цветовыми ключами, растяжением и отсечением, GetDC, палитры, flip, потерянные поверхности, скорость; второй прогон с `W98RW_DDCPU=pentium` |
| `D3DTEST` | `tests/d3dtest.c` | Direct3D 3–7: интерфейсы и перечисления, устройства на целях 16 и 32 бит, проверка пикселей (заливка, правило заливки, Гуро, Z, текстуры, цветовой ключ, смешивание, туман, освещение, отсечение), execute-буферы, скорость; второй прогон с `W98RW_D3DSPAN=generic` |
| `SNDTEST` | `tests/sndtest.c` | WINMM: таймеры, waveOut, PlaySound, mmio, микшер; тоны проверяет `scripts/wavcheck.py` по записи QEMU |
| `DSTEST` | `tests/dstest.c` | DirectSound: буферы, смешивание, частота, потоковая подкачка, 3D; тоны проверяет `wavcheck.py` |
| `cfgtest`, `cregtest` (хост) | `tests/host/` | дерево реестра, INI, DRVINST, файлы CREG |

`interactive.img` — та же дискета для людей: без `/T`, тесты по очереди,
затем `GUITEST` (окно остаётся открытым), `DXTEST` и `SHELL`; на 1,44 МБ
не кладутся программы, нужные только автотестам (`NLSTEST`, `CRTTEST`, `W16TEST`, `REGTEST`). Плюс `NEWVM.COM` и
`FM.EXE`. Как с ней работать: [TESTING.md](TESTING.md).

Полезное при отладке:

- `REPEAT=40 PROFILES=pentium3 bash scripts/test-qemu.sh` — ловить редкие
  зависания; `QEMU=` другой бинарник, `LOGS=` папка журналов;
- `scripts/vxd-survey.sh DIR` — прогнать каждый VxD из папки (локальная
  Windows 98) и посмотреть, какие сервисы ему не хватает;
- журнал ядра в режиме `/T` идёт в отладочную консоль QEMU
  (`-debugcon file:...`); на настоящем железе `/T` не использовать.

Переменные окружения DOS, которые читает система: `BLASTER` (узел Sound
Blaster для CONFIGMG), `W98RW_VIDEO=WxH|off` (режим GDI32),
`W98RW_P6EMU=0` (выключить эмуляцию P6-инструкций).

## CI

`.github/workflows/ci.yml`: на каждый push в `main` и каждый PR собирает
контейнер (слои компиляторов и QEMU кэшируются в GitHub Actions, первая
сборка около получаса), кэширует FreeDOS, запускает `make test` и
выкладывает артефакт `win98rw-images` (дискеты, `W98RW.COM/.SYS`,
программы, `kernel.map`, журналы тестов). Потом скачивает `bench-results`
последнего зелёного прогона `main`, запускает `scripts/bench.sh`, кладёт
таблицу против Windows 98 и прошлого прогона в summary и выкладывает
`bench-results` ([BENCH.md](BENCH.md)).
