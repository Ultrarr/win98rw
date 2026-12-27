# Stage 3. VxD drivers

[All stages](../PLAN.md#stages) · [Work order](../PLAN.md#work-order)

Done:

- LE loader, INT 20h dynamic links patched in place, VM control blocks,
  life cycle messages, V86 and PM APIs. The VMM service table uses
  Windows 98 numbering. For a [missing service](../VXD-SURVEY.md#vmm-service-coverage)
  the kernel logs its name on first use and returns CF (`kernel/vmm.c`).
  `tools/mkvxd.py` builds our own VxDs from ELF (#7, #8, #10, #39).
- Built into the kernel instead of the Windows 98 ones: VPICD and VDMAD
  (#9), CONFIGMG and MMDEVLDR (#11), VXDLDR and V86MMGR (#33), VDD with
  the mini-VDD table (#39), CONFIGMG's display devnode (#64). Written
  from the specifications in [cleanroom/](../cleanroom/).
- Configuration as in Windows 98: `SYSTEM.INI` (`[386Enh] device=`) and
  the registry; CONFIGMG finds a device's driver through
  `HKLM\Enum\<id>\Driver` and loads it (#17).
- The Windows 98 `SB16.VXD` gets the card as a Plug and Play device, and
  DOS programs in a DOS window play through it.
- `DeviceIoControl` from Win32 programs to VxDs (#134,
  [cleanroom/dioc.md](../cleanroom/dioc.md)).
- What the display and sound VxDs of hardware makers link to: page
  services, events and time-outs (#147), the SHELL, VWIN32, VTD, VKD, VMD
  and DirectDraw devices (#149, #154, #157), NTKERN's services for plain
  VxDs (#150), nested execution into a protected-mode driver (#158)
  ([cleanroom/vxd-services.md](../cleanroom/vxd-services.md)).
- `scripts/vxd-survey.sh DIR` runs each VxD of a local Windows 98 on its
  own ([VXD-SURVEY.md](../VXD-SURVEY.md)). Last run (2026-12-08, after
  #184): of 49 VxDs in `SYSTEM` and `SYSTEM\VMM32`, 23 run alone and 26
  with VCOMM loaded first; 7 are built into the kernel; the rest are
  networking and modems, two devices of the `VMM32.VXD` bundle (VFAT,
  VFD), `PCI`, two joystick minidrivers, and two that needed more than the
  loader's 1 KiB global V86 data pool (`NDIS2SUP`, `VRTWD.386`; G06).
  `--iosubsys` puts each in `SYSTEM\IOSUBSYS` for the kernel's IOS: 16
  of the 19 drivers there register, and our IOS does not load `SCSIPORT.PDR`, `HSFLOP.PDR` or `RMM.PDR`.
- Global V86 data as in Windows 98 (G06): up to 16 KiB from the loader's
  resident area, with the DDK's alignment, zero, instance and inquire
  flags; only what was used by the end of initialisation stays resident
  ([vxd-services.md](../cleanroom/vxd-services.md) sections 4.5 and 6.4).
- IFSMgr, VCACHE and VCDFSD are built in (#163, #164); what they do is
  under stage 2.

## G. Storage and driver packs

The [built-in disk and file systems](kernel.md) already serve the boot
volume. Exercise other volumes through shared interfaces. Use copies of
virtual disks for write tests.

| ID | State | Next result |
|---|---|---|
| G01 | Done on QEMU (#523) | [IOS queues and synchronous completion](../cleanroom/ios.md#7-requests) (#518) and [CD-ROM reads through the Windows 98 SE drivers](../cleanroom/ios.md#g01-cd-rom-reads-on-qemu). EDI carries the DCB at configuration and the apparent block size matches the VRP. [IOSTEST check 3](../cleanroom/ios.md#11-testing) also covers invalid IOP layouts. With ESDI_506, CDVSD, CDTSD and VOLTRACK the kernel's FSD mounts Joliet and DOS and Win32 read the test disc on 486 and Pentium III. |
| G02 | Done (#516) | [Mount a second volume](../cleanroom/ifsmgr.md) and check reads, writes, errors and release from Win32, DOS and ring 0. [The test FSD's volume](../cleanroom/ifsmgr.md#10-tests) on the second IDE disk: files written from ring 0, DOS and Win32 are read by the next caller; errors match in all three; a Win32 process, KERNEL32, a DOS program and a DOS VM that end with files and searches open release them (they stayed open before). |
| G03 | Done (#521, #575) | [The shared FAT FSD through IOS](../cleanroom/fatfsd.md) writes D: from DOS and Win32, preserves long names and aliases across a second boot and passes read-only fsck and mtools checks. [FAT12, FAT16 and FAT32](../cleanroom/fatfsd.md#fat12-and-fat32) give programs the same answers as Windows 98 SE, a full disk included. CI covers FAT12 and FAT32. |
| G04 | Done (#520, #575) | [Stock VFAT on D:](../cleanroom/ifsmgr.md#stock-vfat-on-a-second-volume) mounts the second IDE partition. [FAT12, FAT16 and FAT32](../cleanroom/fatfsd.md#fat12-and-fat32) compared with SE: the same answers, clean fsck. This closed data loss in VCACHE, wrong dates, leftover long names and changes not written at power-off. With ESDI_506, DISKTSD and VOLTRACK D: keeps its letter and passes the same run. |
| G04b | Done (#582) | A [removable disk served by an FSD](../cleanroom/fatfsd.md#removable-disks): a USB disk with FAT12, FAT16 and FAT32 changed and taken out with files open passes on the kernel's own file system, the built-in FSD and the stock VFAT, alone and with VOLTRACK and DISKTSD, and answers as SE does. The own file system no longer writes to the wrong disk. Filling FAT32 through VFAT takes 2.8 s instead of 14 (SE 19.6). Zip and SCSI drives are not covered. |
| G05 | Done on QEMU and 86Box (#546, #571) | VCDFSD's service 1 returns the address of a [static block](../cleanroom/isofs.md#vcdfsd-the-shared-data) in VCDFSD, valid as long as Windows runs; services 2 and 3 register and withdraw CDFS's functions. With SE's CD-ROM drivers the stock CDFS stays loaded and mounts the disc itself. [Reads, names, MSCDEX calls and device requests](../cleanroom/isofs.md#vcdfsd-comparison-g05) compared with SE; the differences left are listed there. On the kernel's own ATAPI driver CDFS unloads and ISOFS serves the drive. Disc changes, an empty drive, audio and mixed discs [compared with SE](../cleanroom/isofs.md#disc-change-and-audio-disc-comparison-g05) in both setups. UDF is not covered. |
| G06 | Done (#519) | Identify a VxD that needs real-mode initialisation or a larger global V86 data pool and show which load step becomes possible. [`NDIS2SUP` and `VRTWD.386`](../VXD-SURVEY.md#system-and-systemvmm32) asked 4096 bytes of [global V86 data](../cleanroom/vxd-services.md) and the loader had 1 KiB. Now the pool is 16 KiB and only the used part stays resident (5 KiB with both, 126 bytes for the kernel alone, 1 KiB before); the flags follow the DDK (TESTVXD, VXDTEST 15). `VRTWD.386` now initialises and stops later at the unidentified `INT 2Eh` function 0EBh; `NDIS2SUP` gets its block and stops at the temporary V86 data refused in Sys_Dynamic_Device_Init. Real-mode initialisation: 7 VxDs of the set outside the kernel's built-in ones have a real-mode entry in their LE header (`NDIS`, `NDIS2SUP`, `QEMMFIX`, `VFAT`, `VMCPD`, `VREDIR`, `VSERVER`); the kernel did not call it then (it does since [H09](win32.md)), and none of their results traces back to that: VFAT now runs in G04, see the results by revision ([VXD-SURVEY.md](../VXD-SURVEY.md#real-mode-initialisation)). |
| G07 | Done (#517) | [INF selection](../DRIVERPACK.md#display-coverage-on-the-laptop-profiles) covers ten devices. [Installation on a disk copy](../DRIVERPACK.md#installing-on-a-disk-copy) is automated (`scripts/drvcheck.sh`): DRVINST `/F /A` on QEMU, the driver key, INF and files against host DRVINST, `fsck.fat`, then a restart with a display or sound check. QEMU VGA with BASE `boxv9x` passes after two display fixes; ES1370, Vinyl AC'97 and HDA install as selected; their sound checks failed then (see the issues below). |
| G08 | Done (#457, #458) | [Pack report](#g08-driver-pack-survey) regenerated. [G09a](#g09-directsound-vxd) updates the totals for the DirectSound VxD. |
| G11 | Done (#618, #622, #629, #636, #640, #642, #644, #655) | Services that sound and display VxDs of the driver pack still lacked. The [VMM's](../cleanroom/vxd-services.md#24-handlers-v86-pages-time-slices-must-complete-sections) and those of the [devices](../cleanroom/vxd-services.md#25-devices-next-to-the-vmm-that-sound-and-display-drivers-use) (CONFIGMG, VDMAD, VTD, VWIN32, SHELL, PERF, VMCPD, power management) are there, checked against SE by two probes and APPYTEST: 269 of 300 VxDs now find all they import, and 21 of 41 sound folders are complete. The [VMM numbers left](../VXD-SURVEY.md#the-other-171-numbers) are listed with who may need them. [The drivers themselves in 86Box](../testing/drivers.md#pack-drivers-in-86box): Solo-1, CM8338, SBPCI128, Trio3D/2X, TGUI9660 and Savage4 load and pass SNDTEST or DISPCHK (#629), the sound cards also DSTEST (#655). 3dfx Banshee and Voodoo 3, which stopped the kernel, the `PCI` device (0043h) and [a failing display driver](../cleanroom/vdd.md#when-the-driver-fails): Done (#636). Child nodes of multi-function sound cards and [ISA Plug and Play](../cleanroom/isapnp.md), checked with seven cards against SE: Done (#642). [VGA ports a mini-VDD takes over](../cleanroom/vdd.md#taking-over-a-vga-port): Done (#644). [VMM time-outs in SE's 5 ms steps](../cleanroom/vxd-services.md#how-exact-time-outs-are) instead of 55 ms: Done (#640). |
| G09 | Done | [DirectSound VxD](#g09-directsound-vxd). Sound VxDs link (G09a), ES1688 registers its HAL (G09b) and DSTEST plays through its hardware primary in 86Box (G09c). Ten more pack drivers play the same way (#655). |

### G08. Driver pack survey

**G08a · Service inventory.** Done (#457). At #449 the numeric-only parser in
[drvsurvey.py](../../tools/drvsurvey.py) counted 212 VMM services instead
of 225 because [config.c](../../kernel/config.c) now registers the 13
registry calls (`0x148`–`0x152`, `0x155` and `0x15E`) by
[name](../../common/vendor/registry.h). The parser now resolves
`#define` names at registration sites only, skips comments and strings,
and stops on a name it cannot resolve. It also took built-in VxDs from a
fixed list of files, so IFSMGR, VCDFSD and VCACHE (#170 and later) were
reported as missing devices. It now finds every `struct ddb` that a
`vmm_builtin` call fills. Per device the sets equal those of `d973a3e`,
plus VXDLDR service 15 (`SVC_NOTIFY`) and the three file system devices:
225 VMM services, 524 in all. `make check-survey` covers both
([what is read](../DRIVERPACK-SURVEY.md#what-is-read)).

**G08b · Pack report.** Done (#457, #458). [Tables](../survey/driverpack-tables.md)
for BASE `40ba878` and EXTRA `71694ea` with our DLLs of `build-de1189522d`
and the kernel at #458: VxDs that link 177 of 300, 16-bit 208 of 233,
Win32 434 of 483, kernel mode 7 of 123. The [priority gaps](../DRIVERPACK-SURVEY.md#priority-gaps)
rank the rest by blocked folders. The DirectSound VxD (357Eh) led at #458. Missing imports are counted apart from run-time
failures.

### G09. DirectSound VxD

**G09a · Services.** Done (#469). The kernel has the DirectSound device
(357Eh) with `DSOUND_RegisterDeviceDriver` and
`DSOUND_DeregisterDeviceDriver` ([vxd-services.md](../cleanroom/vxd-services.md)
section 20), checked by DIOCTEST code 8. In the [pack report](../survey/driverpack-tables.md)
VxDs that link rise from 177 to 199 of 300; sound folders with every file
complete from 2 to 9 (AD1817, ALS1xx, ALS300, CM8330, ESS ISA, MediaGX,
Mozart).

**G09b · A HAL registers.** Done (#469, #470, #471, #472, #473, #474, #475, #477).
Load a BASE sound VxD on 86Box (ESS AudioDrive) and see its `dsound:
register driver` line; this also confirms the C convention on a real
caller. Compared run by run with Windows 98 SE on the same 86Box machine
(logs on the test PC, `win98works\g09b\run-*`): ES1688.VXD loads from
the registry node, starts and registers its `IDsDriver` with the
built-in DSOUND device (`dsound: register driver ...: 0`, #469, #474).
ES1688.DRV's LibMain wanted Virtual DMA Services, answered as SE answers
them ([vds.md](../cleanroom/vds.md), VDSPROBE). Its first wave call
faulted until KERNEL's GlobalAlloc, AllocSelector and
PrestoChangoSelector left registers as on SE (W16TEST check 116, #475);
WINMM then sees "ESS AudioDrive Playback (220)", the record device and
four mixer lines. IRQ 7 then never reached the driver: it unmasks the
line by writing the PIC itself (IOPL 3 here, trapped in Windows), and its
16-bit handler got a 32-bit frame. Since #477 the kernel takes such PIC
writes as the system VM's mask, a 16-bit handler gets a 16-bit frame and
stack, and its return is the VxD's EOI
([vxd-services.md](../cleanroom/vxd-services.md) section 8.2 notes 9
and 10, DIOCTEST code 9); legacy ISA nodes also get their
`HKEY_DYN_DATA\Config Manager\Enum` key, as on SE. Where it stops:
after the first interrupts the driver clears its DMA buffer with a 16-bit
`rep stos` through the VxD's selector and runs past its 32 KiB limit
(offset 8000h; buffer size and selector limit are the same as SE's, read
with VDSPROBE). SE gave no working wave control on this machine either
(SNDTEST /W ended in a fatal exception 0D there). Wave playback was
closed later on a newer 86Box, [see below](#other-open-issues).

**G09c · Hardware buffers.** Done on ES1688. [DSTEST /H](../testing/sound.md#directsound-on-a-sound-vxd)
passed on the G09b machine. WINMM opens the registered
[`IDsDriver`](../cleanroom/vxd-services.md#20-the-directsound-devices-services-for-sound-vxds)
on its wave device's node. DSOUND.DLL mixes into the 32 KiB primary
and all five expected tones were present in 86Box's recording. This
driver reports no hardware secondary buffers. #655 added drivers that
need a wave device open, locking or have one format, and compared
[three cards with SE](../testing/sound.md#three-more-cards-against-windows-98-se).
Hardware secondary buffers came [later](../directx/dsound.md#hardware-buffers)
(#PRNUM).

### Blocking VxD calls

Follow the [486 work order](../PLAN.md#responsiveness-on-the-486).
Today [Wait_Semaphore](../../kernel/vmm.c) can handle an IRQ and
[events](../../kernel/vmmev.c) during a wait. Neither gives a normal
blocked caller its own stack. Keep the uncontended case cheap. Start
with a controlled thread-context call via [DeviceIoControl](../cleanroom/dioc.md#4-calls).
An interrupt handler can signal a waiter but must never sleep.

| ID | State | Change and acceptance check |
|---|---|---|
| G10a | Done (#680) | [Gated WAITVXD](../BENCH.md#stage-0-follow-up) returned from a peer on SE and from the fallback on win98rw, 3/3 each, exactly one signal and return. VXDTEST 15 checks IRQ 8 and DIOCTEST checks two consecutive delayed event waits. Repeated on 23 December 2026 on the kernel after G10c and G10d: the [ordinary build and the peer lab](../BENCH.md#g10a-after-g10c-and-g10d) give the recorded orders again, 3/3 each, and the lab's order is SE's. Ordinary builds keep the fallback, as decided in G10b–d. |
| G10b | Done (#541) | The [first round trip](../BENCH.md#g10b-synchronous-stack-round-trip), [event waits](../BENCH.md#g10b-private-stack-event-waits) and a [same-process peer](../BENCH.md#g10b-peer-signal-and-return) passed in diagnostic builds. [Two processes with parked calls](../BENCH.md#g10b-caller-state-and-page-faults) kept their VM, thread, registers, selectors, x87 state and buffers, in the same order as SE. A page fault during entry or re-entry ends only that call. The [stack policy](../BENCH.md#g10b-stack-policy) is one nonpageable page per call that may wait, freed when it ends, with none kept for idle threads. Ordinary builds stay synchronous until separate compatibility and cost checks pass. |
| G10c | Done (#542) | [QUEUEVXD](../BENCH.md#g10c-three-waiters-on-one-semaphore) matched SE in three boots for equal, mixed and changing priorities with one deferred signal at a time. [SCALEVXD](../BENCH.md#g10c-dynamic-queue-on-486) passed two rounds of 40 waiters on 8 and 20 MiB with one page per active call, including a failed allocation with four callers parked. Keep the empty check and enqueue atomic. [BURSTVXD](../BENCH.md#g10d-burst-signals-and-deferred-termination) passed three deferred posts per call and per IRQ0 callback. SE return order varied after a burst. [COM1 and COM2](../BENCH.md#g10d-device-interrupts-and-process-exit) posted via IRQ4 and IRQ3. SE handed off to a higher priority thread after the service returned, before the controller returned to user mode. Keep preemption inside 28h opt-in. [VXTEST](../BENCH.md#g10d-external-termination-and-nested-calls) completed a nested event wait with another call parked. [RACEVXD](../BENCH.md#g10c-posts-during-a-wait-and-unrelated-interrupts) matched SE for posts before and during enqueue, three nested waits and unrelated interrupts under [VMM semaphore rules](../cleanroom/vxd-services.md#3-vmm-semaphores). One token released exactly one waiter and no unrelated interrupt completed a call. In one nested round SE returns a higher priority caller slightly earlier. Ordinary builds stay synchronous until separate compatibility and cost checks pass. |
| G10d | Done (#544) | [TerminateThread](../BENCH.md#g10d-burst-signals-and-deferred-termination) matched SE with a blocked waiter. The exit code appeared before the handle was signalled. Keep the driver, buffers and caller context valid until completion. [LIFEVXD](../BENCH.md#g10d-device-interrupts-and-process-exit) completed a delayed wait on child ExitProcess and preserved the driver across two opens after a refused unload on last close. An optional retry unloaded it after the wait returned. [VXTEST](../BENCH.md#g10d-external-termination-and-nested-calls) matched two SE traces for a parent terminating a child and tested two and three independent opens. A third SE boot showed a timer race. Apply the [termination rule](#termination-during-a-driver-wait) when judging this result. IOSTEST, DIOCTEST and [G01 CD reads](../cleanroom/ios.md#g01-cd-rom-reads-on-qemu) passed with and without the SE drivers. Only ESDI_506 and VOLTRACK had direct evidence of external IOS stack switches. [VCTEST](../BENCH.md#g10d-controlled-termination-on-486) matched SE return order with one and three waiters, one early return out of three and a controller spinning outside KERNEL32. All six win98rw boots released every stack page. The [late-post case](../BENCH.md#late-signal-after-reopening-the-parent-handle) kept the child and driver live through a parent close and reopen for more than 31 s. The delayed post no longer triggers a synchronous timeout. [VDTEST](../BENCH.md#g10d-overlapping-process-exits) matched SE for two simultaneous exits on separate drivers. With one signal withheld for over 31.5 s the other driver still unloaded. [Suspended controllers](#suspended-controller-reference) now finish without a parent resume. [VTTEST](../BENCH.md#g10d-disk-waits-shared-owners-and-missing-completions) matched SE for a controller or another thread waiting for the disk, two and three processes in one driver, a callback armed across a close and reopen, ExitProcess from inside and an owner that outlives its parent. If the post never comes, the process keeps waiting as on SE until the Win32 session ends. The kernel then drops the call and keeps the driver resident. No real driver has been seen to block in DeviceIoControl yet. Ordinary builds stay synchronous there until one has been tested and separate compatibility and cost checks pass. [File system drivers do block](#blocking-vxd-calls) and have a stack of their own. |

**The first real driver that blocks** is a file system driver: SE's VFAT.VXD
waits in reads, writes and commits, for up to 0.7 s on a slow USB disk and 2.3 s
next to a DOS program. Done ([#812](https://github.com/Ultrarr/win98rw/pull/812)): ordinary builds run these calls on
[a stack of their own](../cleanroom/ifsmgr.md#11-a-drivers-calls-on-a-stack-of-their-own),
one call at a time. [Calls that read directories](../BENCH.md#directories-and-dos-programs-behind-vfatvxd) followed (#828). The conditions, with the [results](../BENCH.md#a-driver-that-waits-vfatvxd):

| Condition | Checked |
|---|---|
| Wake order | Higher priority first, equal ones in the order they came. The same on SE, where the two callers that are already at work come first |
| Cancellation | A thread ended with TerminateThread at 12 moments of a flush. The driver finishes its call, and the volume works on |
| Termination | A program with three callers ended six times, a DOS window closed twice. Their files are closed and can be deleted |
| Unload | FSDs are not unloaded. A restart in the middle of flushes leaves clean disks |
| Memory | 24 callers wait with 0.2 to 0.3 MiB for all of them. The second stack takes 8 KiB while it is in use |
| Uncontended cost | Within 2% for the kernel's own file systems on the bench. A write through VFAT on USB takes up to 10% longer alone |

DeviceIoControl stays synchronous in ordinary builds. No driver has been seen to
block there, and the lab's stacks for it (G10b–d) stay off until one is.

Apply [I09](../testing/win32.md#responsiveness-on-the-486) to zero,
one and several blocked callers. Measure the uncontended service cost,
signal-to-resume delay, stack high-water mark and extra resident pages.
Keep boot, nested and IRQ paths on their existing rules until each has
a separate test. A semaphore pass does not cover `_BlockOnID` or
`_SignalID`.

#### Termination during a driver wait

For G10d the deciding event is the system accepting the termination
request for the target process. A call that completes before acceptance
may return to the application. If the worker is still blocked at
acceptance, let the driver finish safely in the target address space.
Keep its stack, buffers and module valid until it returns. Complete
teardown without resuming the worker's application code.

Keep the [SE timing variation](../BENCH.md#g10d-external-termination-and-nested-calls)
as an observation. The parent's first log entry after TerminateProcess
cannot identify the instant of acceptance. Use the [486 checks](../testing/win32.md#stack-and-buffer-checks-for-g10bd)
to verify the two orderings independently.

### Suspended controller reference

The [suspension checks](../BENCH.md#g10d-suspended-controllers) run
in the private G10d pair. Keep the primary thread handle distinct from
the process handle. Check both results after termination.

- [x] Park a worker in EXITVXD while the primary sleeps or runs an EXE
  loop. Suspend the primary, request process exit and leave the post
  outstanding until the parent has observed WAIT_TIMEOUT and code 77.
  One post completed both cases on SE and win98rw without ResumeThread.
- [x] Handle CT_SUSPENDED only for the designated controller at accepted
  exit. Verify the actual state, driver return, release, primary result
  and unload. Exercise ordinary suspension and resume separately with
  the old thread handle held across a second child launch.
- [x] Test CT_IOWAIT separately. Preserve the outstanding disk call
  until its completion and check that its callback cannot reach a
  reused thread slot. [VTTEST](../BENCH.md#g10d-disk-waits-shared-owners-and-missing-completions)
  rounds 1–3 passed with the slot taken under the same request.

## Other open issues

- [x] Done (#824): the boot with ESDI_506, DISKTSD and VOLTRACK stopped
  after the CD-ROM drive on a loaded host. *Result:* `CB_Client_Pointer`
  stayed on a finished nested frame and DISKTSD looped;
  [none of 80 boots](../BENCH.md#boots-that-stopped-after-the-cd-rom-drive) stops now.
- [x] **Done ([#553](https://github.com/Ultrarr/win98rw/pull/553)).** SE's `SMARTVSD.VXD` in `IOSUBSYS` opens as `\\.\SMARTVSD`, but
  `SMART_GET_VERSION` and `SMART_RCV_DRIVE_DATA` return success with
  0 bytes. SE returns 24 bytes and the drive's 512 bytes of identity.
  Seen with ESDI_506 and VOLTRACK on the ordinary kernel and the queue
  lab. Find out from the log which request SMARTVSD misses. It is also a
  candidate for a [real driver that blocks](#blocking-vxd-calls).
  *Result:* two things were missing: the code in ECX of
  `W32_DEVICEIOCONTROL`, and `IOR_IDE_PASS_THROUGH`. The
  [answers for a disk now match SE](../testing/drivers.md#smart-through-smartvsd).
  Through ESDI_506 the call does wait: IOS holds the driver inside
  `DeviceIoControl` until the drive's interrupt. The driver itself did
  not call `Wait_Semaphore` or `_BlockOnID`, so it does not exercise the
  G10 path, which stays off. SMART calls for a CD-ROM drive that the
  kernel's own driver serves: Done (#680), the same answers as through
  ESDI_506, with one and two drives, with and without a disc.
- [x] Done (#556): an installed display driver needed its mini-VDD in `SYSTEM.INI`
  `device=` (or on the `W98RW` line) and its `.DRV` in `W98RW_DISPLAY`
  after a restart; Windows 98's VDD loads the mini-VDD named by the
  driver key ([DRIVERPACK.md](../DRIVERPACK.md#what-loads-an-installed-driver), G07).
  *Result:* win98rw now
  [starts both from the driver key](../cleanroom/vdd.md#loading-the-installed-driver)
  and falls back to VBE when the driver is missing, damaged, refuses, or
  hung or crashed at the last start. `W98RW_DISPLAY` by hand still comes
  first. A full-screen DOS program and back works on the driver. Checked
  on [five cards](../testing/display-ids.md#started-from-the-driver-key).
  Open: `ATI2DRAG.DRV` on QEMU's Radeon 7000 still refuses Enable
  ([D04](display.md)) and gets the VBE desktop
- [x] Done (#559): ES1370 with `EAPCI95.INF` (G07) on QEMU with the
  [model's faults fixed](../testing/sound.md#es1370-audiopci-on-qemu-against-windows-98-se-g07).
  SNDTEST, DSTEST and the MIDI synthesizer play as on SE. It needed
  [VM handles 74h into a page](../cleanroom/vxd-services.md#19-what-native-sound-drivers-rely-on)
  and enough sound handed to the driver at once. Recording is not covered.
- [x] Done (#552): Vinyl AC'97 WDM on QEMU's AC'97 (G07) completed
  playback early in [SNDTEST 36](../DRIVERPACK.md#sound-checks-with-individual-packages).
  [WavePci pins](../WDM.md#wavepci-pins) now complete writes and report
  positions as SE does, and record. On stock QEMU SNDTEST 36 still fails:
  its AC'97 [skips buffers](../testing/sound.md#wavepci-playback-vinyl-ac97-on-qemu)
  whenever the driver writes the Run bit again, on SE too.
- [x] Done (#568): [HDA on QEMU](../testing/sound.md#hd-audio-clock-and-capture-speed)
  (G07): the sound was right and the kernel's clock lost timer periods,
  up to 40 % while a program sleeps. It keeps real time now, and SNDTEST,
  DSTEST and the full driver pack run pass. On an overloaded host QEMU
  drops timer interrupts, so DSTEST 42 can still end early there; SE's
  clock falls behind the same way.

- [x] Done (#680): ES1688.DRV wave playback on 86Box (G09b). Windows 98 SE
  plays on a cloud 86Box with a Rage Pro PCI, and
  so does win98rw. The fault past the 32 KiB DMA selector was ours: the
  kernel of #477 still gives it there, and it went with a kernel change
  between #531 and #545 (the merge of dev); buffers come back in time
  since #559. [Times, positions and the recording](../testing/sound.md#es1688-waveout-against-windows-98-se)
  match SE after one fix in WINMM, which handed over the last 20 ms of a
  sound too late for a driver with blocks of 125 ms.
- [x] MSSBLST.VXD answers CR_FAILURE to CONFIG_START on an SB16; the
  SB16 child drivers (msopl, msmpu401). Done (#562): the CR_FAILURE is
  QEMU's DMA model, Windows 98 SE answers the same there; on a corrected
  one all three drivers start and give
  [SE's devices](../testing/sound.md#sound-blaster-midi-devices-against-windows-98-se)
- [x] Done (#680), nothing to change: selectors as in 9x (flat code 28h,
  data 30h), if some VxD relies on them. None was found. Our GDT has the
  TSS at 28h and the LDT at 30h, so a VxD that loads either as code or
  data faults with that selector in the error code.
  [302 VxDs](../VXD-SURVEY.md#selectors-28h-and-30h) of SE and the driver
  pack were started one by one, and none did. Open it again if a log
  shows a general protection fault with `err=28` or `err=30`.
