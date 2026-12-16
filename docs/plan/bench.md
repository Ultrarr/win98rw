# Stage 1. Test bench

[All stages](../PLAN.md#stages) · [Work order](../PLAN.md#work-order)

Done:

- The toolchain and QEMU are built from source in a container, always
  from the latest releases (versions in `scripts/toolchain.env` and
  `scripts/qemu.env`; #1, #16). FreeDOS is a pinned commit of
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
