# Power management through the APM BIOS

Laptops of the Windows 95/98 era (Egor's Librettos and VAIOs, see
[../HARDWARE.md](../HARDWARE.md)) report their battery and go to sleep
through the **APM BIOS** (Advanced Power Management, versions 1.0 to 1.2).
Windows 98 drives it with its APM VxD; programs see it through
`GetSystemPowerStatus`, `SetSystemPowerState` and the `WM_POWERBROADCAST`
message. win98rw does the same with its own code:

- `loader/w98rw.asm` (`apm_info`): finds the BIOS and connects its 32-bit
  protected-mode interface while still in real mode;
- `kernel/apm.c`, `kernel/apmcall.asm`: calls the BIOS, polls its events,
  puts the machine to sleep and sets the clocks and the interrupt
  controller up again when it wakes; vendor API 460h-463h;
- `w32/kernel32/compat.c`: `GetSystemPowerStatus`, `SetSystemPowerState`,
  `SetThreadExecutionState`, `IsSystemResumeAutomatic`,
  `RequestWakeupLatency`; `w32/kernel32/proc.c`: `W98RW_WaitPower`;
- `w32/user32/power.c`: the power thread and `WM_POWERBROADCAST`;
- `shell/shell.c`: the battery next to the clock, Stand By in the Start
  menu;
- test: `tests/apmtest.c` (`APMTEST /T`, in the `main` group).

Sources, all public: *Advanced Power Management (APM) BIOS Interface
Specification, Revision 1.2* (Intel and Microsoft, February 1996); Ralf
Brown's Interrupt List, INT 15h AH=53h; the Win32 SDK documentation of
`GetSystemPowerStatus` / `SYSTEM_POWER_STATUS`, `SetSystemPowerState`,
`SetThreadExecutionState` and `WM_POWERBROADCAST` with its `PBT_*`
codes and `BROADCAST_QUERY_DENY`; and observed behaviour: QEMU's BIOS
(SeaBIOS) answers as an APM 1.2 BIOS on mains without a battery. Points
marked "our choice" are not specified there.

## 1. The BIOS calls used

All are INT 15h with AH=53h in real mode, or a far call to the 32-bit
entry point with the same registers. Carry set means an error, its code
in AH (80h from 530Bh: no event waiting).

| AX | Call | In | Out |
|---|---|---|---|
| 5300h | installation check | BX=0 (the BIOS) | AX version (BCD, 0102h = 1.2), BX="PM" (504Dh), CX flags: bit 0 16-bit protected mode, bit 1 32-bit protected mode, bit 3 BIOS power management disabled, bit 4 disengaged |
| 5303h | connect the 32-bit interface | BX=0 | AX real-mode segment of the 32-bit code, EBX offset of the entry point, CX segment of the 16-bit code, DX segment of the data; ESI, DI lengths (not used: see below) |
| 5304h | disconnect | BX=0 | (error 03h: nothing was connected) |
| 5307h | set power state | BX=0001h all devices (1.0: FFFFh), CX: 1 standby, 2 suspend, 3 off, 4 "request being processed" (1.1+), 5 "request refused" (1.1+) | returns after the machine woke |
| 5308h | enable power management | BX as above, CX=1 | |
| 530Ah | power status | BX=0001h | BH AC line (0 off, 1 on, 2 backup, FFh unknown); BL battery (0 high, 1 low, 2 critical, 3 charging, FFh unknown); CH flags (1.1+: bit 0 high, 1 low, 2 critical, 3 charging, 7 no system battery; FFh unknown); CL percent (1.1+, FFh unknown); DX time left (1.1+: bit 15 clear seconds, set minutes; FFFFh unknown) |
| 530Bh | get event | | BX the event (below); carry with AH=80h: none |
| 530Eh | driver version (1.1+) | BX=0, CX our version (0102h) | AX the version both speak |
| 530Fh | engage (1.1+) | BX=0001h, CX=1 | |

Events from 530Bh:

| BX | Event | What happens |
|---|---|---|
| 0001h, 0009h | standby request (system, user) | the programs are asked, then standby or refusal |
| 0002h, 000Ah | suspend request (system, user) | the same with suspend |
| 0003h | normal resume | the clocks set again; `PBT_APMRESUMESUSPEND` |
| 0004h | critical resume | the same; `PBT_APMRESUMECRITICAL` |
| 0005h | battery low | `PBT_APMBATTERYLOW` |
| 0006h | power status change | `PBT_APMPOWERSTATUSCHANGE` |
| 0007h | update time | the clocks from the RTC |
| 0008h | critical suspend | suspend at once, the programs told, not asked |
| 000Bh | standby resume | the clocks set again; `PBT_APMRESUMESTANDBY` |
| 000Ch | capabilities change | nothing |
| 0400h-04FFh | OEM-defined | `PBT_APMOEMEVENT`, the code in lParam |

## 2. Connecting

The specification has the 32-bit interface described by three segments
the caller turns into three **consecutive** descriptors (32-bit code,
16-bit code, data, in that order: the BIOS finds its data selector after
its code selector), and a far call to the entry point with interrupts as
the caller wants them. The connect call itself is made in real mode.

- The loader makes it, after the other BIOS queries (`apm_info`): 5300h
  must say "PM" and 32-bit support, then 5304h (DOS may have an APM driver
  such as FDAPM connected to the real-mode interface: our choice, it is
  disconnected, as only one interface may be connected) and 5303h. The
  segments and the entry go to the kernel in `struct bootinfo`
  (`apm_ver`, `apm_flags`, `apm_cs32`, `apm_cs16`, `apm_ds`, `apm_entry`).
  Nothing found: `apm_ver` = 0 and the kernel leaves APM alone.
- The kernel makes GDT entries 12-14 (selectors 60h, 68h, 70h) with bases
  at the segments in its map of physical memory (C0000000h + segment *
  16) and 64 KiB limits (our choice: several BIOSes report wrong lengths,
  so they are not used). Selector 40h is already the BIOS data area, which
  some BIOSes load.
- A call (`apmcall.asm`) saves every register and segment register the
  BIOS might change, loads FS and GS with 0, makes the far call with
  interrupts off and returns the flags (carry: error).
- Then 530Eh (1.1 and later) tells the BIOS we speak 1.2, 5308h turns its
  power management on and 530Fh (1.1+) engages it.
- With the switch `APM=OFF` ([../SETTINGS.md](../SETTINGS.md)) the kernel
  disconnects (5304h) and the BIOS manages power by itself.

## 3. Events and requests

The specification wants a driver to ask for events at least once a
second; the BIOS may give up on a request it did not see answered. The
kernel asks from the timer (`apm_timer`, IRQ 0), up to 8 events at a
time. Every 5 s it also reads the power status and makes a 0006h event of
its own when the AC line or the battery flag changed (our choice: some
BIOSes do not send 0006h).

Events go into a ring of 16 that the hint page counts (`sched_hint.power`,
vendor 31Ch). USER32's power thread waits on that count without being run
(318h, ECX bit 3; `W98RW_WaitPower` in KERNEL32) and reads each event
with 462h. Its first wait tells the kernel that someone answers requests
(`apm_armed`, until the Win32 client ends).

A standby or suspend request:

1. With nobody to answer (DOS alone, no desktop): the kernel sleeps at
   once (our choice).
2. Else it is posted. While the power thread works on it the kernel tells
   the BIOS "request being processed" (5307h CX=4, 1.1+) every 4 s; after
   30 s without an answer it sleeps by itself (our choice).
3. The power thread sends `WM_POWERBROADCAST` with `PBT_APMQUERYSTANDBY`
   or `PBT_APMQUERYSUSPEND` (lParam bit 0 set: the program may ask the
   user) to every top-level window. One answering `BROADCAST_QUERY_DENY`
   stops it: `PBT_APMQUERYSTANDBYFAILED` / `PBT_APMQUERYSUSPENDFAILED` go
   out and the BIOS is told no (463h EBX=5, 5307h CX=5).
4. Else `PBT_APMSTANDBY` / `PBT_APMSUSPEND` go out and the machine sleeps
   (463h EBX=1 or 2).

A critical suspend (0008h) is not asked: `PBT_APMSUSPEND`, then sleep.

A window that does not answer within 5 s is passed over (our choice, as
our `ExitWindowsEx`).

## 4. Sleeping and waking

463h EBX=1 (standby) or 2 (suspend), from the power thread or
`SetSystemPowerState`:

1. The disk cache goes out (nothing stays unwritten while the battery may
   run out).
2. The PIC masks are kept; 5307h with CX = 1 or 2. The call returns when
   the machine woke.
3. The PICs get our vectors again (a BIOS may have put back its own when
   it woke) and the masks; the PIT its rate (`vtd_resync`).
4. The file system's clock is read from the RTC again; each VM's BIOS tick
   count (0040:006Ch) is set from it, with the midnight flag (0040:0070h)
   when a day went by (our choice: DOS's own date moves by one day only).
5. A resume event is posted (0003h; 000Bh after standby; 0004h after a
   critical suspend). The BIOS's own resume event within the next 10 s is
   then dropped as a repeat (our choice).

`GetTickCount` does not count the time asleep (our choice).

The kernel also sets the clocks again on a resume event it did not cause
(the BIOS slept on its own: a timer, a low battery).

## 5. Win32

`GetSystemPowerStatus`, from 530Ah (461h), with APM:

| Field | From |
|---|---|
| `ACLineStatus` | BH: 0 offline, 1 online; 2 (backup power) and FFh: 255 unknown (our choice for 2) |
| `BatteryFlag` | 1.1+ and CH not FFh: CH & 8Fh (the bits are the Win32 flags: 1 high, 2 low, 4 critical, 8 charging, 128 no battery); else from BL: 0 → 1, 1 → 2, 2 → 4, 3 → 8, FFh → 255 |
| `BatteryLifePercent` | 1.1+: CL when 0-100, else 255 |
| `BatteryLifeTime` | 1.1+: DX in seconds (minutes * 60 with bit 15), FFFFh → -1 |
| `BatteryFullLifeTime` | -1 (unknown) |

Without APM it answers on mains, no system battery (128), 255 %, -1.

`SetSystemPowerState(suspend, force)`: FALSE with `ERROR_NOT_SUPPORTED`
without APM. Else USER32's `W98RW_PowerSleep` asks the programs (unless
force), tells them and has the machine sleep (section 3, steps 3-4);
TRUE after it woke, FALSE when a program said no. The resume message
comes from the power thread a moment later.

`SetThreadExecutionState`: win98rw has no idle timer that puts the
machine to sleep (only the BIOS's requests do), so the state is kept and
the previous one returned. `IsSystemResumeAutomatic` is FALSE (the
machine never wakes by a timer of ours), `RequestWakeupLatency` TRUE.

## 6. The vendor API

| EAX | |
|---|---|
| 460h | EAX=0: EBX = the connection's version \| the BIOS's flags << 16. EAX=1: no APM |
| 461h | EBX = AC \| battery status << 8 \| battery flag << 16 \| percent << 24, ECX = time left (530Ah's DX) |
| 462h | EBX = an event's number -> EBX its code (0: not there, or gone from the ring), ECX the number of the next event to come |
| 463h | EBX = 1 standby, 2 suspend (returns after waking); 4 still working on the BIOS's request; 5 refuse it; 10000h \| code: an event as if the BIOS had sent it (the test) |

Errors: EAX = 100h \| the BIOS's error code, 87 a bad argument.

## 7. On real hardware

QEMU's BIOS has no battery and its standby and suspend come straight
back, so the test covers the calls and the messages, not a real sleep.
To check on a laptop: the battery next to the clock (percent, colour when
low), unplugging the mains (the indicator follows within 5 s), Stand By in
the Start menu, closing the lid or the sleep key, and that the mouse,
keyboard, disk, sound and screen work after waking. The ATA drive, the
sound chip and the display are not set up again by us after waking (the
BIOS restores what it saved); a device that needs it is an open item.
