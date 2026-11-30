# Baseline: Windows 98 SE

> The first measurements, on a real-time QEMU clock. Since 2026-11-30 both
> systems are measured on every CI run with a deterministic clock and more
> metrics: [BENCH.md](BENCH.md). The numbers below are kept for history.

Reference image: Windows 98 QuickInstall v1.1.0, "micro" + DirectX 8.1
(98SE patched, 98lite Micro). It is installed and measured only in a local,
private QEMU; no Microsoft files are stored in this repository or in CI.

## Method

- QEMU 8.2 (TCG), `-vga cirrus`, IDE disk, no network, clock fixed to
  2026-01-15 so the daylight-saving dialog does not appear.
- [`tools/w32probe`](../tools/w32probe/w32probe.c) runs from the StartUp
  folder, waits 10 s for the shell to settle, then records
  `GlobalMemoryStatus`, `GetTickCount` and the running processes/modules.
- Three cold boots per profile from the same disk snapshot.

Numbers from QEMU are only for comparing win98rw with Windows 98 on the same
emulator. Absolute speed is measured later on 86Box and the real laptops.

## Results (2026-11-29)

| Profile | RAM seen by Windows | Free at desktop | Used at desktop | Memory load | Kernel start to StartUp |
|---|---|---|---|---|---|
| 486, 20 MB | 19 872 KB | 2 284–2 300 KB | ~17.6 MB | 53 % | 11.6–12.2 s |
| Pentium, 32 MB | 32 160 KB | 14 324–14 344 KB | ~17.8 MB | 33 % | 10.9–11.8 s |
| Pentium III, 64 MB | 64 928 KB | 46 416–46 424 KB | ~18.5 MB | 16 % | 10.7–11.6 s |

At the desktop Windows runs 6 processes (KERNEL32, MSGSRV32, MPREXE,
EXPLORER, SYSTRAY and the probe) with 52 loaded modules. `VMM32\` holds 13
VxDs; `SYSTEM.INI` adds `*dynapage`, `*vcd`, `*vpd`, `*int13`, `*vdd`,
`*vflatd`, `*vkd` and `*vmouse`.

**Targets for win98rw:** stay well under 17.6 MB at the desktop on a 20 MB
machine (the Libretto 20CT floor) and reach the shell faster than 11 s on
the same QEMU profile.

## win98rw today

The kernel image is 9 KB; with its page tables, frame bitmap and stacks it
reserves 64 KB above 1 MiB plus 4 KB of page table per 4 MB of RAM
(about 92 KB on a 20 MB machine). Everything else stays free for DOS and,
later, for Windows applications.
