# Documentation

[Build and run](../README.md#building-and-testing) · [Focused builds and tests](BUILD.md#focused-builds-and-tests) · [Full catalogue](CATALOG.md)

| Task | Start here |
|---|---|
| Understand the system | [Boot and address space](STRUCTURE.md), [directories](STRUCTURE.md#directories), [settings](SETTINGS.md) |
| Choose work | [Next checks](PLAN.md#next-checks), [tasks A–K](PLAN.md#work-by-area), [stages](PLAN.md#stages), [known problems](PLAN.md#known-problems), [decisions](PLAN.md#decisions) |
| Check a change | [Automatic tests](structure/tests.md), [CI](STRUCTURE.md#ci), [manual checks](TESTING.md), [benchmarks](BENCH.md) |
| Compare a Wine failure with SE | [Run on SE](directx/winetest.md#on-windows-98), [parent process and skips](directx/winetest.md#user32msg-on-windows-98-se), [CI records](../tests/wine/winetest.lst) |
| Work from a specification | [Clean-room rules](CLEANROOM.md), [specifications](cleanroom/README.md), [third-party code](../THIRD_PARTY.md) |

## By subsystem

| Area | Code and status | Testing and reference |
|---|---|---|
| Kernel and DOS | [Files](structure/kernel.md), [stage 2](plan/kernel.md) | [DOS](testing/dos.md), [DPMI](DOSRUN.md), [EMS](EMS.md), [VCPI](VCPI.md), [swap](SWAP.md), [minimum memory](LOW-MEMORY.md) |
| Drivers | [VxDs](plan/vxd.md), [WDM](WDM.md), [driver pack](DRIVERPACK.md) | [Installation](testing/drivers.md), [USB](USB.md), [serial](SERIAL.md) |
| Windows | [Win32](structure/w32.md), [Win16](structure/w16.md), [stage 4](plan/win32.md) | [Win32](testing/win32.md), [display drivers](testing/display.md), [localisation](NLS.md) |
| Desktop | [Shell and applications](plan/shell.md), [file manager](../apps/fm/README.md) | [Shell and registry](testing/shell.md), [DOS windows](DOSGFX.md) |
| DirectX | [Components](directx/README.md), [drivers](plan/display.md), [2D and games](plan/games.md), [sound](plan/directx.md#f-sound), [DX stages](directx/plan.md) | [Graphics](testing/graphics.md), [sound](testing/sound.md), [input](testing/input.md), [games](GAMES.md) |
| Hardware | [Laptops](HARDWARE.md), [stage 7](plan/hardware.md), [86Box](../86box/README.md) | [Disks and logs](testing/boot.md), [setup medium](SETUP.md), [Rage Pro](testing/rage-pro.md), [Radeon](testing/radeon.md), [S3](testing/s3.md), [GD5429](testing/gd5429.md), [C&T 69000](testing/chips.md), [display adapters by PCI ID](testing/display-ids.md) |

## Keeping the documentation current

Use [PLAN.md](PLAN.md#work-order) to choose work and the linked page
for the task itself. Keep the ID when the state changes. A suffix such
as C06b identifies a check with its own prerequisites. Keep each outcome
in one place and link to its evidence.

For a comparison record the commit, profile, input, driver or application
version, first difference from Windows 98 SE and checks still unrun.
A test with a substitute device covers only that device. Preserve earlier
results with their conditions when a later run disagrees.

| When you | Update |
|---|---|
| complete a task or identify a blocker | Update its [task row](PLAN.md#work-by-area) in the same PR. Include the PR number or evidence, remaining checks and prerequisites. Revise [priorities](PLAN.md#work-order), [stage status](PLAN.md#stages) and [known problems](PLAN.md#known-problems) when affected. For a change to a DirectX capability, check the [DX stages](directx/plan.md) too. |
| add a directory, module, test, DLL base, environment variable or CI job | [system overview](STRUCTURE.md) or its linked module and test tables |
| add a disk image or a check to do by hand | the relevant [manual test page](TESTING.md) |
| change what is measured, or measure again | [BENCH.md](BENCH.md); if a row changes sides against Windows 98, also the speed lines of [../README.md](../README.md), [stage 7](plan/hardware.md) and the comparison |
| run a game or another third-party program, or fix what one showed | its row in [GAMES.md](GAMES.md) |
| log which DirectDraw features a game uses | its row in [directx/ddraw-games.md](directx/ddraw-games.md) |
| add third-party code, data or a download | [../THIRD_PARTY.md](../THIRD_PARTY.md), in the same pull request |
| describe how a component works | its own document (as in `directx/`); PLAN.md gets only the status and a link |

- Say a thing once and link to it. Before adding a paragraph, check
  that another document does not already hold it.
- Describe what is, not how it came to be: no change logs in the
  documents (the pull requests are the history).
- Documentation, code comments and commit messages are in English. The
  Russian text of the user interface (resources, NLS tables) is product
  localisation and stays as it is. The one exception is
  [WIN98-COMPARISON.ru.md](WIN98-COMPARISON.ru.md), kept in Russian;
  update it in the same pull request when something it describes changes.
