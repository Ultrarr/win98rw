# Parallel work on win98rw

Start with `git branch --show-current` and the matching row. The four local
worktrees share Git history. Each has its own index, sources and build output.
Use the local folder for your task and leave the original checkout alone.

| Folder | Branch | First result |
|---|---|---|
| win98rw-games | feature/games | B11. Reproduce the Colin McRae Rally kernel panic, identify the first failing operation and add a regression check. |
| win98rw-device-manager | codex/h06-device-manager-sb16 | H06. Update one driver in Device Manager and verify its binding and resources after reboot. |
| win98rw-dos-windows | feature/dos-windows | H07. Reproduce a BIOS text or cursor issue across window and full-screen transitions. |
| win98rw-responsiveness | feature/responsiveness | H02b. Check the post-write yield on the current kernel and enable it only after the safety and timing checks pass. |

## How to coordinate

The responsiveness chat coordinates integration into `dev`. The original
`main` checkout has local work in progress. Games and Device Manager start
at local main fde0b62. DOS windows starts at dev f99977c to retain the
existing command echo fix. Responsiveness starts at dev plus the local
disk changes. Do not replace another worktree's files or reuse its build
directory. Use disposable copies of guest disks and separate emulator
profiles. Keep private game media and Windows files outside Git.

Each chat owns its row in the work log below. Before changing shared code,
read the other worktrees' current logs directly using the folder names
above, e.g. `../win98rw-games/COORDINATION.md`. These are separate files.
The other chat can read your changes before you commit. Record the files,
reproduction steps and first conflicting symbol in your row. Coordinate
overlapping kernel, KERNEL32, USER32, VxD, test runner or plan changes
with the integration chat. Keep unrelated fixes in the owning branch.
Record the tested revision, result and handoff commit when ready. Avoid
running CPU-heavy emulator tests alongside a timed 486 series. Report any
overlap so that contaminated timings can be repeated.

## First assignments

### Games

Follow [the game plan](docs/plan/games.md) and [game evidence](docs/GAMES.md).
Use the existing private lab profile when available. For B11 compare startup
on QEMU and Windows 98 SE, capture the last successful call and first fault,
then isolate the cause. Require two clean boots and a responsive desktop
after exit or a handled error. Track actual gameplay separately.
Continue with B10 Diablo 1.08 save, load, exit and relaunch without reboot.
Then handle B12 System Shock 2, B13 Need for Speed Porsche and B14 GTA
installer. Own game-specific work and the game records.

### Device Manager

Start at H06 in [the desktop plan](docs/plan/shell.md) and `tools/control/`.
Use an emulated device and a disposable guest. Record its current driver,
device ID and resources. Exercise Update Driver, reboot and compare.
Check cancellation and a second hardware profile. Isolate the first
difference if settings are lost. Run `make test-shell` and record what
was tested. Leave host devices and drivers unchanged.

### DOS windows

Start at H07 in [the desktop plan](docs/plan/shell.md) and
`apps/dosprmpt/dosprmpt.c`. Record the BIOS, program and video mode.
Compare INT 10h text, cursor position and mouse input in a window,
full screen and back. Reduce the first discrepancy to a focused test.
Keep planar and VESA forced full screen. Preserve the existing command
echo test and check exit and relaunch. Coordinate DPMI changes before
editing the shared scheduler.

### Responsiveness

Follow [the 486 work order](docs/PLAN.md). First compare ordinary writes
with the post-drain yield on the same current kernel and I09. Verify file
bytes, counts, errors, handle reuse, termination, peer progress and
write plus flush time. Next address H03 loader waits, G10 VxD stacks,
then H08 system DLL preemption. Track unrelated file system issues
separately. Keep the 486 baseline and public ABI intact.

## Integration notes from the responsiveness branch

This snapshot comes from the other worktrees' logs. Check each local
log again before merging. Combine the four owner rows when resolving
the independently added COORDINATION.md files.

- Games integrated B10-B14 through [PR 536](https://github.com/Ultrarr/win98rw/pull/536)
  in fb96e90. Keep the alias argument to fat_create_alias together
  with the free-node check from this branch.
- Device Manager reported [PR 533](https://github.com/Ultrarr/win98rw/pull/533)
  merged into dev as fe669b7. Do not reapply 2a37cff or ade0a77.
  Keep both sets of additions to mk/tests.mk. Recheck DIOCTEST with
  the normal TESTVXD and the guest SB16 update with SBUPDATE after
  integration. The G10b results here predate that integration.
- DOS windows reported [PR 534](https://github.com/Ultrarr/win98rw/pull/534)
  merged into dev as 18058e7 on top of fe669b7. Do not reapply H07.
  [PR 535](https://github.com/Ultrarr/win98rw/pull/535) added INT 33h
  checks in c115117. Retest the windowed pointer and Alt+Enter key
  release after integration.
- Responsiveness has the final WriteFile pass in 08c9f6a, LOADRACE
  in b08f38d and the forced loader exit and VxD tests in f4729d4.
  Production loader waits, VxD suspension and timer preemption
  remain disabled. G10d now exercises two terminating processes and
  suspended controllers in a private kernel and KERNEL32 pair.

## Work log

| Owner | Current assignment or handoff |
|---|---|
| Games | B10-B14 merged in dev as fb96e90. |
| Device Manager | H06 and SB16 merged in dev as fe669b7. |
| DOS windows | H07 merged in dev as 18058e7 and c115117. |
| Responsiveness | H02b in w32/kernel32/file.c, tools/diskbg and mk/host.mk. 8ca114d measured 1630 to 53 ms. Final pass enabled after 14 focused checks and three 140-check boots on QEMU 486. 08c9f6a is the default. H03b probes in tools/diskbg matched SE. G10b isolated WAITVXD switched to a peer and resumed on its original stack. G10c isolated QUEUEVXD matched SE with three waiters and live priority changes. SCALEVXD passed 40 waiters on 8 and 20 MiB. Preserve the kernel/dpmi.h wait-field union when merging. The ordinary 486 kernel hash is unchanged. BURSTVXD tested deferred bursts, IRQ0 and TerminateThread with a private KERNEL32. Preserve the thread and device call hooks when rebasing the lab. LIFEVXD covers IRQ3/4, priority handoff, child exit and reuse after a refused unload. Retrying after return is optional. Rebase the private vxdldr.c hooks with the queue copies. VXTEST covers parent termination, nested callbacks and two or three opens. Keep the 314h extension paired with the private proc.c and api.c. VQ_TRACE_WAIT also generates a private copy of ios.c. Preserve the private start.c generator for primary thread handles. The [suspended controller checks](docs/BENCH.md#g10d-suspended-controllers) cover 8 and 20 MiB. Next isolate a controller waiting on disk I/O. |
