# Plan and status

What is done, what is left and what was decided. PR numbers are given so
that the discussions can be found on GitHub. This file keeps the state
only; how things work is described elsewhere:

- the code, module by module: [STRUCTURE.md](STRUCTURE.md);
- the DirectX stages DX-0…DX-10: [directx/plan.md](directx/plan.md);
- the games and programs that were run: [GAMES.md](GAMES.md);
- speed and memory against Windows 98: [BENCH.md](BENCH.md).

## Goal and approach

Windows 98 stands on two layers: the VMM32 kernel with its VxD drivers,
and real-mode DOS underneath. win98rw replaces VMM32 and keeps DOS
(FreeDOS), so that real Windows 98 drivers and DOS games serve as
compatibility tests from the start. On top of the kernel come our own
Win32 layer, our own shell and system programs, DirectX and support for
existing Windows 98 drivers on the test laptops
([HARDWARE.md](HARDWARE.md)). The point
of the project is to do the same work with less memory and CPU than the
original, which is measured in every full CI run.

The system is minimal. Our own programs: a shell with a taskbar, a file
manager, a control panel, a registry editor, a DOS window. The media
player and the image viewer are third-party (Winamp, IrfanView). There is
no Internet Explorer, help, networking (modems included), printing or
wizards.

## Work order

For development, use the [next checks](#next-checks) or choose an [area](#work-by-area).
Each linked task gives its status, prerequisites and completion checks.
In C06b, C is the area, 06 the task and b one step. The numbered
[stages](#stages) group subsystems. A pass applies only to the driver,
bus and profile tested.

### Merging dev into main

**Done ([#545](https://github.com/Ultrarr/win98rw/pull/545)).** PRs #533–#539, #541–#544 and #547 are on
main and the dev branch is gone. PRs go to main. The
[candidate, owners and evidence](../COORDINATION.md#dev-integration-plan)
are recorded. For another integration branch the same criteria apply:
merge when all of the following hold.

- **Coverage.** The main PR passes [CI](STRUCTURE.md#ci) and the candidate
  passes the manually dispatched Full workflow. All four owners' checks
  and three [plain 486 boots](testing/win32.md#compatibility) at 20 MiB
  have results. A failure, timeout, skipped required check or unexplained
  change in expected results keeps the PR open.
- **Compatibility.** Preserve ABI, fixed DLL bases, file and registry
  contents, driver lifetimes and input across exit and restart. Block on
  a new panic, hang, corruption, leak or loss of functionality. Compare
  disputed behaviour with main and Windows 98 SE on matching profiles.
  Track unchanged limitations separately with evidence.
- **486 performance.** Use the [I09 procedure and thresholds](testing/win32.md#speed-and-memory)
  on serial, matched runs. Require complete results, no confirmed regression
  against fresh main and continued peer progress during writes. Explain
  differences from fixed I09 and SE. A stable extra 4 KiB alone is
  acceptable if the 8 MiB smoke test passes and repeated closes show no
  growing allocation. Keep 20 MiB as the timing profile.
- **Scope.** The final WriteFile handoff is enabled, and so are the H03
  [reads before the loader lock](BENCH.md#h03-reads-before-the-loader-lock). Keep waits
  inside the loader and G10 independent stacks disabled in ordinary builds, and
  H08 timer preemption limited to the [text conversions of H08b](BENCH.md#h08b-text-conversions),
  the [other text calls](BENCH.md#speed-of-text-calls) of KERNEL32
  the [return from SendMessage of H08c](BENCH.md#h08c-sendmessage)
  the [drawing calls of H08d](BENCH.md#h08d-drawing)
  and [USER32's window and drawing calls](BENCH.md#windows-and-drawing-of-user32).
  Enabling one requires its own compatibility and cost
  checks. [G10d](plan/vxd.md#blocking-vxd-calls) is done in the lab. A
  real driver that blocks in a call remains a prerequisite for that
  driver path. It can proceed independently of this merge.

Record the exact tested revisions in the PR. If either branch moves,
compare the resulting tree, renew CI and repeat the affected checks.
After squash, verify the main tree and its CI before closing integration.

### Next checks

Stage 0 of the [486 responsiveness work](#responsiveness-on-the-486)
has a [local QEMU reference](BENCH.md#stage-0-on-the-486). The physical
486 and full CI remain unverified. Three original
desktop boots supply 17 metrics. [Serial compatibility runs](BENCH.md#serial-compatibility-controls)
passed after two audio failures. The follow-up [localized the write
pause and compared VxD wakes with SE](BENCH.md#stage-0-follow-up).
Use the fixed I09 values and fresh controls for the current H02b work.
Finish the
[compatibility checks](testing/win32.md#responsiveness-on-the-486) and
resolve the remaining variation before accepting a new switch point.
Track [independent file system issues](plan/win32.md#file-system-follow-up)
separately. Bring one back into the critical path if the new switch
introduces data loss or changes the visible result.
Use [both builds](testing/win32.md#comparing-write-completion-on-the-486)
when checking the final WriteFile pass. If the kernel drained the
cache, direct callers can now yield by default after the last
successful chunk. Build the control with `-DK32_WRITE_PASS=0`.
Driver waits and waits inside the loader are still experiments.

| Task | Evidence | Next check |
|---|---|---|
| I09 compatibility | [Serial tests](BENCH.md#serial-compatibility-controls) passed 3/3 after two audio failures with elevated QEMU priority and a longer timeout (202–228 s against 180 s in CI). The KFS and shared checks repeated the [display tests](BENCH.md#i09-on-86box). [Game rates](BENCH.md#i09-game-control) on the shared check stayed within 0.52% of I09 and 0.88% of KFS. | Rebuild the full fixture, [save a reference for the pinned QEMU](testing/win32.md#establishing-a-separate-desktop-reference) and run unfiltered CI. |
| I09 timing | [All four images](BENCH.md#h02b-default-desktop-and-memory) exceeded the fixed boot limit. [Request 7](BENCH.md#h02b-request-7) wrote two FAT sectors. Outside halt intervals it took 1.142–1.461 ms on all three desktops. | Check host and virtual clock effects. Keep the original limits. |
| H01 | Done ([#589](https://github.com/Ultrarr/win98rw/pull/589)): [the 100 system-library entries](testing/win32.md#wine-system-dll-entries) run to their end, no crash, hang, time-out or heap damage left. History: [Wine DirectX](BENCH.md#h02b-wine-controls) matched expectations for 24/124 cases on Pentium III, including seven expected crashes. The separate 23-case H01 heap sequence passed three times. | The remaining differences are [H11–H16](plan/win32.md#h-stability-and-compatibility), one area each. |
| H02a | The [lifetime fix](BENCH.md#h02a-desktop-and-compatibility) passed three main boots. | Keep the [SE file controls](BENCH.md#h02-controls-on-windows-98-se), including the existing large INI difference. |
| H02b files | [Handle, count and persistence tests](BENCH.md#h02b-default-file-checks) passed. Earlier builds [without the final pass](BENCH.md#h02b-default-compatibility) and [with it](BENCH.md#h02b-main-group-on-plain-486) passed three main boots each. | Follow the [write checks](plan/win32.md#h02b-write-checks). [Final handoff](BENCH.md#h02b-final-writefile-handoff) passed the reuse check and three local 140-check boots above the CI timeout. [Desktop](BENCH.md#h02b-desktop-with-the-final-pass) met all 17 median limits. [Current FILECTRL](BENCH.md#h02b-write-pass-on-growth9) completed 63, 63 and 59 reads with the new default. Keep the no-pass control. |
| H02b capacity | [NODECAP](BENCH.md#h02b-capacity-check-before-create) reproduced the empty file on I09, H02a and H02b. The KFS check preserved 124 opens and allowed a retry. [Three main boots](BENCH.md#h02b-capacity-check-compatibility) passed. | [SE opened 8192](BENCH.md#h02b-capacity-on-windows-98-se) without reaching its limit. [Desktop](BENCH.md#h02b-capacity-check-desktop) passed 16/17 fixed checks, with boot still over. [Copy medians](BENCH.md#h02b-matched-copy-profiles) changed by less than 0.3% against H02b in each mode. The [4 KiB timer](BENCH.md#h02b-4-kib-timer-repeat) changed by +13.5 ms in six pairs but −8 ms in the last three. [All six orders](BENCH.md#h02b-kfs-check-in-all-six-orders) gave +1 ms over 12 rounds, including one unexplained 255 ms peak. The [FATFSD trial](BENCH.md#h02b-fatfsd-on-the-486) left neither rejected name behind. [Alias, replace and DOS remount](BENCH.md#h02b-normal-fatfsd-operations) passed on all four builds. [Trial medians](BENCH.md#h02b-fatfsd-operation-cost) stayed within 0.62% of KFS. [Ten file boots](BENCH.md#h02b-shared-check-on-the-486) passed with the shared check. [FSDCAP](BENCH.md#h02b-fsdcap-on-three-kernels) failed on I09 and KFS and passed with the shared check. [Three main boots](BENCH.md#h02b-shared-check-compatibility) passed locally, all above 180 s. [Desktop](BENCH.md#h02b-shared-check-desktop) passed 17/17 against KFS and 16/17 against fixed I09. Boot remained 8.28% above fixed I09. [Copy](BENCH.md#h02b-shared-check-disk-and-loader) took 4228 ms against 4251 on fresh KFS and 4048 on fixed I09. [FATFSD cost](BENCH.md#h02b-shared-check-operation-cost) changed by −0.67% to +0.63% against fresh KFS. |
| H02b recovery | Done ([#550](https://github.com/Ultrarr/win98rw/pull/550)): [disk faults](BENCH.md#h02b-disk-faults-on-the-ordinary-build) are reported and lose nothing in the ordinary build, and [#678](https://github.com/Ultrarr/win98rw/pull/678) did the same for [the caches of USB drives](BENCH.md#h02b-drive-caches-behind-usb-and-ifsmgr). Open cases are in the [write checks](plan/win32.md#h02b-write-checks). History: [Commit errors](BENCH.md#h02b-commit-errors) were lost at two layers. [Failed background transfers](BENCH.md#h02b-failed-background-transfers) left 34680 incorrect bytes after reboot on the original control and zero in the trial. | [One immediate retry](BENCH.md#h02b-operations-after-close) preserved rename and delete in the tested sequence. [One extra file node](BENCH.md#h02b-capacity-for-a-second-volume) allowed one file on a second volume in the model and [on the 486](BENCH.md#h02b-two-volumes-at-the-node-limit). [Remount trials](BENCH.md#h02b-remount-through-ifsmgr) retained pending changes. [Two-disk cache controls](BENCH.md#h02b-two-disks-and-direct-writes) exposed overwritten cache entries after a rejected direct write. [Partial transfers](BENCH.md#h02b-partial-direct-writes) still exposed one stale sector while held. [Refusing a direct overwrite on the 486](BENCH.md#h02b-rejected-direct-overwrite-on-the-486) lost a pending 32 KiB write. [Media model](BENCH.md#h02b-media-replacement-model) ruled out relying on the packet address or FAT serial alone. [Simultaneous directory failures](BENCH.md#h02b-simultaneous-directory-failures) retained all 128 updates in the private models. [Partial writes on the 486](BENCH.md#h02b-partial-overwrite-on-the-486) preserved the pending 32 KiB in the trial. A [second failure during flush](BENCH.md#h02b-second-failure-during-flush) required a separate retry fix. [Checking each sector twice](BENCH.md#h02b-cost-of-checking-the-write-range) added 5.67%. [Counting references](BENCH.md#h02b-direct-write-fix) preserved the pending bytes with +0.38% against fresh shared and +1.42% against fresh I09. [A second failed transfer on the 486](BENCH.md#h02b-consecutive-errors-on-the-486) lost 32768 and 25088 bytes. Only the full trial reported error 31. [A bounded drain](BENCH.md#h02b-partial-drains-and-full-cache) lost up to 4096 bytes even with the synchronous flush fix. [Three dwrite main boots](BENCH.md#h02b-direct-write-compatibility) passed locally above the CI time limit. [FILECTRL](BENCH.md#h02b-reader-progress-across-four-builds) stalled on 3/4 boots here and on I09, 2/4 on shared and 0/4 with the optional pass. [Desktop](BENCH.md#h02b-direct-write-desktop-and-memory) met 16/17 fixed limits and all fresh limits. [Graphics and game](BENCH.md#h02b-direct-write-graphics-and-game) matched the expected HAL outcomes and all four previous unlock counts. [Copy](BENCH.md#h02b-direct-write-disk-and-loader) took 4288 ms vs 4032 on fresh shared, with a paired change of −32 ms. Check the _hread timer (+8 ms) and INI gap (+7 ms). Verify retry and actual media changes. |
| H02b retry | Done ([#550](https://github.com/Ultrarr/win98rw/pull/550)), drive flush failures included. History: [Working cache](BENCH.md#h02b-retry-and-delayed-completion) recovered delayed completions. [Commit by disk](BENCH.md#h02b-commit-errors-by-disk) passed 96 host cases with unchanged KERNEL32 exports. | [Two background ATA faults](BENCH.md#h02b-background-retry-after-cold-boot) left 34680 wrong bytes on I09 and dwrite and none on save7 after cold read. [Two disks](BENCH.md#h02b-explicit-commit-on-two-ata-drives) matched after retry. Only retry8 reported both errors on the right disk. [File controls](BENCH.md#h02b-retry-file-controls) passed ten boots and 15 FAT checks. Three integration boots passed 140 checks each. [Desktop](BENCH.md#h02b-retry-desktop-and-memory) met 17 limits but used one more page. Test aligned ATA buffers and the [IFSMgr commit result](BENCH.md#h02b-ifsmgr-commit-results) in guests. [Partial appends](BENCH.md#h02b-partial-append-and-reserved-clusters) left 12 wrong lengths and 19 excess chains in the retry8 model. On the 486, grow9 preserved 511 accepted bytes and freed 16 surplus clusters. Compare normal workloads with I09 and retry8. [Holding the directory sector](BENCH.md#h02b-holding-the-directory-sector) preserved the final size on memory disks. Its [cost and the drive flush failures](BENCH.md#h02b-disk-faults-on-the-ordinary-build) are measured. |
| H02b pauses | The [first repeat](BENCH.md#h02b-isolated-write-repeat) gave 43 ms. [Current kernel](BENCH.md#h02b-write-pass-on-growth9) with the new default reduced the median gap from 1630 to 53 ms. [64, 128 and 256 sectors](BENCH.md#h02b-flush-batch-sizes) cut the median flush gap from 237 to 10, 63 and 123 ms. | [Concurrent reads](BENCH.md#h02b-reading-during-flush) completed 8 and 3 block checks at 64 and 128 sectors. [Close and reuse](BENCH.md#h02b-closing-during-flush) returned error 6 on both batch sizes. [Final write failures](BENCH.md#h02b-failed-writes-during-flush) lost data despite success. The private retry recovered both files. Done ([#587](https://github.com/Ultrarr/win98rw/pull/587)): in the ordinary build the [background write-back does an explicit flush](BENCH.md#h02b-flush-in-the-background), gaps 1–2 ms in place of 40–640, and it [reports both](BENCH.md#h02b-disk-faults-on-the-ordinary-build). |
| H02b controls | [Nine raw pairs](BENCH.md#h02b-copy-on-full-disk-copies) gave +2.8% against H02a and +6.0% against fixed I09. The latest I09 was slower still. | [Alternating modes](BENCH.md#h02b-matched-copy-profiles) put full copies 285.5 ms behind snapshots by paired median. Review the _hread timer, 4845 ms copy and [31 ms INI gap](BENCH.md#h02b-ini-repeat). |
| H03a–b | Done ([#551](https://github.com/Ultrarr/win98rw/pull/551)): [the loader's reads come into the disk cache before its lock is taken](BENCH.md#h03-reads-before-the-loader-lock), and first loads pause others for 1–4 ms instead of 21–147. [Program starts](BENCH.md#h03-program-starts) went from 140 to 22 ms (#561). The [first window](BENCH.md#h03-the-first-window) of FM.EXE went from 165 to 36 ms (#564). History: The [isolated loader repeat](BENCH.md#h03a-section-read) showed progress only on first loads with throttled IDE at higher latency. [Rollback](BENCH.md#h03b-wait-before-rollback), [156 callbacks](BENCH.md#h03b-loader-ownership-and-callbacks) and [57 stops in W32TEST](BENCH.md#h03b-w32test-with-forced-waits) preserved the controls. | [100 repeated loads](BENCH.md#h02b-loader-clocks-in-the-same-boot) increased the longest worker gap in all three pairs against H02b. [All six orders](BENCH.md#h02b-timer-during-repeated-loads) gave +1 ms for the gap and +15.5 ms for timer lateness, which rose in all 12 pairs. [All 18 peaks](BENCH.md#h02b-timer-wake-locations) occurred within the load loop. The instrumented repeat gave +3.5 ms in six pairs. [Shared check vs KFS](BENCH.md#h02b-shared-check-in-all-six-orders) gave −1 ms for the worker gap and +9 ms for timer lateness by paired median across 12 rounds. [Normal owner exit](BENCH.md#h03b-normal-owner-exit) matched SE after both attach outcomes. [Forced exit](BENCH.md#h03b-forced-owner-exit) left the same handle visible on all four systems. [Competing loads before open](BENCH.md#h03b-competing-loads-before-open) matched SE in both cases. [Process attach](BENCH.md#h03b-process-attach-after-forced-exit) did not run again until a new process. The waits are outside provisional imports and callbacks, with cleanup and Win16 refusal verified. |
| G10a–b and H08a | [Tracing](BENCH.md#stage-0-follow-up) reproduced the wake-order difference and found shared code with a runnable peer. [Stack samples](BENCH.md#g10b-synchronous-stack-samples) give a lower bound. | [The code 1 round trip](BENCH.md#g10b-synchronous-stack-round-trip) passed including forced refusal. Check interrupts, nesting and cost before suspension. Keep timer preemption separate. |

The three device and game checks below can run independently. Use
separate disk copies and build directories. Compare with Windows 98 SE
on the same profile.

| Where | Start here | What decides the next step |
|---|---|---|
| 86Box | [C · Rage and AGP](plan/display.md#c-rage-and-agp) | Stage C is done: BASE on Rage Pro, LT Pro and XL, the GART and SE's 28 MiB nonlocal heap with SE's placement (C06c). D04 runs an ATI Radeon 7000 BIOS on QEMU; win98rw sets up the PCI GART and CP as SE and [both stop at the CP start there](testing/radeon.md#with-an-ati-video-bios) (QEMU has no CP). |
| 86Box and QEMU | [B · games](plan/games.md#b-games) | Keep the [Diablo restart](GAMES.md#diablo-restart-on-qemu) (B10, plays as on SE) and [Rally panic and file fixes](GAMES.md#colin-mcrae-rally-kernel-panic) as controls. System Shock 2 (B12) waits for a copy without SafeDisc. Preserve the verified Porsche and GTA paths on their tested profiles (B13–B14). StarCraft and Brood War (B15), Age of Empires (B17), Tomb Raider II (B18) and LEGO Rock Raiders (B19) play as on SE. Keep B02 through B09 as controls. |
| QEMU | [G · storage and driver packs](plan/vxd.md#g-storage-and-driver-packs) | [G09](plan/vxd.md#g09-directsound-vxd) passed on ES1688 in 86Box, and [waveOut plays as on SE](testing/sound.md#es1688-waveout-against-windows-98-se) (#680). The section has no open item left except a real driver that blocks in DeviceIoControl ([G10](plan/vxd.md#blocking-vxd-calls)). [G05](cleanroom/isofs.md#vcdfsd-comparison-g05) is done: the stock CDFS mounts the disc and reads as on SE, also after [disc changes and with audio discs](cleanroom/isofs.md#disc-change-and-audio-disc-comparison-g05) (#571). |

A reproducible kernel panic, hang or heap corruption takes priority. The
[H01 diagnostic runs](testing/win32.md#wine-sequence-through-d3d9-stateblock)
did not reproduce the damage. Keep the test order when investigating a recurrence.

### Responsiveness on the 486

Keep the 486 with 20 MiB usable while I/O, drivers and other programs
are busy. Preserve Win32 and VxD calling conventions, fixed DLL bases
and Win16 serialization. Use the [486 comparison procedure](testing/win32.md#responsiveness-on-the-486)
at every step.

| Order | Work | When to move on |
|---|---|---|
| 0 | [I09](plan/hardware.md#i-performance), [H02 and H03](plan/win32.md#h-stability-and-compatibility), [G10a](plan/vxd.md#blocking-vxd-calls) and [H08a](plan/win32.md#system-dll-preemption) | Save the baseline. Measure disk and loader waits separately, reproduce a VxD wait and identify safe points for another thread to enter. |
| 1 | [H02a–b and H03a–b · disk and loader](plan/win32.md#disk-and-loader-waits) | Let other threads run at explicit points. Prove the same file contents, errors and DLL lifetime, with shorter stalls. |
| 2 | [G10b–d · blocking VxD calls](plan/vxd.md#blocking-vxd-calls) | [QUEUEVXD](BENCH.md#g10c-three-waiters-on-one-semaphore) matched SE for three independent callers, including reprioritization during a wait. G10b is done. [Caller state and fault recovery](BENCH.md#g10b-caller-state-and-page-faults) passed with two processes and the [stack policy](BENCH.md#g10b-stack-policy) is one page per waiting call. The [dynamic queue](BENCH.md#g10c-dynamic-queue-on-486) resumed 40 callers on an 8 MiB guest. G10c is done: [posts during enqueue, deeper nesting and unrelated IRQs](BENCH.md#g10c-posts-during-a-wait-and-unrelated-interrupts) released one caller per token. [Burst signals, IRQ0 and deferred thread exit](BENCH.md#g10d-burst-signals-and-deferred-termination) passed in the lab with one SE order variation. [LIFEVXD](BENCH.md#g10d-device-interrupts-and-process-exit) exercised IRQ3/4, priority handoff, delayed close and child exit. The lab defaults follow SE. Unload retry and switching inside the service are separate experiments. [VXTEST](BENCH.md#g10d-external-termination-and-nested-calls) exercised TerminateProcess, nested waits and three opens. [VCTEST](BENCH.md#g10d-controlled-termination-on-486) matched SE return order for one and three waiters, mixed completion and a busy child in its EXE at 8 and 20 MiB on win98rw. A [late post after reopen](BENCH.md#late-signal-after-reopening-the-parent-handle) now completes beyond 30 seconds. [Ordinary calls](BENCH.md#g10d-suspended-controllers) stayed within one tick per 128 calls of the previous queue and 2.07–2.51% above the initial 486 reference. In [VDTEST](BENCH.md#g10d-overlapping-process-exits), a second child completed and unloaded its driver while the first waited for a separate signal. With the first signal withheld, the first child stayed pending for over 31.5 s on SE and win98rw. [Suspended primary threads](BENCH.md#g10d-suspended-controllers) matched SE through termination and ordinary resume. G10d is done: [disk waits, shared owners, armed callbacks and missing completions](BENCH.md#g10d-disk-waits-shared-owners-and-missing-completions) matched SE. Follow the [G10d termination rule](plan/vxd.md#termination-during-a-driver-wait). Reproducing the SE timer race is outside the compatibility goals and does not block H08b. ESDI_506 and VOLTRACK ran on private IOS stacks. Verify a blocking real driver before enabling a driver path. |
| 3 | [H08b–d · system DLL preemption](plan/win32.md#system-dll-preemption) | H08b is done ([#555](https://github.com/Ultrarr/win98rw/pull/555)): [text conversions](BENCH.md#h08b-text-conversions) in KERNEL32 let others run, as on SE. H08c is done ([#572](https://github.com/Ultrarr/win98rw/pull/572)): [SendMessage](BENCH.md#h08c-sendmessage) does when it returns to the program. H08d is done ([#576](https://github.com/Ultrarr/win98rw/pull/576)): so do [the drawing calls](BENCH.md#h08d-drawing) of GDI32, and a picture drawn pixel by pixel lets them in between its rows, as [long lines, polygons and fills](BENCH.md#long-drawing-calls) do between their parts ([#585](https://github.com/Ultrarr/win98rw/pull/585)). For another call, start with one measured operation. Extend timer preemption only to code whose shared state and callbacks have passed forced interleavings. |

Start with explicit waits because the caller can finish updating its
state before it yields. A VxD may wait several calls deep, so check its
entire call chain before suspending it. Timer preemption can expose
partly updated objects even between two instructions. Test that change
last, separately from the new ring-0 stacks. If a baseline shows no
stall, record the control and move on without changing that path.

### Work by area

| Area | Order and scope |
|---|---|
| [A · 2D and GDI](plan/games.md#a-directdraw-and-gdi) · [B · games](plan/games.md#b-games) | Keep the paired graphics checks as controls. Follow real calls through a scene, a mode or focus change, exit and restart. |
| [C · Rage and AGP](plan/display.md#c-rage-and-agp) · [D · Radeon](plan/display.md#d-radeon-and-mobility) · [E · other adapters](plan/display.md#e-other-display-drivers) | Keep the Stage C results as controls. D04 needs an RV100 command processor. Apply the D08 package and subsystem checks before testing Mobility cards. |
| [F · sound](plan/directx.md#f-sound) · [G · storage and driver packs](plan/vxd.md#g-storage-and-driver-packs) | Verify installation through first use. Exercise additional volumes without changing the boot disk path. |
| [H · compatibility](plan/win32.md#h-stability-and-compatibility) · [desktop](plan/shell.md#h-desktop-tools) | Follow failures in applications, drivers and installers. Use the [486 work order](#responsiveness-on-the-486) for disk, loader, VxD and system DLL waits. |
| [I · performance](plan/hardware.md#i-performance) · [J · hardware](plan/hardware.md#j-laptop-preparation) | Keep measuring in CI. Defer NFS II SE tuning. Stay on emulators until hardware testing is explicitly authorized. |
| [K · hardware 3D](plan/directx.md#k-hardware-3d) | Last, after laptop validation. Use the installed driver's callbacks and keep software rendering available. |

For a change, start with the [module guide](README.md) and the
[smallest relevant check](BUILD.md#focused-builds-and-tests). Update
the task and its [evidence](README.md#keeping-the-documentation-current)
in the same PR.

## Stages

Open a stage number for completed work and remaining tasks.

| # | Stage | Status |
|---|---|---|
| <a id="stage-1-test-bench"></a>[1](plan/bench.md) | Test bench: container build, CI, tests in QEMU, 86Box profiles, the Windows 98 reference | done |
| <a id="stage-2-kernel-instead-of-vmm32"></a>[2](plan/kernel.md) | Kernel instead of VMM32: V86, XMS, EMS, DPMI, VCPI, DOS machines, its own disks, CD-ROM drives, USB and the swap file | done; an outer DPMI client's interrupt handlers run while a nested client does, [as in SE](testing/dos.md#a-dpmi-program-started-by-another) (#566) |
| <a id="stage-3-vxd-drivers"></a>[3](plan/vxd.md) | VxD drivers: LE loader, VMM services, the built-in VxDs (IOS, IFSMgr and VCACHE among them), registry and SYSTEM.INI | `SB16.VXD`, display mini-VDDs and Windows 98's disk drivers run, Win32 programs reach VxDs, file system drivers mount volumes; [stock VFAT](cleanroom/ifsmgr.md#stock-vfat-on-a-second-volume) and the [built-in FAT FSD](cleanroom/fatfsd.md) work on a second [FAT12, FAT16 or FAT32 volume](cleanroom/fatfsd.md#fat12-and-fat32). The [Windows 98 SE CD-ROM drivers](cleanroom/ios.md#g01-cd-rom-reads-on-qemu) serve ISO reads on QEMU and its [CDFS](cleanroom/isofs.md#windows-98s-cdfsvxd) mounts discs. The [real-mode part](cleanroom/vxd-services.md#22-static-loading-and-real-mode-initialisation) of static VxDs runs |
| <a id="stage-4-win32"></a>[4](plan/win32.md) | Win32: the system DLLs, processes, threads, exceptions; the Win16 that drivers and installers need | Winamp, IrfanView, 3DMark99 Max, 3DMark2000, PCMark2002 and the Windows games of [GAMES.md](GAMES.md) run, most of them installed by their own InstallShield setup; the Visual C++ runtimes install, 16-bit installers and property pages of drivers run; left: see [stage 4](plan/win32.md) |
| <a id="stage-5-shell-and-programs"></a>[5](plan/shell.md) | Shell and programs: SHELL, FM, CONTROL (with the Device Manager), REGEDIT, the DOS window | first versions done; DOS games run in the DOS window or full screen ([GAMES.md](GAMES.md)) |
| <a id="stage-6-directx-and-drivers"></a>[6](plan/directx.md) | DirectX 1–9 and display and sound drivers | Software rendering and sound work. Cirrus, S3 and ATI have installed-driver results on specific profiles. See the [display matrix](plan/display.md), [games](plan/games.md) and [sound checks](plan/directx.md#f-sound) |
| <a id="stage-7-real-hardware-and-speed"></a>[7](plan/hardware.md) | Real hardware and speed | [Creating, painting and closing a window](plan/hardware.md#i-performance) takes less time than on Windows 98 SE on all three QEMU profiles. CF/SD images, logging, APM and a serial link are available. Laptop validation remains open |

## Reliability

What must not happen whatever a program does: a kernel PANIC, a lost
registry, one program stopping the others. Done (#69–#74):

- Running out of memory fails one request (a DPMI or XMS error, a VM that
  does not start, a VxD allocation that returns 0) and takes nothing that
  was promised to committed pages.
- Memory is charged when it is committed: stack and heap reserves and
  `MEM_RESERVE` regions are address space only.
- Bad pointers and stacks of a DPMI client fault the client, not the
  kernel. A Win32 program gets an access violation it can handle, and
  its [first stack overflow](testing/win32.md#a-programs-own-stack-overflow)
  too; a thread whose stack cannot take the exception ends only its
  process, [also when it has windows](testing/win32.md#the-end-of-a-program)
  (H10).
- A failed DLL load leaves nothing behind; the last `FreeLibrary`
  unloads.
- The registry reaches the disk two seconds after the last change (ten
  after the first while a program keeps writing), when a program that
  uses it ends and on `RegFlushKey`. Names over 255 characters and values
  over 65535 bytes are refused: the hive format has 16-bit lengths.
- Open files: KERNEL32 asks DOS for a table of 100 handles; how many can
  really be open is `FILES=` in `FDCONFIG.SYS` (our images say 40).
- Each Win32 process has its own current directory.
- A memory hole below 16 MiB (a BIOS setting for ISA cards) is left
  alone.
- Sizes are checked without wrap-around, a process's loads and unloads
  are one at a time (a loader lock), client stacks and real-mode call
  structures are checked before the host touches them.

- Tables grow on demand instead of being fixed: KERNEL32's, USER32's
  and GDI32's (#168, stage 4) and the DPMI host's (#172,
  `kernel/dpmi.c`, `host_grow`, kernel heap, per host): memory blocks
  (up to 16384, for all processes together, so also the `VirtualAlloc`
  regions), address spaces (254) and threads (1024). W32TEST and
  GUITEST hold 2000 events, 40 processes, 100 threads, 1000
  reservations, 3000 GDI objects and 1600 windows at once.
- Programs can commit more memory than the machine has: the swap file
  backs the promise ([SWAP.md](SWAP.md)).
- A disk access does not stop every thread (#257, #289, #587): a file call, a
  page of the swap file or of a program's file, a DOS VM's redirector
  call or a CD read that misses the cache gives its caller up while the
  drive reads in the background, and is made again then
  ([cleanroom/disk.md](cleanroom/disk.md#10-waiting-for-the-disk-without-stopping-the-others)).
  So do a write that waits for room in the cache and `FlushFileBuffers`.

Left:

- [ ] The LDT stays at 1024 selectors per DPMI host (one per thread's
  TEB; nested DOS clients share them)
- [x] Internal reads, module loads and writes stalled the desktop. Done ([#667](https://github.com/Ultrarr/win98rw/pull/667)):
  [INI files, pictures, icons, sounds, COM servers and the FAT](BENCH.md#reads-and-writes-inside-the-system)
  now pause others for 1 to 22 ms instead of 31 to 90, SE 7 to 77. Module loads (1 to 3 ms) and an
  [explicit flush](BENCH.md#h02b-flush-in-the-background) were done before. What is left is
  listed there.
- [x] The three pauses that were left after it. Done ([#676](https://github.com/Ultrarr/win98rw/pull/676)):
  [the first sound](BENCH.md#the-pauses-left-after-internal-reads) since the start 103 to 8 ms, FM.EXE's first window 69 to 20 (SE 24),
  and big writes with 8 MiB of memory 268 to 3. That last one was the memory for the program's buffer: it waited for the
  disk cache and the swap file. A swap file that grows still stops everybody.
- [x] First starts from a slow disk or CD. Done ([#683](https://github.com/Ultrarr/win98rw/pull/683)): [a program found along PATH, a font's first text
  and loads from a CD](BENCH.md#first-starts-path-fonts-and-cds) stop others for 3 to 17 ms instead of 36 to 1010, SE 10 to 24.
- [ ] VxD waits can service interrupts and events but
  cannot suspend a ring-0 thread. A long call in shared DLL code can
  hold up all Win32 threads. See the [ordered work](#responsiveness-on-the-486).

## Known problems

- [System Shock 2](GAMES.md#other-startup-failures) installs and its panel
  exits, but its SafeDisc 1 loader faults at 0042424Ch reading the
  interrupt table. SE rejects the same disc image (B12).
- The [second BASE desktop on PCI](plan/games.md#a-directdraw-and-gdi)
  after text mode hangs on both systems in 86Box 11669. Use fresh boots
  for independent runs.
- With the [ATI video BIOS on QEMU](testing/radeon.md#with-an-ati-video-bios),
  both systems wait for the RV100 command processor during EnableDevice.
  QEMU does not emulate it.
- Below 5 MiB of RAM programs start with heavy paging, and below 6 MiB no
  DOS window opens ([minimum memory](LOW-MEMORY.md)).
- In VM 1 `SB16.VXD` takes the program for Windows (the system VM) and
  keeps the IRQ to itself: DOS games with the sound VxD must be run in a
  DOS window.
- The shared heap's block list looped during Wine's Direct3D 9 state
  block test while #239 was in work. #252 fixed several COM lifetime
  bugs. Five consecutive runs of that test in isolation with the
  [heap checker](testing/win32.md#heap-damage) showed no heap damage
  (14,463 checks and 89 known failures per run). The original sequence
  of tests remains relevant. W32TEST now checks heap ownership and
  block reuse independently.
- QEMU's own limits, met in several DOS games (not ours, the same in
  plain FreeDOS there): its Sound Blaster 16's digital output is not
  found by some sound drivers, and a CD image has one data track, so
  games that check their audio tracks or play music from them need
  86Box with a cue sheet or a real drive ([GAMES.md](GAMES.md)).
- DOS windows, left as they are for now:
  - planar VGA graphics drawn from protected mode, mode 0Fh and VESA
    modes are not shown in a window: the program waits for the full
    screen or goes there by itself;
  - a DOS program started by a console Win32 program runs in VM 1 and
    the desktop waits until it ends.

## Decisions

- **Clean-room.** Code is written from specifications, public
  documentation and observed behaviour, never from disassembled or
  decompiled code; the same rule applies to vendor drivers
  ([CLEANROOM.md](CLEANROOM.md)).
- **Toolchain and QEMU:** always the latest releases.
- **CPU builds:** one each for the 486, the Pentium MMX and the Pentium
  II/Crusoe. P6 instruction emulation is only turned off by a switch,
  never automatically.
- **Disks:** the kernel serves IDE disks and FAT itself; an
  IOS-compatible layer on top of it loads Windows 98's own disk drivers,
  while a CF card or disk in the IDE slot stays on the kernel's driver.
- **Running on hardware:** the system disk image on a CF or SD card in an
  IDE adapter, booting straight into the desktop with no install step. A
  1.44 MB floppy is not the main medium. For a disk that stays in the
  computer there is a simple [installer](SETUP.md) on a CD or a USB stick.
  It uses a partition that is already formatted; partitioning, formatting
  and updates that keep the settings are not started.
- **Hardware-specific drivers.** Use Windows 98, OEM or vendor packages
  for individual chips, cards and controllers. Do not write new drivers
  for particular devices. Fix installation, resource reporting and
  driver interfaces in win98rw. Keep existing modules for fallback and
  comparison. Keep vendor files on private test disks.
- **System drivers.** We can implement common services and drivers for
  whole classes of devices or file systems. For example, a FAT driver
  can mount a volume through IFSMgr and issue block requests through
  IOS without knowing which controller serves it. The kernel keeps its
  existing FAT path for volumes it already serves.
- **Wine** is a source of API semantics and compatibility tests, not a
  back end; its code is used only where
  [../THIRD_PARTY.md](../THIRD_PARTY.md) lists it.
- **Third-party benchmarks** (3DMark, PCMark) are measured on the Pentium
  MMX profile only.
- **The Windows 9x path first:** programs run the way they do on
  Windows 98 (WinDirect, `QT_Thunk`, Win16 USER and GDI for GTA), not
  through NT-style substitutes; the NT kernel layer (WDM) is there only
  for drivers.
- **Vendor calls.** Keep the [named function numbers](../common/vendor/)
  at the call sites and the registers visible. Preserve the Windows 98
  calling convention where it applies. Keep the existing HAL and HEL
  split and [DirectDraw certification policy](cleanroom/ati-base.md#directdraw-certification).
- **One input state for the whole system.** The active window, the focus,
  the capture and the key state are not kept for each thread as on
  Windows 98 SE. That is put off until a program is found that suffers
  from it ([H20](plan/win32.md#h-stability-and-compatibility)).
- **Win16:** 16-bit Windows 1–3 applications are not a goal. What
  Windows 98 drivers and their installers need in 16-bit code (MMSYSTEM
  MIDI, COMMCTRL, SETUPX, vendor setup programs) is built in.
- **Settings.** Use the [Control Panel](SETTINGS.md) for normal settings.
  Keep [diagnostic overrides](SETTINGS.md#diagnostic-switches-outside-the-control-panel)
  separate.
  Unloading the desktop for a DOS game is off by default; TrueType for
  the system's text is on.
- **Documentation** is in English, except the comparison with Windows 98 in Russian ([README.md](README.md)).
- **Modems and networking** (VCOMM, NDIS) are not planned.
- **Memory protection.** General page protection is not planned for
  offline game machines. `VirtualProtect` and `VirtualQuery` answer as
  Windows 98's ([rules](testing/win32.md#less-common-exports)), but the
  pages stay open, except that
  it [guards a stack again](testing/win32.md#a-programs-own-stack-overflow).
  `PAGE_GUARD` is refused, as there. The [first page](STRUCTURE.md#address-space) is
  guarded for Win32 program code (#411), in addition to W32RUN's data
  selector limit at 3FFh (#264).
- **VCPI** only for a DOS program that has the machine (no desktop, no
  other VM), as Windows 98's MS-DOS mode; never in DOS windows, where
  Windows 98 has none either ([VCPI.md](VCPI.md)). A program that asks
  for it in a window is told there is none, and only one that then gives
  up is offered MS-DOS mode (the desktop ends and comes back).
- **Missing Win32 and Win16 functions** are implemented for real, not as
  stubs. A call fails with "not implemented" only where Windows 98's own
  does, or as a logged safety net for what is not done yet.
- **A DOS program's DPMI memory:** half the RAM by default, no more than
  what is free less 4 MiB, 64 MiB at most ([SETTINGS.md](SETTINGS.md)).
- **Test images** are hard disk images with no size limit: what matters
  is what they can check ([STRUCTURE.md](STRUCTURE.md#test-disks)).
- **Game speed** is measured by hand on the Pentium MMX profile, not in
  CI ([BENCH.md](BENCH.md#games)).
