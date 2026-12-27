# Stage 1. Test bench

[All stages](../PLAN.md#stages) · [Work order](../PLAN.md#work-order)

## Main profile selection

**Done (#775).** [The runner](../../scripts/test-qemu.sh) checks the
selection before the first boot and the result of each main profile after
the last. The rules are in [BUILD.md](../BUILD.md#focused-builds-and-tests).

[The main loop](../../scripts/runs/main.sh) filters machines
by CPU and `PROFILES`, then repeats the main disk boot `REPEAT` times.
[WININIT](../../scripts/runs/disks.sh) runs once on Pentium III whenever
`main` is selected. A newer build also runs the older CPU refusal test.
Before #775 the final check rejected only an empty summary, so a
successful auxiliary test could hide zero main boots.

The following results come from the selection logic at `d4efa3fa`
with successful stand-ins for the boots. They exercise no guest code.
[test_selection.py](../../tests/host/test_selection.py) repeats them
in `make check-ci`: the first still succeeds, the other three now fail
before any boot.

| CPU | PROFILES | REPEAT | Main boots | Result of the model |
|---|---|---|---|---|
| 486 | 486 | 3 | 3 | Success, with a separate WININIT result |
| 486 | bad | 1 | 0 | Success from WININIT alone |
| 486 | 486 | 0 | 0 | Success with `486-20m 0/0` and WININIT |
| p2 | 486 | 3 | 0 | Success from refusal and WININIT |

- [x] **Done (#775).** Validate a positive repeat count and the requested profiles.
  When `main` is requested, require a main result for each requested
  compatible profile. Reject an empty selection. Keep refusal, USB,
  FAT and WININIT results separate. Cover all four cases above and
  preserve standalone `TEST_GROUPS=wininit`.
- [x] **Done (#775).** List `test-wininit` in [make help](../../scripts/modules.mk) and
  [Focused](../../.github/workflows/focused.yml). Compare suite names
  and their prerequisites with the [guest targets](../BUILD.md#focused-builds-and-tests).
  `make check-ci` compares the names. `start` and `wininit` also need
  Open Watcom, which Focused now caches for them.

## Report checks

**Done (#775).** Both issues were reproduced on the host at `d4efa3fa` with Python 3.12.
They concern [report generation](../../tools/bench/bench.py). They do
not require new timings or a change to the I09 thresholds.

- [x] **Equal free memory. Done (#775).** With synthetic `free_kb` values of 1000
  on both sides, the Markdown report says “Behind Windows 98” and
  marks the row ❌ +0 %. [series.py](../../tools/bench/series.py) treats
  equality as a tie. Test 999, 1000 and 1001 against 1000 in
  [test_series.py](../../tests/host/test_series.py). Only 999 should
  be marked as behind Windows 98. Keep free memory out of the
  strict regression thresholds against the previous run. No free memory
  at all, which the report left out, now counts as behind too.
- [x] **Report encoding. Done (#775).** On Windows with CP1251 as the default,
  `DesktopSeries.test_done_without_all_measurements` raises
  `UnicodeEncodeError` while writing `report.md`. Write the report as
  UTF-8 explicitly. Run the test with and without Python's UTF-8 mode.
  In both cases require a readable report, an incomplete profile in
  `results.json` and status 1 from the strict comparison. The test does
  this on Linux with ASCII as the default. It was not repeated on Windows.

## The 486 boot that stopped once

**Open, not reproduced.** One `system-486-20m` boot stopped before its
first log line during #876. It did not come back in
[3145 boots under different loads](../testing/boot.md#a-boot-that-stops-in-qemu).
`sysboot.py` now prints the registers, the interrupt controllers and the
screen of such a boot. Take it up again when a log has them.

## Existing checks

- The container build uses the versions in
  [toolchain.env](../../scripts/toolchain.env) and
  [qemu.env](../../scripts/qemu.env) (#1, #16). FreeDOS is a pinned commit of
  freedos-libretto with the release build of FreeCOM.
- CI in two levels (#260, [STRUCTURE.md](../STRUCTURE.md#ci)): a quick
  check of the Pentium MMX build on every PR, and a full run (by hand,
  on a release tag and after every 10 merges) that builds and tests the
  three CPU builds in QEMU and measures each against Windows 98 (#45,
  #75, #123; [BUILD.md](../BUILD.md), [BENCH.md](../BENCH.md)).
- [Focused builds and tests](../BUILD.md#focused-builds-and-tests)
  (#441, #448) let a change use one host check or QEMU suite. Keep
  different CPU and flag combinations in separate build directories.
  Use the [CI summary](../STRUCTURE.md#ci) to find the first failed
  check, then read the relevant log.
- Wine's conformance tests in the full run
  ([directx/winetest.md](../directx/winetest.md)): the DirectX ones, and
  those of `kernel32`, `user32`, `gdi32` and `comctl32` with what
  Windows 98 itself gives as the reference (#258). A test that does
  worse than its record fails the run.
- [Full run for #449](https://github.com/Ultrarr/win98rw/actions/runs/49803858308)
  on `f4773eb` provides a baseline of 56 QEMU scenarios and 124 Wine
  tests compared with their records. Known Wine failures can remain.
  [CI on main](https://github.com/Ultrarr/win98rw/actions/runs/49807098574)
  checked the squash commit `dfc3baa`. Installed vendor packages and
  games on 86Box need separate runs.
- 86Box profiles for the main laptops (#2,
  [../86box/README.md](../../86box/README.md)).
- `system.img`, a bootable disk image for CF/SD cards (#118,
  [System disk](../testing/boot.md#the-system-disk)); `system.vdi` for VirtualBox
  from the newest CI disk (workflow `VDI`, #349). For VirtualBox's BIOS
  the loader turns A20 on again after its last BIOS call (#353).
- A serial test link for real hardware (#326–#331,
  [SERIAL.md](../SERIAL.md), [W98LINK.md](../W98LINK.md)): the kernel drives a
  16550 port, and over a null-modem cable the agent `W98AGENT.EXE` runs
  programs, moves files, takes screenshots and types for `w98link` on
  another computer; the machine restarts after a panic or a hang, and
  `W98SYNC` updates the disk before the kernel starts.
