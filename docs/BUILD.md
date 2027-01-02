# CPU builds

win98rw is built three times, once for each class of processor in the main
tier ([HARDWARE.md](HARDWARE.md)). The source is the same; the compiler
flags of the kernel, the system DLLs and the system programs differ, and
the loader of each build refuses to start on a processor that is too old
for it.

## Local tools

The [build rules](STRUCTURE.md#build) work with the toolchain on `PATH`.
See [toolchain.env](../scripts/toolchain.env) and [qemu.env](../scripts/qemu.env)
for the versions used in CI. [`mk/toolchain.mk`](../mk/toolchain.mk)
selects `i686-elf-gcc` when available and otherwise uses GCC with `-m32`.
For another compatible ELF toolchain set `CC`, `LD` and `OBJCOPY` together.
The Win32 programs still need MinGW. Use the shell and host tools required
by each recipe. A successful compile alone does not exercise a guest.

Run `make help` for the list of component, host and guest targets.
For example, `make -n CPU=pmmx build-user32` prints the commands without
building an image. Use `make CPU=pmmx test-user32` to run GUITEST in QEMU.
For manual device checks, use the [86Box profiles](testing/boot.md#the-step-by-step-disk-in-86box).

## Choosing a CPU

| Build | `make` | Output | Compiler flags | Needs | For |
|---|---|---|---|---|---|
| 486 | `make` (`CPU=486`) | `build/` | `-march=i486 -mtune=i486` | a 486 | Libretto 20CT; any supported CPU (Pentium without MMX, AMD 5x86, Cyrix) |
| Pentium MMX | `make CPU=pmmx` | `build/pmmx/` | `-march=pentium-mmx -mtune=pentium-mmx` | CPUID with MMX | Libretto 70CT, VAIO C1X; AMD K6 |
| Pentium II/Crusoe | `make CPU=p2` | `build/p2/` | `-march=pentium2 -mtune=pentium2`, string moves from 64 bytes (see below) | CPUID with MMX, CMOV and an FPU | VAIO Z505 (Pentium III), the three Crusoe laptops, the secondary tier (Pentium M, Core, Atom) |

`make cpus` builds the images of all three. `make CPU=p2 test` and
`make CPU=p2 bench` test and measure one build; the scripts take the same
`CPU=` (and `B=` for another build folder, see `scripts/cpu.sh`).

## Focused builds and tests

Run these from the repository root in the [build environment](../README.md#building-and-testing).
Use `make help` to list the targets. For example, after changing a GDI blit
you can check the following in order.

```sh
make CPU=pmmx build-gdi32     # build GDI32, MSIMG32, chip modules and probes
make CPU=pmmx check-gdi32     # run the bank and chip tests on the host
make CPU=pmmx test-gdi32      # boot a temporary disk and run GUITEST
```

`build-NAME` uses the ordinary Makefile rules for just the component and
its probes. It creates no disks. You can combine targets or name a single
output, e.g. `make CPU=pmmx build/pmmx/DDRAW.DLL`. Keep a separate output
directory per CPU when overriding `B=`.

The [top-level Makefile](../Makefile) includes the rules in [mk/](../mk/).
The `SYSTEM.DAT` and `USER.DAT` rule needs GNU Make 4.3 or later. One
invocation of `mkreg` builds both hives when either is missing.
GCC writes a `.d` file with the headers and included source fragments of
each kernel and Win32 object and guest test. The object path includes the build variant,
so `DINPUT` and `DINPUT8` can compile the same sources with different flags.
The first build still needs the generated headers declared in the rules.
After a build, use `make -n -W w32/user32/edit.c build/USER32.DLL` to see
the rebuild plan without changing a timestamp.

The [host checks](structure/tests.md#host-tests) run without a guest.
Use `make check-NAME` with any of the following names.

| Area | Names | Coverage |
|---|---|---|
| System | `kernel`, `analyzer`, `registry`, `drivers`, `setup` | Kernel heap, FAT, GCC static analysis, VFlatD, settings, disk cache, USB flush, short writes, WriteFile yields, registry hives, configuration, driver installation, Setup rollback and partition selection |
| Graphics and media | `gdi32`, `ddraw`, `sound`, `input`, `mpeg` | Banks, pixel loops, chip models, rectangular video heaps, audio mixing, joysticks and decoders |
| Tools and data | `bench`, `ci`, `settings`, `survey`, `nls`, `link` | Benchmark and VxD logs, CI summaries, [profile selection](#focused-builds-and-tests), [Control Panel options](SETTINGS.md#adding-a-switch), VxD services, code page tables and the [serial link's file transfers](W98LINK.md#tests) |

`make hosttest` runs them all. The default uses AddressSanitizer and
UndefinedBehaviorSanitizer. On a host without those runtimes, use a separate
output directory, e.g. `make B=build/plain HOSTSAN= check-input`.

`test-NAME` builds only the prerequisites in [scripts/modules.mk](../scripts/modules.mk)
and copies that list to a fresh temporary disk. A DLL left over from
another run cannot fill a gap in the list. The DOS suites need only the
FreeDOS base, the loader, kernel and probes. Windows suites share a small
runtime and the test registry. The regular images stay in place.

Most suites boot once on the matching profile and write `B/logs/test-NAME.log`.
`sound-native`, `sound-ac97` and `serial` reuse the integration runner and
write per-profile logs in `B/logs/test-NAME/`. These three use the 486 and
Pentium III profiles compatible with the build, configurable via `PROFILES`.
For example, `make test-sound-native CPU=486 PROFILES=486` boots only
the 486. `LOGS=` sets the log directory and `QEMU=` selects the emulator.
Success requires the expected markers and emulator exit status.

| Guest target | Checks |
|---|---|
| `test-kernel` | V86TEST, XMSTEST, EMSTEST and PICTEST |
| `test-vxd` | VMTEST, VXDTEST, SVCTEST, DEVTEST and DPMITEST with TESTVXD: [VMM](cleanroom/vxd-services.md#248-check) and [device services](cleanroom/configmg.md#9-check) for VxDs |
| `test-dpmi` | DPMITEST including /B and /K |
| `test-kernel32` | W32TEST, CONTEST and DBGTEST |
| `test-gdi32`, `test-user32` | GUITEST including its DOS window, with PENPROBE /C, CLRPROBE /C, HATCHPRB /C, MSIMGPRB /C, PATHPRB /C, FONTPRB /C and ROTPRB /C also run for GDI32 |
| `test-apis` | APIPROBE /C: [less common exports](testing/win32.md#less-common-exports) of KERNEL32, GDI32 and USER32, and what programs are told [without a printer and a modem](cleanroom/no-printer.md) |
| `test-dlls` | DLLPROB: [DLLs of the same name](testing/win32.md#dlls-of-the-same-name) in several folders |
| `test-user32-edit` | GUITEST /T /C:edit runs the EDIT dialog codes, Tab, Enter, typing, EN_CHANGE and caret checks |
| `test-dosloop` | DOSCYCLE: a DOS window opened and closed ten times and once more, free memory after each close and a window that still answers, then windows ended from outside; on the 486 build the machine has 8 MiB, the smallest size tested automatically ([minimum memory](LOW-MEMORY.md)) |
| `test-exit` | EXITPROB: programs with windows that end in ten ways, stack overflows among them; [only the program ends](testing/win32.md#the-end-of-a-program). STKPROBE: [a program's own stack overflow](testing/win32.md#a-programs-own-stack-overflow). GDIEND: [GDI objects a program leaves](testing/win32.md#gdi-objects-a-program-leaves) |
| `test-start` | STRTPROB: [the environment and STARTUPINFO](testing/win32.md#what-a-started-program-gets) that Win32, Win16, DOS and console programs get from the program that starts them, and what their first window does with it; CONDOS: [DOS programs of a console program](testing/dos.md#dos-programs-of-console-programs) |
| `test-ddraw` | DXTEST, windowed 16 bpp, the [frame counter](directx/framerate.md) and HALTEST on W16DISP |
| `test-ddraw-hal` | HALTEST on W16DISP, W16BANK, W16RECT and W16HIGH including offscreen memory, the VGA bank reserved by TESTVXD (`/B /A`), desktop return, a second program that changes the mode (`/2`) and gamma |
| `test-d3d` | D3DTEST, D3D8TEST, D3D9TEST and RMTEST on the VBE desktop, then the first three on W16H555, whose screen has [another 16-bit format than its mode list](directx/d3d8.md#the-two-16-bit-formats) and no mode of 32 bits |
| `test-opengl` | GLTEST: [OPENGL32.DLL](cleanroom/opengl.md#checks) with our own OpenGL driver on W16DISP, then on a display driver without one; GLSOFT: [OpenGL in software](cleanroom/opengl-software.md#checks) |
| `test-input` | DITEST: DINPUT and DINPUT8 with [typed keys and a moved mouse](directx/dinput.md) |
| `test-w16` | Driver installation and W16TEST, including repeated loads of W16FAIL, opening W16MID through W16DLG and LFNPROBE ([long file names](cleanroom/win16-thunks.md#41-long-file-names)), NODEV16 ([printing and ports](cleanroom/no-printer.md#16-bit-code)) and TIMEPRBW ([times of files](cleanroom/lfn.md#the-times-of-an-open-file)) |
| `test-sound` | SNDTEST, DSTEST, RECTEST and SNDGAP on Sound Blaster 16 |
| `test-sound-native` | SNDTEST, MIDITEST and DSTEST on the 16-bit W16SND and W16MID drivers |
| `test-sound-ac97` | AC'97 and AdLib, two sample rate modes, DMTEST and both recorded WAV checks |
| `test-registry` | Driver setup, RegEdit import/export, REGTEST and REGEDIT /T |
| `test-shell` | Driver setup, CONTROL, SHELL, APPTEST and [Device Manager across five boots](testing/drivers.md#h06-driver-update-and-reboot) |
| `test-serial` | SERTEST, W98AGENT and SERDOS with a host peer, plus the restart and sync tests on Pentium III |
| `test-wininit` | [WININIT.INI](cleanroom/wininit.md#tests): files replaced and deleted before the kernel starts |
| `test-fm` | FMTEST and SHFTEST: copy and move of [FM](testing/shell.md#fm-copy-and-move-failures) and [SHFileOperation](testing/shell.md#shfileoperation-copy-and-move-failures) between two disks, with failures; nothing may be lost |
| `test-setup` | the [setup medium](SETUP.md#tests) on small disks, from CD and USB, up to the desktop |

`test-wininit` and `test-fm` also run in the `main` group.
Select another suite and CPU in **Actions → Focused → Run workflow** for a
[single CI run](STRUCTURE.md#ci). The suite `main` there is the integration
runner's main group instead, with **repeat** boots of each profile and
**profiles** to choose them: `main`, `486`, repeat `3` and profiles `486`
is `make CPU=486 PROFILES=486 TEST_GROUPS=main REPEAT=3 test`, with each
boot's log kept (`486-20m-1.log` and so on). Use the [integration groups](STRUCTURE.md#tests)
for WDM and USB.

`scripts/test-qemu.sh` fails before the first boot when `REPEAT` is not a
count of 1 or more, when `PROFILES` or `TEST_GROUPS` holds an unknown
name, or when `main` is selected and none of the profiles can run the
build. A profile that the build cannot run is left out when another one
can. Every selected main profile must have its own count in `SUMMARY`, for example
`486-20m 3/3`. The refusal, USB, FAT, FM and WININIT results are
separate and do not replace it. `REPEAT` applies to
the main test disk. The [main runner](../scripts/runs/main.sh) allows 480 seconds per boot.

| Build | Run |
|---|---|
| `make build-wdm` | `make test TEST_GROUPS=video` for [edu and failed driver loads](WDM.md#tests) and [GARTTEST and HALTEST /N](testing/gart.md), `make test TEST_GROUPS=sound` for WDM audio |
| `make build-usb` | `make test TEST_GROUPS=usb` |

To compile the failed-load probes alone with the default 486 build,
run `make build/TWFAIL.SYS build/TWDEP.SYS build/TWNO.SYS`.
These files are [prerequisites of the integration images](../mk/images.mk).
The [focused WDM build](../scripts/modules.mk) omits them.

For a manual run, `make CPU=pmmx system-only` builds the prerequisites and
packs `build/pmmx/system.img` without recreating the integration disks.
It takes the same disk options as `make system`, which still makes all
images. For an installed game or a prepared hardware profile, see
[Reusing win98helpers](TESTING.md#reusing-win98helpers).

Use `make test` for integration, including host checks, the full startup
order, additional hardware, disk checks and audio comparisons. The quick
CI command is `make CPU=pmmx test TEST_GROUPS=main PROFILES=pentium`.

## Processor information at run time

The build sets a minimum CPU. On each boot W98RW.COM checks EFLAGS.ID
before using CPUID and passes the signature and feature bits from leaf 1
to the kernel. KERNEL32 receives them once with the scheduler hint page
(vendor API 31Ch). Checking them from a program costs no further kernel
calls. On a 486 without CPUID the family is 4 and the revision is unknown.

- [GetSystemInfo](https://learn.microsoft.com/en-us/windows/win32/api/sysinfoapi/ns-sysinfoapi-system_info)
  reports the x86 family in wProcessorLevel and the model and stepping in
  wProcessorRevision on Pentium and later. The old dwProcessorType uses
  PROCESSOR_INTEL_486 or PROCESSOR_INTEL_PENTIUM.
- [IsProcessorFeaturePresent](https://learn.microsoft.com/en-us/windows/win32/api/processthreadsapi/nf-processthreadsapi-isprocessorfeaturepresent)
  reports CMPXCHG8B, MMX, RDTSC, SSE and SSE2 individually (Windows 98 SE
  answers FALSE to all of them; we report what the CPU has).
- SSE: on a CPU with FXSAVE (Pentium II, Pentium III, Pentium M, Athlon)
  the kernel saves each thread's FPU state with FXSAVE/FXRSTOR, and with
  SSE it sets CR4.OSFXSR and OSXMMEXCPT, as Windows 98 SE does
  (kernel/vm.c `fpu_init`). Each thread has its own XMM registers and
  MXCSR, a new thread starts with MXCSR 1F80h and x87 control word 27Fh
  (the first thread 37Fh), and an unmasked SSE exception (#XM) is
  STATUS_FLOAT_MULTIPLE_TRAPS. The 486, the Pentium MMX and the Crusoe
  keep FNSAVE's 108-byte image. A switch between threads copies no image:
  the running thread's own image is where the kernel saves and restores
  the FPU (`vm_fpu_switch`, `fpu_at`).
- For [DDRAW.VXD](cleanroom/vxd-services.md) the kernel checks variable
  MTRRs and their write-combining capability independently.

## Optional device modules

The standard system image includes the following win98rw DLLs under
`C:\WINDOWS\DRIVERS`. Test images with KERNEL32 at the root use
`C:\DRIVERS`. Keep modules from the same CPU build and version together.

| Directory | Modules and hardware |
|---|---|
| DISPLAY | RWCIRRUS (Cirrus Logic), RWCHIPS (C&T), RWNEO (NeoMagic), RWMACH64 (ATI Mach64), RWRADEON (ATI R100 family) |
| SOUND | RWAC97 (AC'97), RWWSS (Windows Sound System), RWSB (Sound Blaster and compatibles), RWSPK (PC speaker), RWOPL (OPL2/3), RWMPU (MPU-401) |

```sh
make system-only                                 # MODULES=standard
make system-only MODULES=minimal                  # omit all eleven
make system-only MODULES="RWCIRRUS RWSB RWOPL"    # names without .DLL
```

The selection controls the system disk. Test images always include all
modules. Windows 98 driver packs in `C:\DRIVERS` on the system disk
are independent of this choice. Keep using the normal installer for
vendor drivers. Native display and sound driver paths take precedence.
With no matching driver the system can still use software drawing and
report zero sound devices. `W98RW_ACCEL=0` disables chip acceleration
and `W98RW_PCSPK=0` disables the speaker fallback. The kernel retains
the low-level interrupt and DMA services, including speaker timing.

See [memory results](BENCH.md#optional-device-modules) and
[module lifetime](STRUCTURE.md#optional-device-modules).

## What changes

- **The kernel, the system DLLs and the system programs** (`W98RW.SYS`,
  KERNEL32, USER32, GDI32, ADVAPI32, MSVCRT, WINMM, DSOUND, DDRAW, D3DIM,
  the shell DLLs, SHELL, FM, CONTROL, REGEDIT, DOSPRMPT, DRVINST) are
  compiled with the build's `-march`/`-mtune`. The Pentium II build may
  use CMOV, and FCMOV/FCOMI in floating point code (the Direct3D
  geometry and rasterizer setup).
- **What does not change:** the hand-written assembly (loader, `W32RUN`,
  the kernel's entry code) and the toolchain's libraries (`libgcc` and the
  mingw-w64 runtime are built for the 486, `scripts/toolchain.sh`).
  `mk/toolchain.mk` sets `TESTARCH` to `-march=i486 -mtune=pentium`
  for 32-bit C probes and test programs, including `W32PROBE.EXE`, and
  the C test drivers. They use the same instruction set on all three builds.
- **Code chosen at run time stays.** The DirectDraw blitters, the
  DirectSound mixer and Direct3D (rasterizer, transformation and lighting) still pick their loops by
  CPUID when they load (`W98RW_DDCPU`, `W98RW_D3DCPU` still force a
  slower path for tests). A build may leave out what can never be picked:
  the Pentium MMX and Pentium II builds have no x87 copy loop in
  DDRAW.DLL (with MMX guaranteed, the MMX loop is always used;
  `W98RW_DDCPU=pentium` then picks the 486 loop), and the DirectSound
  mixer does not check for a 486.
- **MMX in compiled code.** GCC does not use MMX registers for ordinary
  C code, so `-march=pentium-mmx` gives the same instructions as
  `-march=i486 -mtune=pentium`: the Pentium MMX build is that code
  without the two variants left out above. Its value is the guarantee of MMX
  for hand-written code (blitters, mixer, rasterizer spans), which then
  need no fallback.
- None of the builds requires SSE, and only the Pentium II build contains it:
  the Pentium II and the Crusoe have none, so CPUID decides at run time.
  On a Pentium III or later DirectDraw uses `copy_sse` and `fill_sse` for
  video memory (`prefetchnta`, `movntq`, `sfence`; `W98RW_DDCPU=mmx` turns
  them off), and Direct3D transforms, lights and runs vertex shaders for four
  vertices at a time (`W98RW_D3DCPU=pentium` turns that off). The other two
  builds run on such a processor without SSE.

## The loader's check

`W98RW.COM` is assembled with `-DMIN_CPU=4|5|6` and checks the CPU before
anything else (exit code 9, `loader/w98rw.asm`):

| Build | Refuses | Message |
|---|---|---|
| 486 | a 386 | `win98rw needs a 486 or newer CPU.` |
| Pentium MMX | no CPUID, or no MMX | `This build of win98rw needs a CPU with MMX (Pentium MMX, K6 or newer).` |
| Pentium II/Crusoe | no CPUID, or no MMX, CMOV or FPU | `This build of win98rw needs a CPU with MMX and CMOV (Pentium II/III, Crusoe).` |

The check uses the CPUID feature bits, not the family: the Crusoe reports
family 5 (like a Pentium) but has CMOV. The banner names the build
(`win98rw loader, Pentium MMX build`).

## Tests and measurements

The full CI run (`.github/workflows/full.yml`) has one job per build;
the quick check of every PR (`ci.yml`) has only the Pentium MMX build on
the Pentium MMX profile, unmeasured:

| Build | Tests (`test.img`) | Must be refused on | Benchmark profile |
|---|---|---|---|
| 486 | 486, Pentium MMX, Pentium III | – | 486 |
| Pentium MMX | Pentium MMX, Pentium III | 486 | Pentium MMX |
| Pentium II/Crusoe | Pentium III (QEMU has no Crusoe) | Pentium MMX | Pentium III |

The other groups of runs of `scripts/test-qemu.sh` (the other sound
chips, the chip drivers, the system disk) and Wine's tests run on the 486
build only. Each build is measured on its own CPU only; `PROFILES=`
measures it on others by hand. The jobs and their artifacts:
[STRUCTURE.md](STRUCTURE.md#ci).

What QEMU can show: under `-icount` every instruction takes the same time
([BENCH.md](BENCH.md)), so the comparison counts instructions. Fewer
instructions (CMOV instead of a branch, FCOMI instead of
FCOM+FNSTSW+SAHF) show; better scheduling for the pipelines of the
Pentium or the P6 (`-mtune`), fewer branch mispredictions and the Crusoe's
code morphing do not. Those can only be measured on the laptops.

## Measured gain

Measured locally (QEMU 8.2, mingw-w64 GCC 13); CI's compiler gives the
same numbers up to a few per cent. The baseline is a single build for all
CPUs, `-march=i486 -mtune=pentium`.

Lower is better; the change is against the single build on the same
profile.

| Metric | 486 build on the 486 | Pentium MMX build on the Pentium MMX and III | Pentium II build on the Pentium III |
|---|---:|---:|---:|
| Boot to desktop | +0.2 % | 0.0 % | +0.1 % |
| Memory used at the desktop | +8 KB | 0 | +4 KB |
| Start and exit of a Win32 program | -1.3 % | 0.0 % | -2.1 % |
| Start of a program that opens a window | -0.9 % | 0.0 % | -1.9 % |
| Start of FM.EXE until it is ready for input | -1.3 % | 0.0 % | -3.0 % |
| Create, paint and close a window | -0.8 % | 0.0 % | -1.7 % |
| PostMessage + GetMessage round trip | -0.9 % | 0.0 % | -5.0 % |
| SendMessage to the shell (another process) | -1.2 % | 0.0 % | -2.2 % |
| Kernel image (`W98RW.SYS`) | +5.5 KB | 0 | +3.3 KB |

Direct3D (`D3DTEST` under `-icount`, Pentium III profile, 500 MIPS,
640x480x16), where the floating point setup gains from FCOMI and FCMOV:

| D3DTEST | single build | Pentium II build | change |
|---|---:|---:|---:|
| small Gouraud triangles with depth | 64,500/s | 67,830/s | +5.2 % |
| textured perspective fill | 9.9 Mpixels/s | 10.5 Mpixels/s | +6 % |
| transformed and lit triangles | 49,182/s | 52,218/s | +6.2 % |
| the same with the generic pixel loop: small triangles | 17,412/s | 19,900/s | +14.3 % |
| generic pixel loop: lit triangles | 15,772/s | 19,009/s | +20.5 % |

The DirectDraw blitters are hand-written MMX and do not change (within
±3 % from how the surrounding C code is laid out).

What this says:

- **Pentium MMX build:** the same code as the single build (byte for
  byte except DDRAW.DLL and DSOUND.DLL), so no gain from the compiler. It is kept as
  its own build for code written for the Pentium MMX that needs no
  fallback.
- **Pentium II build:** 2-5 % fewer instructions for the system (program
  start, windows, messages) and 5-20 % in Direct3D. On the real Pentium
  III and Crusoe the gain should be larger: CMOV also saves branch
  mispredictions, which cost 10-15 cycles on the P6 and which QEMU does
  not model.
- **486 build:** `-mtune=i486` instead of `-mtune=pentium` gives about 1 %
  fewer instructions and a 5.5 KB larger kernel; on the real 486 it also
  orders instructions for its pipeline.
- **Inline copies on the P6.** With plain `-mtune=pentium2`, GCC copies
  structures (the 92-byte register frame of a thread switch) with a
  load/store loop at every size; under `-icount` that made SendMessage
  15 % slower. The Pentium II build uses `rep movsd`/`rep stosd` from
  64 bytes on (`-mmemcpy-strategy`, `-mmemset-strategy` in the
  Makefile), as the P6 and the Crusoe move strings fast from about that
  size.

To be measured on the laptops: the same programs on the 486
and Pentium II builds on the VAIO Z505 and a Crusoe, and the 486 and
Pentium MMX builds on the Libretto 70CT.
