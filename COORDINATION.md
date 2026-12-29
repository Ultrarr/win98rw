# Parallel work on win98rw

## Dev integration plan

**Done ([#545](https://github.com/Ultrarr/win98rw/pull/545), 22 December).** The segment #533–#539,
#541–#544 and #547 is on main as squash commit `15814e5`. Its tree is
the same as the last dev tip, `bc64548`. The dev branch went with the
merge: start new work from `origin/main` and open PRs to main. The dev
commits named below are in the PRs, not in main's history. The
[merge criteria](docs/PLAN.md#merging-dev-into-main) stay for the next
integration branch.

### Checklist for the next main PR

The coordinator records the two commit IDs, tested tree, profile, result
and evidence link for each item in the PR. Use the same candidate across
all four workstreams. Leave missing results unchecked.

1. [x] **Prepare the candidate.** Compare `origin/main...origin/dev`.
   If main has moved, integrate it into dev first. Check the ordinary
   build flags, DLL bases and exports. Exclude generated disks, private
   media and tracing builds. Open a PR from dev to main for review.
2. [x] **Run integration tests.** Require green PR CI and dispatch
   [Full](.github/workflows/full.yml) on the candidate branch. Check all
   three CPU builds, sound, video, system, USB and Wine results. Review
   warnings and changed expectations. Run
   `make CPU=486 PROFILES=486 TEST_GROUPS=main REPEAT=3 test` and keep
   three complete logs with the sound and FAT results.
3. [x] **Repeat the checks below** on disposable disks. Owners can run
   functional checks in parallel. On a plain 486 with 8 MiB, boot to
   the desktop, open and close a DOS window ten times, then relaunch it.
   Record free memory after warm-up and each close. Check that the
   desktop still responds. Reserve the host for timings afterwards.
4. [x] **Compare the 486 builds.** Run the [strict comparison](docs/testing/win32.md#speed-and-memory)
   against fresh main and report the fixed I09 comparison separately.
   Include all 17 desktop metrics and review the historical boot-time
   overrun. Repeat noisy pairs in reverse order before attributing a change.
   CI results on 21 December, candidate `4e00723`, then `8b031db` (dev `f7d17b2` plus
   [#539](https://github.com/Ultrarr/win98rw/pull/539), which changes
   no system file), reference main `ce08798`:
   - Item 1: main has not moved. dev is main plus 9 commits. No system
     DLL `.def` file, image base or build flag differs; only test
     programs gained bases. The dev to main PR is still to be opened.
   - Item 2: [Full](https://github.com/Ultrarr/win98rw/actions/runs/50869682891)
     passed all five jobs, Wine included. The main group passed three
     boots on the plain 486 with 20 MiB in [Focused](https://github.com/Ultrarr/win98rw/actions/runs/50869657205)
     (`main`, repeat 3, profile `486`), 141 s each against the 180 s limit.
   - Item 3: [DOSCYCLE on 8 MiB](https://github.com/Ultrarr/win98rw/actions/runs/50871707230)
     passed. Free memory was 3928 KiB after the warm-up, 3932 after
     run 1 and 3968 after runs 2–10 and the relaunch, so nothing grows.
     A window still answered afterwards. The owners' functional checks
     on their lab profiles are not done.
   - Item 3, owners' checks on 22 December, dev `fa25ce2` against main
     `ce08798`. All four passed. No source of the ordinary system changed
     from `f7d17b2` to `7af6acb` (G10b–d touch only the VxD lab), so the
     checks hold for that tip. The [table below](#functional-checks-of-22-december)
     has each result. No regression against main was found.
     Repeat them if a change to the ordinary build enters the candidate.
   - Item 4: a [Full run on main](https://github.com/Ultrarr/win98rw/actions/runs/50873587194)
     at `ce08798` gave the fresh 486 reference (its Wine job fails on
     the three tests #538 fixed). The [second Full run](https://github.com/Ultrarr/win98rw/actions/runs/50877255951)
     on the candidate passed. Against fresh main, by the same CI bench
     (not the local strict mode): boot 2745 against 2716 ms (+1.1%),
     create, write and delete a file 869 against 829 µs (+4.8%), open
     and close 318 against 308 µs (+3.2%), desktop memory, DLLs and the
     kernel image 4 KiB more each. The other 11 metrics are within 2%.
     All are below the time threshold of 5% and the 64 KiB
     memory limit. The first candidate run's boot of 2907 ms (+7%) did
     not repeat. The order was candidate, main, candidate.
5. [x] **Decide.** Resolve blockers in dev and repeat affected checks.
   Confirm both branch tips and the CI results. Squash merge only when
   items 1–4 and the project criteria pass.
   Results on 22 December, candidate `7af6acb` (then `bc64548`, three
   documents later), reference main `ce08798`:
   - Item 2: [Full](https://github.com/Ultrarr/win98rw/actions/runs/51114039396) passed all five jobs.
     [Three main boots](https://github.com/Ultrarr/win98rw/actions/runs/51114048482) on the plain 486 at
     20 MiB took 140–141 s each.
   - Item 3: [DOSCYCLE on 8 MiB](https://github.com/Ultrarr/win98rw/actions/runs/51114052107) gave the
     same readings as on 21 December.
   - Item 4: against a [fresh Full on main](https://github.com/Ultrarr/win98rw/actions/runs/51114044458)
     no metric passed the threshold. The largest were create, write and
     delete a file 869 against 829 µs (+4.8%) and open and close 319
     against 308 µs (+3.6%). Desktop memory, DLLs and the kernel image
     took 4 KiB more each. Boot took 2732 ms. The reference booted in
     12636 ms, an outlier of the host ([BENCH.md](docs/BENCH.md#results)),
     against 2716 ms for the same commit the day before.
   - Merged as `15814e5`. #540 and #546 were left out and go to main
     as their own PRs.

After the merge, compare the resulting main tree with the tested tree,
check post-merge CI and record the squash commit in the work log.

| Owner | Required result on the combined build |
|---|---|
| Responsiveness | [H02b](docs/plan/win32.md#h02b-write-checks) preserves short-write counts, errors, handle reuse, FAT aliases and bytes after reboot. Compare FILECTRL progress, maximum pause and write plus flush time with the pass off and on. Recheck [loader exit](docs/BENCH.md#h03b-forced-owner-exit) and normal TESTVXD calls. |
| Device Manager | [H06](docs/testing/drivers.md#h06-driver-update-and-reboot) preserves resources and both profiles after update, cancellation and reboot. Check SBUPDATE separately from normal TESTVXD. Run DSTEST and check [recorded sound](docs/testing/sound.md#directsound-on-a-sound-vxd) after reboot. |
| DOS windows | [H07](docs/MOUSE.md#h07-comparison-with-windows-98-se) preserves text, cursor and input through repeated Alt+Enter and exit. Check MOUSTEST /C and the V86, XMS, EMS and PIC controls. |
| Games | Repeat the [B10–B14 controls](docs/plan/games.md#b-games) on their recorded profiles. Check Diablo save and relaunch, Rally files and desktop return, System Shock 2 setup and panel exit, Porsche profile and replay persistence, and installed GTA startup and exit. |

#### Functional checks of 22 December

Ordinary builds of `fa25ce2` (dev) and `ce08798` (main), CPU=486, on
QEMU 8.2.2 (486, 20 MiB, Cirrus, IDE) with a disposable disk per boot.
Local builds used the host compilers (GCC 13). The Focused runs used the
Docker toolchain. The disks of the file and loader checks passed a
read-only `fsck.fat`.

| Workstream | Result |
|---|---|
| Responsiveness | Passed. [WRITEPAS, INIRACE (9 modes), IOLIFE (5), NODECAP and WRITEC](docs/testing/win32.md#focused-file-controls) kept counts, errors, handle reuse and bytes. WRITEC `full` accepted 33279 bytes with error 112. The 2 MiB file matched after a reboot. FSTEST and W32TEST passed. FILECTRL counted 63 reads during the write in all three runs on dev and none with `K32_WRITE_PASS=0`. In three rotating rounds of cold WAITPROB at 1 MiB/s the longest peer gap in a 2 MiB write was 43, 44 and 43 ms on dev, 1626–1627 without the pass and 1627–1629 on main. Write plus flush had medians of 1891, 1890 and 1901 ms. Forced and normal loader exit, LOADFAIL (`/T`, `/W`), LOADRACE, DIOCTEST and VXDTEST passed on dev. Forced exit gave the same records on main. |
| Device Manager | Passed. [Focused shell](https://github.com/Ultrarr/win98rw/actions/runs/51106541293) ran the five H06 boots in the Docker toolchain, and they passed again locally. On the disk left by boot 5, with SBUPDATE bound from the registry, DSTEST and SNDTEST passed and the recording had all five DSTEST tones. [w16](https://github.com/Ultrarr/win98rw/actions/runs/51106560303), [sound](https://github.com/Ultrarr/win98rw/actions/runs/51106566197) and [sound-native](https://github.com/Ultrarr/win98rw/actions/runs/51106572538) passed. |
| DOS windows | Passed. Two boots of 12 pairs of 55 ms Alt+Enter, exit, a new prompt and two more pairs: exactly 14 switches to full screen, no lost key, text and BIOS cursor intact and the pointer cell 6158h full screen, 1E58h in the window. The same run on main switched 28 times and stayed full screen, the H07 fault dev fixes. V86TEST, XMSTEST, EMSTEST, PICTEST and DPMITEST passed locally, [kernel](https://github.com/Ultrarr/win98rw/actions/runs/51106545548), [user32](https://github.com/Ultrarr/win98rw/actions/runs/51106555403) and [kernel32](https://github.com/Ultrarr/win98rw/actions/runs/51106550354) in Focused. |
| Games | Passed on the recorded profiles with the PMMX system image of `fa25ce2` ([release build](https://github.com/Ultrarr/win98rw/releases/tag/build-fa25ce2495)). QEMU, Pentium III, 64 MiB: Diablo saved, walked, loaded, exited and relaunched to the menu (exit 0 twice). Rally kept both slider files after a Full setup and reboot, drove at Wellsford, paused and quit with the documented code 13. System Shock 2 finished Typical setup and the CD panel's Quit returned 0 after a reboot. 86Box, Pentium MMX 266, 64 MiB, Rage Pro PCI: Porsche created a profile and finished a Quick Race, and the profile, portrait and both replays survived a restart (exit 0 twice). Installed GTA reached Liberty City, moved on foot and exited with 0. The desktop responded after each. All matched [GAMES.md](docs/GAMES.md), so main was not run. Not checked: sound and frame rates, the Rally finish, driving in GTA and the 486 GTA profile. |

Known limit, the same on main: with 8 MiB the cache holds 252 KiB and
the final WriteFile pass does not help. WAITPROB's peer waited 1912 ms
of a 1912 ms write on both builds, and WRITEC's read count
varied from 0 to 56 on both. This belongs to [H02b](docs/plan/win32.md#h02b-write-checks).

Record pre-existing differences with the matching control and task ID.
Keep untested hardware and unfinished game paths visible in the area plans.
If an ordinary build regresses, fix or revert the responsible change in
dev before retrying. A successful private build cannot clear that failure.

## Local worktrees

Start with `git branch --show-current` and the matching row. The four local
worktrees share Git history. Each has its own index, sources and build output.
Use the local folder for your task and leave the original checkout alone.

| Folder | Branch | First result |
|---|---|---|
| win98rw-games | feature/games | B11. Reproduce the Colin McRae Rally kernel panic, identify the first failing operation and add a regression check. |
| win98rw-device-manager | feature/device-manager | H06. Update one driver in Device Manager and verify its binding and resources after reboot. |
| win98rw-dos-windows | feature/dos-windows | H07. Reproduce a BIOS text or cursor issue across window and full-screen transitions. |
| win98rw-responsiveness | feature/responsiveness | H02b. Check the post-write yield on the current kernel and enable it only after the safety and timing checks pass. |

## How to coordinate

PRs go to `main` since #545. The rest of this section describes how
the dev segment was split. The original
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
Check that protected-mode planar VGA returns to the window with
Alt+Enter. Keep the [remaining full-screen cases](docs/DOSGFX.md#left)
separate, including VESA. Preserve the existing command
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

These changes are in main since #545. Start new work from the integrated
tree and refer to the original PRs when investigating a regression.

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
- Responsiveness merged in [PR 537](https://github.com/Ultrarr/win98rw/pull/537)
  as 85cef66. The branch had the final WriteFile pass in 08c9f6a, LOADRACE
  in b08f38d and the forced loader exit and VxD tests in f4729d4.
  Production loader waits, VxD suspension and timer preemption
  were disabled then. Since #551 the loader reads ahead while others
  run ([H03](docs/BENCH.md#h03-reads-before-the-loader-lock)).
  G10d exercises two terminating processes and
  suspended controllers in a private kernel and KERNEL32 pair.

## Work log

| Owner | Current assignment or handoff |
|---|---|
| Games | B10-B14 merged in dev as fb96e90. |
| Device Manager | H06 and SB16 merged in dev as fe669b7. |
| DOS windows | H07 merged in dev as 18058e7 and c115117. |
| Responsiveness | H02b in w32/kernel32/file.c, tools/diskbg and mk/host.mk. 8ca114d measured 1630 to 53 ms. Final pass enabled after 14 focused checks and three 140-check boots on QEMU 486. 08c9f6a is the default. H03b probes in tools/diskbg matched SE. G10b isolated WAITVXD switched to a peer and resumed on its original stack. VOTEST then checked caller state across two processes and page faults in parked calls. One page per waiting call is the stack policy. The lab adds a private hook in cpu.c before the client_armed test. G10c isolated QUEUEVXD matched SE with three waiters and live priority changes. SCALEVXD passed 40 waiters on 8 and 20 MiB. RACEVXD closed G10c: posts before and during enqueue, three nested waits and unrelated IRQs. The lab also generates a private vmmev.c. Preserve the kernel/dpmi.h wait-field union when merging. The ordinary 486 kernel hash is unchanged. BURSTVXD tested deferred bursts, IRQ0 and TerminateThread with a private KERNEL32. Preserve the thread and device call hooks when rebasing the lab. LIFEVXD covers IRQ3/4, priority handoff, child exit and reuse after a refused unload. Retrying after return is optional. Rebase the private vxdldr.c hooks with the queue copies. VXTEST covers parent termination, nested callbacks and two or three opens. Keep the 314h extension paired with the private proc.c and api.c. VQ_TRACE_WAIT also generates a private copy of ios.c. Preserve the private start.c generator for primary thread handles. The [suspended controller checks](docs/BENCH.md#g10d-suspended-controllers) cover 8 and 20 MiB. VTTEST closed G10d: disk waits at exit, several processes in one driver, armed callbacks and posts that never come. The lab now also generates private file.c hooks and ends a session with calls left. G10 stays disabled in ordinary builds. |
