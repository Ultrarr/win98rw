# VDD, mini-VDD and VFLATD: specification

What the virtual display device (VxD id 0Ah) offers the two pieces of a
vendor's Windows 98 display driver: the chip's **mini-VDD** (a VxD) and
the **display minidriver** (16-bit, see
[win16-display.md](win16-display.md)). Written for `kernel/vdd.c`.

Sources: the Windows 95 DDK "Virtual Display Device" and "Mini-VDD"
chapters as summarised in the MIT licensed VMDisp9x mini-VDD
(github.com/JHRobotics/vmdisp9x: `vxd_vdd.h`, the comments of
`vxd_vdd.c`, `vxd_main.c`), `minivdd.h` from the DDK, and observed
behaviour: which VDD services `CIRRUS.VXD` links to when our kernel loads
it (section 5). No Microsoft code is read. "Our choice" and "(verify)" as
in the other specifications.

## 1. Roles

- **Main VDD** (ours, built into the kernel like VPICD): owns the
  display for all VMs, saves and restores the screen of full screen DOS
  boxes, hands the high resolution mode to the Windows VM (for us: the
  DPMI client that runs our Win32 programs, in VM 1) and back.
- **Mini-VDD**: knows the chip. At initialisation it asks the main VDD
  for its dispatch table and writes its callbacks into it; the main VDD
  calls them around mode changes, VM switches and trapped port accesses.
  It is a dynamic VxD the main VDD loads by the name in the display
  device's registry key (`minivdd`, e.g. `cirrus.vxd`), and so does
  [our kernel](#loading-the-installed-driver), which also takes it on the
  `W98RW` command line and from `SYSTEM.INI`.
- **Display minidriver**: calls the main VDD's protected mode API (section 3).

### Loading the installed driver

On Windows 98 the display driver is chosen by the registry, not by
SYSTEM.INI: `[boot] display.drv=pnpdrvr.drv` and `[386Enh]
display=*vdd,*vflatd` name only the loaders of the driver key's files.
In the display adapter's driver key `DevLoader` is `*vdd`, and the
subkey `DEFAULT` has `drv` (the `.DRV`), `minivdd` (the mini-VDD) and
`vdd`. INFs write them with AddReg (DDK, display INF files).

Observed on Windows 98 SE in QEMU (Cirrus CL-GD5446, 640x480x8): with
`CIRRUSMM.DRV` overwritten by random bytes, or with `CIRRUS.VXD`
deleted, the desktop starts without a question on the 16-colour VGA
driver (the desktop colour in the screenshot is 57A8A8h of the 4 bpp
palette; with the driver it is 008080h). SYSTEM.INI and `*DisplayFallback=0`
in it do not change.

Our rules (`kernel/dispdrv.c`, `w32/gdi32/drv.c`). VBE stands where
Windows has `VGA.DRV`:

1. After the registry and the PCI nodes, and the node of a display adapter
   that is [only in the registry](configmg.md#5-legacy-devices-from-the-registry), and after the VxDs of the
   command line and SYSTEM.INI, the kernel reads `DEFAULT` of the display
   node's driver key. No driver starts if the device is disabled,
   `DevLoader` is not `*vdd`, there is no `drv`, or it is `vga.drv`.
2. `W98RW_DISPLAY` (environment or settings page) comes first. `OFF`:
   VBE. A `.DRV` name: that driver, as before; the kernel loads the
   key's mini-VDD only if the key names the same `.DRV`. Empty or
   `AUTO`: the key's driver.
3. Shift held while the kernel starts: no installed driver this time.
4. The mini-VDD is loaded from `WINDOWS\SYSTEM` with the static VxDs,
   once if it is already among them, and gets the
   [display node](#display-devnode-notification).
5. When it has started, `HKEY_DYN_DATA\win98rw\Display` gets `Driver`
   (the `.DRV`), `Mark` (the text of the marker, below) and `Dir` (the
   kernel's Windows directory, which `GetWindowsDirectory` need not
   report). GDI32 enables that `.DRV` from `SYSTEM` in `Dir` for the
   desktop. Without
   the value, or when loading or Enable fails, it sets a VBE mode in the
   same start. If Enable succeeded with a mode GDI32 cannot draw in, the
   driver's Disable runs first.
6. `DISPDRV.STS` in `Dir` marks a start under way: the
   node's id and the `.DRV`, a line each. The kernel writes it and
   flushes the disk before the mini-VDD loads and deletes it when the
   VxDs have started. GDI32 does the same around the `.DRV`: it deletes
   the file when the desktop has run for 3 seconds, when it ends, or when
   VBE has taken over. If the file cannot be written the driver is not
   started, since a crash would then repeat at every boot.
7. The file still there for the same device and driver means that the
   start before hung, crashed or lost power: VBE. GDI32 checks it too,
   for a second desktop in the same session. DRVINST deletes the file
   when it installs a display driver, so that one gets its try.
8. A mini-VDD that did not load, and rule 7, give the display node
   problem 10 (`CM_PROB_FAILED_START`), which Device Manager shows.

The marker is ours; Windows 98 keeps its own start-up records elsewhere,
which we did not look for.

### When the driver fails

A driver that crashes must not stop the machine, since VBE can take
over. These rules are ours.

- Calls into the mini-VDD of the driver key run under a guard
  (`kernel/vmm.c`): control messages, its dispatch functions, its
  configuration handler and callbacks. A ring 0 fault or
  `Fatal_Error_Handler` in there ends the call: control messages and
  dispatch functions return with carry set, C calls return `CR_FAILURE`. The
  VxD stays in memory but is not called any more. The log says `vmm: the
  mini-VDD ... failed`. A loop is not covered; rule 7 is for that.
- If that happens during the boot the `.DRV` is not started, the display
  node gets problem 10 and `DISPDRV.STS` stays, so the next boot does not
  try either.
- An exception in the 16-bit driver's Enable ends that call. The desktop
  comes up on VBE and `DISPDRV.STS` stays.
- An exception in 16-bit code later goes to KERNEL32 as in 32-bit code
  and ends one program. Before, it ended all of them. The kernel delivers it on
  the thread's flat stack; W16HOST keeps its ESP in the TEB at 108h
  while a 16-bit stack is in use.

`dispdrv.img` boots with `VDDFAIL.VXD` as the mini-VDD and with
`W16CRASH.DRV` as the driver to check the two starts.

### Full-screen DOS programs

Before a full-screen DOS program gets the chip, and after it has given
it back, Windows' VDD calls INT 2Fh AX=4001h and AX=4002h (notify
background and foreground switch, Windows DDK) in the system VM. A
display driver hooks them in Enable: the first stops its drawing, the
second brings the chip out of the VGA mode. GDI32 makes both calls from
16-bit code (`W16_ScreenSwitch`; the hook returns with a 16-bit IRET),
then sets the mode with [ReEnable](win16-display.md#changing-the-desktop-depth).

Observed on 86Box: without AX=4002h, `S3MM.DRV`'s ReEnable on the Trio64V2/DX
never returned after an INT 10h text mode. It polled the CRTC data port
while the drawing engine's status port (9AE8h) read FFFFh, that is, with
the engine still disabled. With the two calls it returns and the desktop
is back. `BOXVMINI.DRV`, `CIRRUSMM.DRV` and `ATIR3.DRV` come back too.

While the DOS program has the screen GDI32 draws only with the CPU, into
the scratch page that the kernel maps in place of the frame buffer. That
needs the frame buffer's linear address: `ATIR3.DRV` uses the kernel's
device mapping (`_MapPhysToLinear` of its mini-VDD, F0000000h and up),
the others a DPMI mapping. If ReEnable fails the desktop goes on with VBE.

## 2. VDD services (VxD calls, device 0Ah)

Numbering (from `vxd_vdd.h`):

| No. | Service | Registers |
|---|---|---|
| 00h | VDD_Get_Version | out: EAX = version (our choice 0400h), CF clear |
| 01h | VDD_PIF_State | PIF video bits for a VM |
| 02h | VDD_Get_GrabRtn | screen grab routine (clipboard of DOS boxes) |
| 03h | VDD_Hide_Cursor | |
| 04h | VDD_Set_VMType | windowed or full screen |
| 05h | VDD_Get_ModTime | last change of a VM's screen |
| 06h | VDD_Set_HCurTrk | |
| 07h-0Bh | VDD_Msg_ClrScrn, _ForColor, _BakColor, _TextOut, _SetCursPos | the text mode message screen (system errors) |
| 0Ch | VDD_Query_Access | |
| 0Dh | VDD_Check_Update_Soon | |
| 0Eh | VDD_Get_Mini_Dispatch_Table | out: EDI = address of the table (dwords, one per mini-VDD function), ECX = its number of entries. The mini-VDD stores its routines' addresses in it; empty entries mean "not handled" |
| 0Fh | VDD_Register_Virtual_Port | the mini-VDD virtualises a port the main VDD would otherwise handle (EDX = port **(verify)**) |
| 10h | VDD_Get_VM_Info | out: EDI = the VM that owns the CRTC, that is the screen, ESI = the VM that owns the memory controller (DDK, SE). They differ on SE only while a windowed VM draws in a 4-plane mode. win98rw keeps that VM's planes in system memory and returns the VM with the screen in both |
| 11h | VDD_Get_Special_VM_IDs | out: ESI and EDI = pseudo VM handles for the planar and message mode states **(verify)** |
| 12h | VDD_Register_Extra_Screen_Selector | a selector (EAX) that the VDD must keep pointing at the screen |
| 13h | VDD_Takeover_VGA_Port | a VxD handles one of the ports 3C0h-3DFh: [Taking over a VGA port](#taking-over-a-vga-port) |
| 14h | VDD_Get_DISPLAYINFO | EAX = linear buffer, ECX = size in bytes. Returns [DISPLAYINFO](#displayinfo-on-windows-98-se), EAX = 0 and CF clear on success. |
| 15h | VDD_Do_Physical_IO | a port handler passes the access on to the hardware: AL/AX/EAX value, ECX = type (in/out, byte/word, as for I/O handlers), EDX = port |
| 16h | VDD_Set_Sleep_Flag_Addr | |
| 17h | VDD_EnableDevice | C call: (devnode, mask) on the stack, result in EAX. Windows 98 SE returned the mask (FFh) for the display devnode; see [mini-VDD boot on RV100](#mini-vdd-boot-on-rv100) |

### Taking over a VGA port

A mini-VDD whose chip needs care at a standard VGA port takes the port
over with VDD_Takeover_VGA_Port. The usual one is miscellaneous output
(3C2h), which also selects the pixel clock. 25 files of the
[driver pack](../DRIVERPACK-SURVEY.md) link to the service: those for S3
Savage, Trio3D/2X and UniChrome, 3dfx Voodoo 3, 5, Banshee and Rush,
Intel 740, Matrox, SiS, Silicon Motion, XGI and old nVidia packages.

Interface (Windows 95 DDK, "VDD_Takeover_VGA_Port"): EDX = port, ECX =
the new handler. Returns CF clear and ECX = the handler so far, or CF
set. The handler replaces what the VDD does for the port; it may jump to
the old one. The VDD still decides when the port is trapped.

Observed on Windows 98 SE (QEMU, Cirrus) with probe VxDs that took all 32
ports over in Device_Init and counted the calls:

| Case | Windows 98 SE |
|---|---|
| Ports | 3C0h-3DFh are accepted. 2C0h, 3B4h, 3BFh and 3E0h give CF set, ECX unchanged |
| Registers after success | EDX = port - 3C0h; EAX, EBX, ESI unchanged |
| A second takeover | accepted, returns the first taker's handler |
| The handler gets | EAX = value, EBX = VM, ECX = type, EDX = port, EBP = client registers, ESI = port - 3C0h |
| Access sizes | bytes only: ECX is 0 (read) or 4 (write). Words, dwords and `REP INS`/`OUTS` come as single bytes from the lowest port up: `OUT DX,EAX` to 3CEh calls the handlers of 3CEh, 3CFh, 3D0h and 3D1h |
| The answer | AL. The other bytes of the program's EAX stay, the handler's carry means nothing |
| DOS program in a window | each access is trapped, those of the video BIOS and of a DPMI client too |
| DOS program with the screen | its own accesses are not trapped, nor are the BIOS's palette, font and VBE functions. While INT 10h AH=00h sets a mode every access goes to the handlers |
| Windows VM | the same: the mode sets of the desktop's start reach them |

win98rw does the same (`kernel/vdd.c`, `kernel/vm.c`). Rules of ours:

- Mode sets with the screen: INT 10h AH=00h runs from a stub, and the
  ports taken over are trapped until its IRET. The BIOS calls of VxDs
  (Exec_Int, Exec_VxD_Int) and of protected mode programs are included.
- In a window the kernel itself sets the mode, without the BIOS. The
  handlers then get the registers it has set as writes, from 3C2h to the
  attribute controller, and again after an INT 10h function that changes
  colours. The BIOS's reads are missing, so the counts differ from SE's.
- In a window CRTC indexes from 20h up read FFh and ignore writes: they
  are the card's own registers.
- In a window, while the VM is in a text mode, the kernel answers VBE
  function 4F05h itself (AX=004Fh; window position 0 for BH=1). The BIOS of the MediaGX
  divides by a CRTC register that a window does not have. Our choice.
- Attribute registers 0-15 are read with bit 5 of the index clear. A
  MediaGX in 86Box answers EFh while the bit is set.
- The VDD's own handler, which the first taker gets back, passes a byte
  to the card for the VM with the screen, else to the VM's registers.
  Taking the port over with that handler gives it back to the VDD.
- After a [failure of the mini-VDD](#when-the-driver-fails) its ports are
  the VDD's again.
- Without a taker nothing changes for a program: with the screen it has
  the ports directly, in a window the VDD's handlers are called without a
  detour. Measured in QEMU (486, `-icount`, loops of `IN 3DAh`, palette
  writes and word writes to 3C4h): the same counts with the screen,
  0 to 25 % more per second in a window than before.

Seen in 86Box: the mini-VDDs of Savage4 (`S3VDD8.VXD`), Trio3D/2X
(`S3LC2X.VXD`) and Voodoo 3 (`3DFXV3.VXD`) take 3C2h over, and nothing
else.

Check: DEVTEST (`make test-vxd`) takes 3C9h and the unused 3D0h-3D3h over
and goes through the table from a program with the screen and from one
without. It passes on Windows 98 SE in a window and full screen.

## 3. The protected mode API (display minidriver -> VDD)

Entry from `INT 2Fh` AX=1684h BX=000Ah in protected mode: ES:DI = a far
entry, 0:0 if the device has none. The minidriver calls it with a 16-bit
far call, EAX = function, EBX = VM handle (the value `INT 2Fh` AX=1683h
returned in BX). Functions (numbers in `minivdd.h`):

| EAX | Function | Behaviour |
|---|---|---|
| 80h | VDD_DRIVER_REGISTER | ECX = bytes in the visible screen, EDX = 0 to let the VDD virtualise 4-plane VGA in a window (windowed DOS boxes), -1 for full screen only, ES:DI = the driver's routine for restoring its mode. Unless EDX = -1, the VDD calls the mini-VDD's GET_VDD_BANK (1) for its [VGA 4-plane area](#the-vga-4-plane-area). Out: EAX = the visible screen's bytes plus that area, that is where the driver may start its own off-screen memory, or 80h if it fails. Without the mini-VDD function, or when it refuses, EAX = ECX. Observed: `CIRRUSMM.DRV` puts its text staging area at EAX + D00h and its DirectDraw heap at EAX + 4D00h; answering 0 put the staging area on the visible screen |
| 81h | VDD_DRIVER_UNREGISTER | the driver gives the display up (exit, or switching to VGA); the main VDD calls the mini-VDD's DISPLAY_DRIVER_DISABLING (26) |
| 82h | VDD_SAVE_DRIVER_STATE | after the driver set its mode: the VDD records the hardware state (mini-VDD SAVE_REGISTERS (8)) |
| 83h | VDD_REGISTER_DISPLAY_DRIVER_INFO | forwarded to the mini-VDD's REGISTER_DISPLAY_DRIVER (0) with the caller's client registers; what goes in and out is agreed between the two vendor pieces |
| 84h | VDD_REGISTER_SSB_FLAGS | |
| 85h | VDD_GET_DISPLAY_CONFIG | ES:DI = `DISPLAYINFO` buffer, ECX = its size, EBX = 1 for the primary. Returns the [mode, monitor and desktop fields](#displayinfo-on-windows-98-se) that fit. `diInfoFlags` marks invalid fields. The monitor's numbers follow the adapter's `RefreshRate`, see [Monitor data](#monitor-data). |
| 86h, 87h | VDD_PRE_MODE_CHANGE, VDD_POST_MODE_CHANGE | around the driver's own mode set: the mini-VDD gets PRE/POST_CRTC_MODE_CHANGE (28, 29) |
| 88h | VDD_SET_USER_FLAGS | |
| 89h | VDD_SET_BUSY_FLAG_ADDR | where the driver's busy flag lives, so the VDD waits for the accelerator before saving the screen |
| 8085h | VDD_GET_DISPLAY_CONFIG2 | Windows 98: as 85h, but the [monitor's numbers](#monitor-data) are given whatever `RefreshRate` says |
| 8Dh | VDD_OPEN | Windows 98: ES:EDI = a name, EDX = 1 (must exist) or 2 (enumerate). See [Observed](#5-observed) for the forms display drivers use |
| 8Ah, 8Bh, 8Ch, 8Eh, 8Fh, 90h, 91h | VDD_VBE_PM, VDD_ENABLE, VDD_GETMEMBASE, VDD_CLOSE, VDD_OPEN_KEY, VDD_SET_POWER_STATE, VDD_GET_POWER_STATE_CAPS | Windows 98 names from the DDK's `minivdd.h`. From 8Bh on EAX = 0 is success, -1 failure and the function number "not supported" |

Unknown functions return with EAX unchanged (the driver treats "EAX =
function" as failure, see 80h).

## 4. Mini-VDD dispatch functions

Called by the main VDD with EBX = VM handle, EBP = client registers of
the Windows VM, other registers per function; the mini-VDD keeps the
registers it does not return. CF tells "handled" for some (below).
Numbers 0 to 48 exist in mini-VDDs for Windows 95 (`NBR_MINI_VDD_FUNCTIONS`
= 49), 49 to 61 were added in Windows 98 (62 entries).

| No. | Function | When the main VDD calls it |
|---|---|---|
| 0 | REGISTER_DISPLAY_DRIVER | API 83h |
| 1 | GET_VDD_BANK | API 80h, see [the VGA 4-plane area](#the-vga-4-plane-area) |
| 2, 3 | SET_VDD_BANK, RESET_BANK | map the VDD's bank of video memory at A0000h and back (win98rw does not call them) |
| 4-7 | PRE/POST_HIRES_TO_VGA, PRE/POST_VGA_TO_HIRES | around switching between the Windows mode and a full screen VGA DOS box |
| 8, 9 | SAVE_REGISTERS, RESTORE_REGISTERS | extended registers of the chip, per VM |
| 10 | MODIFY_REGISTER_STATE | |
| 11, 12 | ACCESS_VGA_MEMORY_MODE, ACCESS_LINEAR_MEMORY_MODE | |
| 13, 14 | ENABLE_TRAPS, DISABLE_TRAPS | trapping of the chip's extra ports |
| 15 | MAKE_HARDWARE_NOT_BUSY | wait for the accelerator |
| 16-21 | VIRTUALIZE_CRTC/SEQUENCER/GCR_IN/OUT | trapped accesses to those registers |
| 22-25 | SET/RESET_LATCH_BANK, SAVE/RESTORE_LATCHES | planar mode latches |
| 26 | DISPLAY_DRIVER_DISABLING | API 81h |
| 27 | SELECT_PLANE | |
| 28, 29 | PRE/POST_CRTC_MODE_CHANGE | API 86h, 87h |
| 30, 31 | VIRTUALIZE_DAC_OUT/IN | |
| 32-34 | GET_CURRENT_BANK_WRITE/READ, SET_BANK | VESA save/restore: EDX = bank; CF = handled |
| 35 | CHECK_HIRES_MODE | |
| 36 | GET_TOTAL_VRAM_SIZE | out: ECX = bytes of video memory; CF = handled |
| 37 | GET_BANK_SIZE | ECX = VESA mode; out EDX = bank size, EAX = physical aperture or 0 for A000h; CF = handled |
| 38 | SET_HIRES_MODE | EAX = mode to restore; CF = handled |
| 39, 40 | PRE/POST_HIRES_SAVE_RESTORE | |
| 41 | VESA_SUPPORT | the client registers hold a VESA call; CF = handled completely |
| 42 | GET_CHIP_ID | out: EAX = chip id, compared with the registry |
| 43 | CHECK_SCREEN_SWITCH_OK | Alt+Tab away from a full screen program: EAX = -1 for a known VESA mode, ECX = mode; CF = must not switch |
| 44 | VIRTUALIZE_BLTER_IO | |
| 45, 46 | SAVE_MESSAGE_MODE_STATE, SAVE_FORCED_PLANAR_STATE | |
| 47 | VESA_CALL_POST_PROCESSING | EDX = function (low word), mode (high word), after a VESA call |
| 48 | PRE_INT_10_MODE_SET | EAX = mode, before any VM's INT 10h AH=0 |
| 49-61 | GET_NUM_UNITS, TURN_VGA_OFF/ON, adapter and monitor power states, GET_MONITOR_INFO, I2C_OPEN/ACCESS, GPIO_OPEN/ACCESS, COPYPROTECTION_ACCESS | Windows 98 additions |

Initialisation order (DDK, as VMDisp9x follows it): the main VDD loads
the mini-VDD; in its Device_Init the mini-VDD calls
VDD_Get_Mini_Dispatch_Table and fills the entries it handles; then the
main VDD calls GET_CHIP_ID. A mini-VDD may also hook INT 10h and install
I/O handlers for its ports.


### The VGA 4-plane area

For a VGA program in a window (4-plane modes such as 12h, and the Far
East DBCS text windows) the Windows 98 VDD draws in a 64 KiB or 32 KiB
block of off-screen video memory through the VGA data path, banked at
A0000h, and reads the planes back for GDI. It reserves the block when
the display driver registers (API 80h): it calls the mini-VDD's
GET_VDD_BANK with EBX = the Windows VM, ECX and Client_ECX = the
visible screen's bytes and EBP = the client registers. Documented
return: AH = the 16 KiB page of the block within the VDD's bank, EDX
= its size (64 KiB or 32 KiB), or EDX = the entry ECX if the chip
cannot use the VGA path while in its packed-pixel mode (no windowed
4-plane graphics). API 80h then answers the end of the block.

Observed with Windows 98 SE's `CIRRUS.VXD` on QEMU's 5446 (18 December
2026): for ECX = 4B000h (640×480×8) it returns ECX = 50000h, EAX = 5,
EDX = 10000h, CF clear. The block starts at the next 64 KiB boundary
(ECX is moved to it, EAX = its bank) and the answer to the driver is
60000h. 75300h (800×600×8) gives 80000h. win98rw takes the start from
ECX and the size from EDX, checks that the block lies after the screen
and inside video memory, and answers its end. It saves windowed DOS
screens in system memory and leaves the block unused, so the driver's
off-screen layout is the one it has on Windows 98: CIRRUSMM's
DirectDraw heap starts at 64D00h at 640×480×8 on both systems, and the
block stays untouched (a VRAM dump after LOSTPROBE).

## 5. Observed

- `CIRRUS.VXD` (Windows 98, "dynamic", init order 28000000h, the same as
  the VDD's) links to VDD services 0Eh, 0Fh and 11h during
  initialisation. With our VDD it registers port 3CEh with
  VDD_Register_Virtual_Port, fills 28 of the 62 dispatch entries,
  answers GET_TOTAL_VRAM_SIZE with 4 MiB (QEMU's Cirrus) and CF set, and
  GET_CHIP_ID with EAX = 100000h and CF clear.
- `FRAMEBUF.DRV` calls API 85h (VDD_GET_DISPLAY_CONFIG) from LibMain
  with ECX = 4Ah, the size of `DISPLAYINFO`; its `Enable(InquireInfo)`
  then returns a GDIINFO for 640x480x8 (version 400h, PDEVICE 428h bytes).
- `CIRRUSMM.DRV`'s `Enable(InquireInfo)` calls API **8Dh**, a Windows 98
  function beyond `minivdd.h`'s list, with EBX = ECX = EDX = 0. The
  Windows 95 DDK's "VDD Functions" page counts ten functions a display
  driver can call (80h-89h), so 8Dh is a Windows 98 addition. Black box
  answers: EAX unchanged, 0 or FFFFFFFFh make Enable fail; EAX = 1 lets
  it go on (our choice: 1). `ATIR3.DRV` calls it too. With EAX = n > 1
  it then calls API **8Bh** with EBX = n and EDX = FFh, so 8Dh reports a
  count of something and 8Bh asks about the units after the first; 1
  means one unit and no 8Bh call. `minivdd.h` names them VDD_OPEN and
  VDD_ENABLE. On SE (Rage Pro AGP) the 16-bit display code outside the
  ATI driver calls 8Dh with ECX = 20h, EDX = 2 and gets 1, and then 8Fh
  (VDD_OPEN_KEY) with ECX = 4 and EDX = 0 or 1, which gives 0; win98rw's
  own 16-bit code makes no such calls.
- API 85h with ECX = 4Ah occurs on both ATI and Cirrus. The earlier
  50-byte limit avoided a fault on return. See the stack test below.
  `diDevNodeHandle` must be the display adapter's devnode. The ATI
  driver finds all its registry keys from it
  ([configmg.md](configmg.md)).
- `ATIR3.VXD` (Windows 98 ATI Rage mini-VDD, "dynamic") on 86Box's Rage
  Pro links to VDD services 14h and 0Eh, Exec_VxD_Int,
  _Allocate_Device_CB_Area, Get_VMM_Version, Install_IO_Handler (about
  200 ports of its chip, many above 400h) and Disable_Global_Trapping.
  It runs INT 10h AX=A012h and AX=A006h through Exec_VxD_Int, fills 29
  of 62 dispatch entries, answers GET_CHIP_ID with 64h and
  GET_TOTAL_VRAM_SIZE with ECX = 0, CF set. That is a handled call
  with no size yet at the end of Device_Init, when the kernel asks.
  The kernel uses the size only for VFlatD on a Cirrus chip (chip ID
  40h), so it logs that the size is not known and nothing else
  changes. The display driver itself writes VideoMemory 800000h and
  DirectDraw gets its heaps from the driver (HALTEST /V: 3,556,608
  bytes free on PCI, 7,750,912 on AGP).
- `ATIR3.DRV` calls API 83h with ECX = 5, EDX = 570000h (its code
  selector and an offset). The mini-VDD answers through the client
  registers: Client_EDX = 1FFFh and Client_EDI = the linear address of
  the system VM's LDT (our LDT had limit 1FFFh); the driver has made a
  flat selector (AllocSelector, base 0, limit FFFFFFFFh) just before.
- With that, `CIRRUSMM.DRV`'s Enable(EnableDevice) goes: API 86h
  (PRE_MODE_CHANGE: the mini-VDD runs INT 10h twice through
  Exec_VxD_Int, with the VM's client in protected mode), API 80h with
  ECX = 4B000h (640x480 bytes), API 83h (the mini-VDD calls Map_Flat),
  API 87h (POST_MODE_CHANGE, INT 10h again), API 82h (SAVE_REGISTERS),
  DIB_Enable, DIB_SetPaletteTranslateExt, then returns 1 with a
  DIBENGINE for 640x480x8. The screen is in that mode (QEMU screendump).
- The driver's `BitBlt` with PATCOPY and a screen to screen SRCCOPY
  draw without calling DIBENG: the chip's blitter does them.
  `RealizeObject` for a brush goes to DIB_RealizeObjectExt.

So the VMM must let a VxD run V86 interrupts (Exec_Int, Exec_VxD_Int)
while the VM's client is in protected mode: we run them on the DPMI
client's real mode stack, registers in and out, segment registers not
passed. Map_Flat on a protected mode client uses the selectors of the
client frame (Client_ES..GS hold them during the VDD API).

`ATI2VXAE.VXD` (ATI's Mach64 mini-VDD for Rage Pro to Rage Mobility)
answers API 83h with ECX = 475C0000h + n as a set of queries from its
display driver (see [win16-display.md](win16-display.md) section 8). It
uses `_GetDescriptor`, `_SetDescriptor` and `_Allocate_LDT_Selector` for
them, and SHELL service 11h (win98rw returns a hook handle without
delivering broadcasts). `NMGC5VDD.VXD`
(NeoMagic) calls INT 10h AX=4F14h in its Sys_Dynamic_Device_Init and
fails it when the BIOS does not answer.

### DISPLAYINFO on Windows 98 SE

On the 86Box Rage Pro PCI with BASE, a standalone Win16 program on
the running Windows 98 SE desktop obtained the VDD entry via INT 2Fh
AX=1684h, BX=000Ah. It filled a 96-byte buffer with A5h and called
the entry with EAX=85h, EBX=1, EDX=0 and ES:DI pointing at the buffer.
The following lengths are in bytes. On success EAX was zero and the
first word was the requested length. Bytes after the listed groups
retained A5h. Carry was clear on success and failure in these tests.

| ECX tested | Bytes written | Last group returned |
|---|---:|---|
| 0, 8, 32, 33 | 0 | Failure, EAX = FFFFFFFFh |
| 34 through 49 | 32 | Mode through planes and depth |
| 50, 51, 52, 60, 66, 70, 72, 73 | 50 | Refresh, monitor and sync polarity |
| 74, 76, 80, 96 | 74 | Desktop width and height |

With ECX=74, EBX values 0, 2, 3, 10, FFFFh, 10001h and FFFFFFFFh
also returned FFFFFFFFh without touching the buffer. The successful
reply included the installed driver name and monitor data. Bytes
50 to 65 were zero. DWORDs at offsets 66 and 70 were 640 and 480.
At 640×480×8 on the same PCI card, the 16 bytes at offset 8 held
`atir3.drv` with the Windows 98 SE package and `ati2drae.drv` with
BASE, zero padded in both cases. Each matched `DEFAULT\drv` under
the adapter's display class key. Both win98rw entry points now read
that value for the enabled display node, even before mini-VDD PnP.
Missing, empty or oversized names and disabled or absent adapters
retain `DISPLAY`. We use the mode dimensions for the desktop.

On the BASE installation the monitor limits were 30–115 kHz and
45–125 Hz, with refresh bounds 59–125 Hz and positive sync polarities.
For a separate experiment on win98rw we registered a monitor node
using the same monitor settings and supplied the observed fields.
The Win16 probe then matched the Windows 98 SE 74-byte reply except
for the two system-specific devnode handles. The driver read the
monitor's Driver value, but InquireInfo still returned zero after
the DAL queries. This only tests the contents of the 85h reply.

`VDDPROBE.EXE` (`tools/vddprobe`, Win16) repeats the call on the AGP
board and adds the functions BASE calls around `DDHAL_SetInfo`. On SE
the 85h reply with ECX = 4Ah matched the PCI result above (flags 0,
refresh 59–125 Hz, monitor node, `++` polarities), and so does
win98rw's with the [monitor's devnode](configmg.md#the-monitors-devnode).
Function BFh, which BASE calls once per
mode with EBX = 1 and ECX = 4Ah, is not provided by the SE VDD either:
all registers come back unchanged with carry clear and the buffer is
untouched, as on win98rw (and C0h behaves the same). 8Dh from a
program returned EAX = 0 on SE and 1 on win98rw; the display driver's
own call during Enable is the case our answer is made for.

On the same Windows 98 SE system a test VxD called service 14h with
the system VM handle in EBX, EDX=0 and separate 96-byte buffers filled
with A5h in EAX and EDI. Only the buffer addressed by EAX changed.
Requests for 34, 49, 50, 74 and 80 bytes returned the same field groups
and length word as the Win16 entry, EAX=0 and CF clear. A 33-byte
request left both buffers intact and returned FFFFFFFFh with CF set.
ECX changed during the call. A second test passed the returned display
devnode in EBX and zero in EDI and also received the 74-byte reply.
ATI2VXAE uses both forms of EBX with EDI=0.

Both ATIR3 and ATI2DRAE placed ES:DI 76 bytes below the pre-call
SS:SP. The last word of the 74-byte reply occupies the location of
the return IP during the far call. A second Windows 98 SE test used
this layout and read the last DWORD immediately on return. It was
480 including a zero high word. In win98rw the DPMI host now takes
the return from the client frame before writing an overlapping
reply. For other buffers the stub still returns with RETF.

#### The mode fields

On SE the mode fields come from `HKCC\Display\Settings` at every call,
not from the mode on the screen. While a program shows a temporary mode
(`ChangeDisplaySettings` with `CDS_FULLSCREEN`), 85h still describes the
mode of the registry. Values missing there give:

| Missing | EAX | Reply |
|---|---|---|
| `Resolution` | FFFFFFFFh | flag 10h, size 0x0 |
| `BitsPerPixel` | FFFFFFFFh | flag 8, depth 0 |
| `DPILogicalX` or `DPILogicalY` | 0 | flag 20h |

While the driver's `ValidateMode` runs, the settings hold the mode being
validated: BASE calls 85h once for each mode and reads that mode's size
and refresh limits (720x480, 768x576 and so on).

Ours: the kernel keeps the mode in its own [override](#7-our-choices-for-the-first-version),
not in the registry, so 85h always has a mode and gives the one GDI32 is
setting. GDI32 names the mode with vendor call 17h around each
`ValidateMode`, so the driver sees the same limits as on SE. It takes heights from 100 lines, as the V1000 has 512×192 (up to #796 200).

### Monitor data

Measured on 25 December 2026 on 86Box (Rage Pro PCI and AGP, BASE and
ATIR3) with chosen registry values and EDID blocks; each case is a
restart and a read of 85h and 8085h with [VDDPROBE](../testing/display-ids.md#the-monitor).
The code is `common/monitor.c`, its host test `test_monitor` in
[cfgtest.c](../../tests/host/cfgtest.c).

The fields of `DISPLAYINFO` (`minivdd.h`) and the flags for them:

| Offset | Field |
|---|---|
| 32, 34 | highest and lowest refresh rate at this resolution, Hz |
| 36, 38 | lowest and highest horizontal rate, kHz |
| 40, 42 | lowest and highest vertical rate, Hz |
| 44 | the monitor's devnode |
| 48, 49 | horizontal and vertical sync polarity, `+` or `-` |

| Flag | Meaning |
|---|---|
| 40h | there is no monitor devnode |
| 80h | the monitor's ranges are not valid |
| 100h | the adapter's `RefreshRate` turns the monitor's numbers off |
| 200h | only the highest refresh rate (offset 32) is valid |

The devnode is given whenever there is one, whatever the flags.

**RefreshRate.** 85h first reads `DEFAULT\RefreshRate` below the
adapter's driver key. BASE's INF writes `-1`, ATIR3's `0`.

| `RefreshRate` | Reply |
|---|---|
| a number above 0 (`075` is 75) | flags 280h, highest refresh = the number, the rest 0 |
| `-1` | the monitor's data |
| `0`, missing, below -1, or not just a number (`60,72`, `75.5`, ` 75`, `optimal`) | flags 180h if the monitor has valid ranges, else 380h; the numbers are 0 |

8085h acts as if the value were `-1`.

**The monitor's data.** With valid ranges the flags are 0 and all fields
are set. Without them, but with an EDID, the flags are 280h and the
highest refresh is the highest [EDID timing](#edid-timings) at the
resolution, or 0 if it has none. With neither the flags are 80h and all
numbers 0.

**Which ranges.** The monitor's driver key may have
`MODES\width,height` keys with `Mode1`, `Mode2` and so on. Its key with
the width nearest to the mode's is used: the height does not matter, and
the first key wins a tie. The values are read from `Mode1` until one is
missing. If there are no such keys, or the chosen one has no `Mode1`,
`MonitorRanges` in the monitor's hardware key is used.

**The range string** is `hlo-hhi,vlo-vhi,hpol,vpol` in kHz and Hz, such as
`30-115,45-125,+,+`. Fractions are cut off (`61.9` is 61). A part with a
single number sets only the upper limit; the lower one is 0. The
polarity is the character itself.

**The refresh limits.** `lines` is the height times 1.05 up to 600 lines,
and times 1.08 above:

- lowest = the larger of `hlo * 1000 / lines` and `vlo`,
- highest = the smaller of `hhi * 1000 / lines` and `vhi`,

both rounded down. With several `ModeN` the lowest and highest of all are
taken, while the ranges and polarities are those of the last one. The EDID
timings of exactly this resolution then widen the limits. Finally, if the
lowest is above the highest it becomes the highest: `30-35,50-90` at
1024x768 gives 42-42, and 50-60 with a 60 Hz timing in the EDID.

#### EDID timings

- Bytes 35 to 37, the established timings; 1024x768 interlaced counts as
  43 Hz.
- The standard timings: width `(b + 31) * 8`, height by the aspect bits,
  refresh 60 + the low five bits.
- The detailed timings: pixel clock / (total width * total height),
  rounded down. The interlace flag is not looked at.

The checksum is not checked. The range descriptor (FDh) is not read here:
it becomes `MonitorRanges` when the monitor is
[found](configmg.md#the-monitors-devnode).

Ours: on SE a malformed range string gives numbers from memory, and one
with spaces hung the test. We ignore a malformed string as if it were
missing, allow blanks, and give 0 for a missing polarity.

### BASE's queries before DDHAL_SetInfo

On SE with BASE on the Rage Pro AGP (P3B-F, the C06b profile) every call
of the VDD's entry was logged by a patched 86Box, which reads only the
registers at the entry and at the return. After its 85h call the driver
makes these 83h queries, n standing for ECX = 475C0000h + n:

0, 1, 2, 3, 15h, (85h), 5, (85h), 18h (EAX = 0), 11h (EDI 5 becomes 1),
(80h with 4B000h), 4, (86h), 0Ah, 13h (EDI 0 becomes 1), 13h with
EBX = 800000h (EAX = the driver's DS), (87h), 16h (ECX = 3).

win98rw makes the same calls in the same order with the same results,
apart from selectors, devnode handles and linear addresses. Query 5 also
returns the LDT's limit, 2FFFh on SE and 0FFFh here (1FFFh before the LDT grew on demand), and after query 4
carry is set on SE and clear here; neither changed what the driver did
next. The monitor's fields of 85h were the only other difference. BASE does
not call 8085h.

### 8Dh on a running desktop

API 8Dh returned zero on this already running desktop. Returning
zero at startup in win98rw stopped BASE before its first 85h call.
The startup response remains 1.

### Display devnode notification

The installed ATI BASE INF names `*vdd` in DevLoader and the mini-VDD
file in `DEFAULT\minivdd` under the display software key. For an enabled
PCI display, after static initialisation, offer the node to the loaded
driver using the [PnP driver convention](vxd-services.md#112-notes-for-our-kernel).
EBX is the same devnode as in DISPLAYINFO, EDX is DLVXD_LOAD_DRIVER.
Only deliver CONFIG_START on success with a registered handler. Report
the dispatch table after the notification even when the driver declines
the node. The kernel does this at every boot, as Windows 98 SE does;
`W98RW_VDD_PNP=0` turns it off.

On 86Box build 11669, ATI2VXAE.VXD returned EAX = 0 with carry set
and left additional dispatch entries in place. Its API 83h answers
changed as well. On Rage Pro PCI the four queries starting at 475C0000h
returned Client_EDX = 0Fh, 16h, 70h, 70h without notification. With the
node they returned the four LDT selectors allocated by the mini-VDD
(22Fh, 237h, 23Fh, 247h in the test). The second query mapped physical
E0FFF000h even though Client_ESI was E07FF000h. Do not infer a mapping
from the client registers alone. See the [Win16 results](win16-display.md#rage-pro-in-86box-build-11669).

Separate diagnostic boots offering the node to ATIR3.VXD on Rage Pro
and ATI2VXAG.VXD on QEMU RV100 stopped in ring 0 at vector 2Eh with
EAX = 800000ECh. That is a call of KeQueryPerformanceCounter by number,
which Windows 98 SE answers too; see
[kernel functions by number](vxd-services.md#161-kernel-functions-by-number-int-2eh-in-ring-0).
With it, ATI2VXAG.VXD on RV100 returns from PNP_NEW_DEVNODE with
EAX = 0 and carry set, registers 20 of the 62 mini-VDD functions and
answers GET_CHIP_ID with 51591002h. Since carry is set it gets no
CONFIG_START. In the [ATIR3 recheck](../testing/rage-pro.md)
on 86Box 11669, both buses reached PNP_NEW_DEVNODE and registered 29
of 62 functions with EAX = 0 and carry set. The later EnableDevice
fault occurred with and without notification. That run predates the
[common NE fixup change](win16-display.md#ne-fixups-of-types-11-and-13).

On Windows 98 SE in QEMU with the same package, a debugger stop at
ATI2VXAG's control procedure showed this order of messages:

1. Sys_Dynamic_Device_Init (1Bh), carry clear.
2. PNP_NEW_DEVNODE (22h) with the display node in EBX and EDX = 2
   (DLVXD_LOAD_DRIVER). It returned EAX = 0 with carry set, the same
   answer win98rw gets.
3. Init_Complete (2) and Sys_VM_Init (3), both with carry clear.
4. Begin_PM_App (15h), messages 31h and 33h, and the thread messages
   (1Dh–21h).

So the mini-VDD declines the node on Windows 98 SE as well and never
receives CONFIG_START itself. The notification still matters: without
it ATI2VXAE.VXD answered the BASE registration queries with raw values
and ATI2DRAE.DRV stopped with #GP on selector 0016h. win98rw sends PNP_NEW_DEVNODE after the
init messages and gives a dynamic VxD loaded at boot no Init_Complete.
A test build that sent both in Windows 98 SE's order changed nothing
in InquireInfo or EnableDevice on RV100, so the kernel keeps its
order.

### Mini-VDD boot on RV100

Windows 98 SE in QEMU `ati-vga,model=rv100` with EXTRA's ATI2VXAG.VXD
was traced with a debugger: breakpoints at the mini-VDD's control
procedure, at VDD's PM API entry and on returns into the driver's
object ranges from VMM, VDD and CONFIGMG services. Only registers,
stack arguments and the data the services returned were recorded.
QEMU's `-trace 'ati_mm_*'` gave the MMIO order on both systems. These
OS answers differed from win98rw and changed the driver's MMIO path:

| Call | Windows 98 SE | win98rw before |
|---|---|---|
| VDD 17h `VDD_EnableDevice` (display node, FFh) | FFh, six times | 0 |
| CONFIGMG `Call_Enumerator_Function`, function 1 | writes the bytes ([configmg.md](configmg.md#pci-enumerator-functions)) | failure |
| PCI command register when first read | 107h | 103h, so the driver wrote it |
| VMM `Get_DDB` with EAX = 1 | VMM's DDB ([vxd-services.md](vxd-services.md#get_ddb-for-vmm)) | 0 |
| VDD 14h without a monitor node | info flags C0h, refresh limits 0 | 80h, 60/60 |
| `_MapPhysToLinear` of 0 bytes | a mapping | 0, so a whole init block was skipped |

### DISPLAYINFO without a monitor

On that RV100 system no monitor devnode existed. The 74-byte reply had
info flags C0h, that is MONITOR_DEVNODE_NOT_ACTIVE (40h) and
MONITOR_INFO_NOT_VALID (80h) in the DDK's `minivdd.h` names, and both
refresh limits zero. The driver name was `ATI2DRAG.DRV`, the mode
640×480×8 and the desktop 280h × 1E0h. win98rw
gives the same flags and zero limits without a monitor node, which it
only lacks when there is no display adapter or no registry: otherwise a
silent monitor is the [Default Monitor](configmg.md#the-monitors-devnode)
with flags 80h, or 380h, as on SE after its monitor detection.

With the six answers above, the mini-VDD's PNP_NEW_DEVNODE work
(registry, PCI reads at 2 and 1Ah, the MMLIB block, PLL reads and the
write to 44h) has the same MMIO order on both systems. TESTVXD checks
each answer.

Still different, not yet explained:

- In API 83h with ECX = 5 win98rw's driver writes MMIO 33Ch (CRTC2
  base) after 148h and 23Ch; Windows 98 SE does not.
- API 83h ECX = 21h with EDX = 0 returns a value that looks like a V86
  far pointer (00C9:0FBCh on SE, 2150:01A4h here); ECX = 29h returns a
  value that looks like a checksum and differs too. The VGA BIOS at
  C0000h is identical; the system BIOS differs only in the disk table.
- VDD 11h returns ESI = C00691CCh, EDI = C00687B4h on SE (addresses in
  VDD's data); win98rw returns FFFF0001h and FFFF0002h.
- VDD 12h on SE changed EAX and ECX; win98rw leaves them.
- The first VDD 0Eh call on SE returned with carry set.

During the driver's Enable, the API 83h queries on SE were ECX = 9,
21h, (85h), 13h, 0Fh, 3, 29h, 18h, 21h, 0Bh, 5, 6, 1Ch, 1Eh, 20h,
**0Ch**, 85h, 21h, then 84h, 8Dh, 8Fh. win98rw's run goes from 20h to
85h and 21h without 0Ch, opens `Rotation\01`, locks a page and
EnableDevice returns 0. The decision between 20h and 0Ch makes no
service call and no MMIO access, so it rests on state set earlier.
On SE the 0Ch query had ESI = 0, EDI = an LDT selector and returned
EAX = 1.

### RV100 video BIOS tables on QEMU

QEMU's `ati-vga` carries SeaVGABIOS, not an ATI video BIOS. A trace of
VMM `_lmemcpy` calls made by ATI2VXAG at boot (arguments only) shows
how the mini-VDD reads its BIOS tables there: it copies 2 bytes from
linear 48h, 1 byte from linear 2, then 6Ah bytes from the address the
first word gave (F841h, the offset of the INT 12h vector), and follows
pointers from that block. So its BIOS image base is linear 0, and what
it parses is the system VM's conventional memory: the interrupt vector
table and whatever DOS keeps at those offsets. The calls are the same
on Windows 98 SE and win98rw up to the third; the fourth source is
4242h on SE and EB43h on win98rw, after which SE makes 127 copies
(a table at 7DA0h) and win98rw 5.

What the mini-VDD builds from this (in its first InquireInfo
structure: 500h at offset 3Ch on SE, 1F4h here, and a capability flag) decides
whether API 83h ECX = 20h is followed by 0Ch, and so whether
EnableDevice succeeds (see [Mini-VDD boot on RV100](#mini-vdd-boot-on-rv100)).
The differences in 83h ECX = 21h and 29h listed there come from the
same reads. Everything else the driver reads before that point matched
SE: MMIO, PCI configuration space through CONFIGMG and PCI BIOS, VMM
and VDD answers, and the registry.

The data is not an OS interface: on real hardware the same reads would
find a different image, and on QEMU SE succeeds only because of what
its own DOS left at those addresses. win98rw does not imitate SE's
conventional memory layout for this. A Radeon 7000 check of
EnableDevice needs a machine with an ATI video BIOS. With an ATI Radeon 7000 BIOS on QEMU (see
[testing/radeon.md](../testing/radeon.md#with-an-ati-video-bios)) the
driver takes the real tables and goes on to query 83h/2 on both
systems.

### First BASE registration query

On the Rage Pro PCI profile at 640×480×8, a trace of the call from
ATI2DRAE.DRV to 83h showed EBX = 1, ECX = 475C0000h and the display
node in EDX. ESI and EDI already held E0000000h and 00400000h on entry.
Passing zero in both gave a zero selector on win98rw.

A separate Win16 program obtained the node from 85h and made just this
first call with the observed inputs. On Windows 98 SE and win98rw
with display PnP, carry was clear and LSL on the returned DX succeeded
with limit 00800FFFh. The selector numbers differed. The limit alone
does not describe the physical mapping.

### Remaining BASE registration queries

On the same PCI profile, a Win16 program repeated the four 83h calls
from InquireInfo followed by the selector pair request. EDX held
the display node from 85h for the first four calls and the last
returned selector for the fifth. The program supplied its own
7EECh-byte data segment in DI after the first call. It checked carry,
LSL and LAR without reading through the returned selectors.

| ECX in | ESI in | Selector limits and types |
|---|---|---|
| 475C0000h | E0000000h | DX data 800FFFh |
| 475C0001h | E07FF000h | DX data 2FFFh |
| 475C0002h | E0800000h | DX data 800FFFh |
| 475C0003h | E07FEC00h | DX data 2FFFh |
| 15h | E07FEC00h | DX data FFFFFFFFh and CX code FFFFFFFFh |

Carry was clear and the types and limits matched on Windows 98 SE
and win98rw with display PnP. The program's own [data segment](win16-display.md#ne-segment-allocation)
initially had limit 7EEBh on win98rw and 7EFFh on Windows 98 SE.
With the allocation fix, ATI2DRAE.DRV also gets 7F00h bytes for
segment 26. InquireInfo still returns zero after the DAL queries.

### Registers behind the BASE selectors

On the same 86Box Rage Pro PCI profile, a second probe read the chip
ID at offsets 7FFCE0h, CE0h, 7FFCE0h and 10E0h through the four DX
selectors in order, then at CE0h and 1CE0h in its own data segment
after registration. The offsets and register names follow 86Box's
`vid_ati_mach64.c`. All six views on each system agreed.

| Register | Windows 98 SE desktop | win98rw before Enable | win98rw after VBE 101h |
|---|---|---|---|
| CONFIG_CHIP_ID | 5C004750h | 5C004750h | 5C004750h |
| CONFIG_STAT0 | 15h | 15h | 15h |
| CONFIG_CNTL | 3802h | 3802h | 3806h |
| MEM_CNTL | 10751A77h | 10751A77h | 10751A77h |
| CRTC_H_TOTAL_DISP | 004F0063h | 0 | 004F0063h |
| CRTC_V_TOTAL_DISP | 01DF020Ch | 0 | 01DF020Ch |
| CRTC_GEN_CNTL | 030B0200h | 024B0200h | 4B0B0200h |

The second and fourth selector bases were 400h apart on SE. On
win98rw their windows only partly overlap and have separate bases.
[Reusing VMM mappings](vxd-services.md#repeated-device-mappings)
preserved all six register views. InquireInfo still returned zero.
On a separate boot, selecting linear 640x480x8 before the call also
left InquireInfo at zero.

On both guests the PCI resource list included 100h ports at 6800h.
A Win16 probe read the same seven registers through that block before
and after the registration calls. On each guest, byte, word and dword
reads agreed with all six memory views. A separate trace during
InquireInfo showed V86 reads of 4750h at 68E0h. These alone do not
establish which values the Win16 helper used.

### Repeating BASE registration

On win98rw, run W16TEST /L /I with ATI2DRAE.DRV, exit W32RUN, then
run the Win16 probe in a second W32RUN in the same boot. The first
83h request with ECX = 475C0000h returned selector 022Fh to both
clients. The mini-VDD allocated it only once. Clearing the entire
LDT on the first exit made LSL fail in the second client.

Keeping VxD selectors exposed a second failure at ECX = 475C0001h.
The mini-VDD freed the eight pages used for the first data segment.
The first page then mapped E0FFF000h and the kernel tried to return
that address to the RAM allocator. With [separate frame accounting](vxd-services.md#141-pages-c-convention),
the second registration reused the eight-page range at E0000000h
and rebound the new client's own data selector. All five calls
completed and all twelve register samples agreed with a fresh boot.
The earlier InquireInfo call still returned zero.

### Display access to the LDT

A Win16 program on Rage Pro PCI called VDD 83h with EBX = 1,
ECX = 5 and EDX = CS, using ATI2VXAE.VXD from BASE. On Windows
98 SE the mini-VDD cleared carry and returned EDI = 80004000h and
EDX = 2FFFh. [VDDLDT](../testing/rage-pro.md#display-ldt-test) changed the
limit of a descriptor it owned twice and saw both changes through
that address. With ECX = 4 and EDX = 0 a separate probe saw
ESI = C8010000h and EDI = 0153F000h. It only recorded the registers
for that call.

On win98rw, the first reply originally gave the kernel address
of the system LDT and its correct byte limit (1FFFh then). During the
[BASE loader experiment](win16-display.md#base-driverinit-and-the-auxiliary-dll)
the display faulted on a read at C01A1798h. This was the upper
DWORD of the descriptor for selector F7h, at C01A16A4h + F0h + 4.

After a successful registration call on the system desktop, VDD
recognizes the exact LDT base and a byte limit that is or was the LDT's
(it grows a page at a time) in the client registers.
It returns a read-only mapping of the live descriptor pages, to which
later pages of the LDT are added. The
pages occupy a separate aligned range. Repeated calls reuse the
mapping until the client releases it or exits. The value of ECX
is specific to the mini-VDD. Other address pairs, including the
second reply above, pass through unchanged.

### The display directory query

On Rage Pro PCI with the full BASE package, VDD 83h with ECX = 4
and EDX = 0 prompted the mini-VDD to call _MapPhysToLinear for four
bytes. A diagnostic build compared the returned ESI and EDI with
the guest page directory's linear and physical addresses in the
memory manager. Both matched. The pair changed when the kernel
layout changed. This is a different request from the LDT query.

With the default eBMMode, DirectDrawCreate stopped on the first
read at the returned address. Declining the mapping in the VMM or
returning carry with both addresses cleared from VDD led to a
later fault. A separate, read-only blank page also failed.
The [version query](win16-display.md#display-version-query)
is an independent control. The [ATI BASE translation sequence](ati-base.md#driver-behavior)
explains why the first query occurs even when GARTAddress is zero.

Our implementation recognizes a successful protected-mode reply
containing that exact address pair. It returns a separate read-only
directory and the physical address of that copy. Each entry initially
refers to an empty table. When the mini-VDD translates the physical
address of one of these tables, the client gets its read-only alias.
The live directory and page tables remain private. No adapter ID or
vendor subcommand selects this behavior.

Committed GART pages are the second source. On SE the driver's
translation of its `GARTAddress` gives the aperture address of the
first page (E6000000h on 86Box's P3B-F). So each committed page of a
[GART reservation](gart.md#5-win98rw) appears in the view as its
aperture address, present and read-only; uncommitting removes it. 
What VxDs get from `_PageAllocate` in one piece is the third source, as
BASE for the Rage Pro keeps its [bus master's descriptors](d3dhal.md#bases-bus-master-and-the-page-directory)
there. The entries hold the physical address, read-only, until the block
is freed. Up to 20 tables (80 MiB) serve both kinds of range.

Only a successful display registration lock on pages of one ordinary
shared allocation can supply the entries in the shared range. Each frame must be writable user
RAM and pinned. The entries carry just the frame address and read-only
present/user flags. The lock counts remain in the kernel. Overlapping
locks keep an entry until the last unlock. Decommit or free clears all
counts for the affected pages. A desktop handoff to DOS leaves these
frames in place. Table storage lasts until the client exits so a cached
alias continues to see cleared entries after release.

The W98RW /T startup check crosses a 4 MiB boundary, rejects an
incomplete lock, verifies the empty and populated tables, checks
read-only access, overlaps two locks and checks release and frame
accounting. See the [PCI controls](ati-base.md#locked-display-buffers).

## 6. VFLATD

`VFLATD.VXD` makes a banked frame buffer look linear: a range of linear
addresses the size of the video memory, of which only the current bank is
mapped; a page fault outside it switches the bank (through the mini-VDD's
bank functions or the display driver's bank routine) and remaps. Display
drivers for banked chips ask for the range through VFLATD's protected
mode API. The Cirrus 5446 has a linear aperture. The GD5429 VLB in
86Box needs the following subset of VFlatD.

Function 3 of the same API makes a range for a driver that brings its own bank
routine: EAX = the size, EBX = the bank size, ESI = the physical address of the bank,
ES:DI = 32-bit code without a RET that switches to the bank, CX = its length, up to 100 bytes. A probe on Windows 98 SE got
AX = a selector and EDX = the linear address, the other registers kept, and function 0
answers EAX = 0400h (version), EBX = the selector, ECX = the size, EDX = 0. Prototype: the DDK's `VFLATD_Create_Virtual_Frame_Buffer`.
The Matrox Impression Plus [uses it](../testing/drivers.md#matrox-impression-plus) with 4 MiB and a bank of 4 KiB.
win98rw answers function 0 with EAX = 0400h unless the card is a GD5429 (below); the device is there for every display driver.

### A window switched by the driver

[vflatbank.h](../../kernel/vflatbank.h) serves the range of function 3. Our choices:

- The bank code is copied, gets a RET and runs in the kernel with EAX = the bank. A page fault in the range runs it and maps the
  window's pages at the bank's place in the range. Only one bank is there at a time.
- One window cannot serve an instruction that needs two banks (a `MOVS` within the screen, an operand across the end of a bank): it
  would fault for ever. An address that comes back within four faults is served without the window. A `MOVS` of flat 32-bit code
  is done by the kernel through a buffer, up to the end of a page. For any other instruction up to four pages of the range become
  copies in RAM, the instruction runs alone (EFLAGS.TF), and the pages it wrote go back to the card.
- A mode change (VDD_PRE_MODE_CHANGE) unmaps the window. While a DOS program has the screen, the range is the same spare page as the GD5429's.

`vbanktest` runs such instructions on a simulated card with windows of 4, 16 and 64 KiB and compares the memory.

### GD5429 observations and interface

Sources include the [published VFlatD interface notes](https://www.os2museum.com/wp/undocumented-vflatd/),
the [86Box Cirrus hardware model](https://github.com/86Box/86Box/blob/master/src/video/vid_cl54xx.c)
and external calls from Windows 98 SE's Cirrus driver on 86Box.
With a 1 MiB GD5429 the mini-VDD reports chip id 40h, CRTC 27h
identifies the GD5429 (9Ch ignoring revision bits). After VDD function
86h, CIRRUSMM.DRV asks INT 2Fh AX=1684h BX=011Fh for a protected
mode entry. Without it, EnableDevice returns AX=0 and leaves PDEVICE
empty. With the entry the driver calls DX=1, AX=100h, CX=15 (decimal).
It proceeds to VDD functions 80h, 83h, 87h and 82h once this succeeds.

| DX | Contract used here |
|---|---|
| 0 | Query. EAX=0200h, EBX=selector, ECX=byte count and EDX=linear base. CIRRUSMM.DLL reported the value returned in EDX as DDHALINFO.fpPrimary. |
| 1 | Get_Video_Base. AX counts 4 KiB pages. Return a writable selector in AX and the flat address in EDX. Reuse them for a second request of the same size. |
| 2 | Reset releases the mapping and selector. |
| 5, 6 | Begin and end linear access. The mapping stays available throughout (our choice). |

Success clears carry. Other calls, invalid sizes and allocation failures
return carry set and zero EAX (our choice). Limit this implementation to
the system DPMI client, a GD5429 and the reported VRAM, 2 MiB at most.
With 2 MiB the driver asks for AX=200h pages.
Our choice is a shared DPMI range with an LDT selector so W16HOST can
query its base through INT 31h 0006h. The kernel selects banks itself
and ignores the supplied bank routine at ES:DI. GR0B bit 0 splits A0000h
into two 32 KiB windows. GR09 and GR0A position them in steps of 4 KiB
or 16 KiB (GR0B bit 5). They have 8 bits, so steps of 4 KiB reach 1 MiB: a
larger range sets bit 5 at each fault. Keep two banks resident, evict in rotation,
and invalidate both on VDD_PRE_MODE_CHANGE. A selector alone does not
reserve physical RAM. Release the range when the system client ends.

Two windows at whole banks are not always enough: a `MOVSD` within the
screen whose source crosses from one bank to the next needs three, and
faulted for ever (seen on 86Box in a copy by GDI32). Our choice: an
address that faults again within four faults gets a window around the nearest
multiple of 16 KiB, which holds both halves of the operand. The two windows may
then overlap; the pages in both belong to the later one.

A program that draws a tall line on the banked screen goes through ten banks, so
the fault is the cost of the line. Our choices:

- `page_fault` in [isr.asm](../../kernel/isr.asm) answers a not-present fault of flat ring 3 code in
  the range without the frame that other interrupts get.
- After two faults in a row that went on to the next bank, up or down, a fault moves both windows:
  to its bank and to the one after it. A jump elsewhere (the next line) keeps that. It ends when a
  window is wanted that the last fault took away, as for a copy, which needs its source and its
  destination. A line of 480 rows at 8 bits a pixel then has 5 faults, not 10.
- The page table entries are written without a look at them, and the CPU's copies go all at once
  (CR3). One `INVLPG` for each of up to 16 pages took longer.
- GR0B is written only while its split bit is clear.

`vflattest` counts the faults of lines and copies.

#### Windows that GDI32 moves

A fault costs about 15 µs on a DX4-75, the two port writes that move both windows 0.7. So GDI32
draws lines one pixel wide that are taller than a bank, in all raster operations and dash styles, through A0000h itself
([bankwin.h](../../w32/gdi32/bankwin.h), solid ones [walk.h](../../w32/gdi32/walk.h), dashed and clipped ones `thin` in [pen.c](../../w32/gdi32/pen.c)). This is our choice:

- The kernel says in its hint page (vendor API 31Ch, KERNEL32's `W98RW_BankWindows`,
  [the structure](../../common/vendor/bankwin.h)) where VFlatD's range is, what GR0B holds and what each window shows.
  The base is 0 until the first fault after the mapping, a mode change or a full-screen DOS program: then GDI32
  writes to the linear range, whose fault sets the windows up.
- GDI32 can write the ports, as the system client runs with IOPL 3. It puts both windows side by side and moves them in
  steps of 4 KiB (GR0B bit 5 clear; 16 KiB and bit 5 set when VFlatD's range is larger than 1 MiB), draws the rows that they show, and goes on.
- At the end GR09, GR0A, GR0B and the index register are as they were, so VFlatD's pages are right again. Nobody uses them in between:
  the timer switches no threads inside GDI32.
- Only an interrupt can take the chip away, for a full-screen DOS program. Each part of a line is drawn with
  interrupts off, for up to 102 rows or so many pixels of a flatter line, after a look at the base. If that is 0 the part goes to the linear range,
  which is the scratch page then, and nothing is put back.
- A line that VFlatD's windows show already, or that spans less than 32 KiB, is drawn through the linear range:
  the windows stay near it for what is drawn next.

`walktest` draws random lines and polylines this way on a model of the card, compares them with the plain rule and
checks the registers.

The kernel's display owner may have VFlatD's range as its frame buffer.
While a full-screen DOS program has the chip and A0000h, all pages of the range
are the scratch page and the bank registers stay as they are.

## 7. Our choices for the first version

- VM 1 (the DOS VM running the Win32 DPMI client) is "the Windows VM";
  VM handles given to the mini-VDD are VM 1's.
- The kernel's display-owner API (PR #30) stays in charge of full screen
  DOS boxes; the mini-VDD's mode switch callbacks are not called.
- `VDD_GET_DISPLAY_CONFIG` and `VDD_Get_DISPLAYINFO` default to 640x480,
  8 bits per pixel, 96 DPI. They read the kernel's `W98RW_VIDEO`
  override with the same mode parser as GDI32. The Display page's
  registry values still only set GDI32's default. For a Win16 driver
  desktop, GDI32 can change the depth and resolution returned by both
  calls before invoking ReEnable. Our private INT 2Fh AX=D917h takes
  ECX=8, 16, 24, 32 or 0 (boot setting) from the foreground system VM
  in protected mode. EDX holds height << 16 | width, or 0 to keep the
  resolution; ECX=0 also restores the boot resolution. KERNEL32 exports
  this as `W98RW_DisplayDepth(bpp)` and `W98RW_DisplayMode(w, h, bpp)`.
  The override lasts until changed or the desktop DPMI client exits.
  This is independent of registering a frame buffer with AX=D909h.
  A mini-VDD can put it above the user address range,
  as ATIR3 does at F0000000h, or in pages it reserved itself (ATI2VXAA). AX=D909h
  accepts such a range when its first page maps the card's memory and
  refuses one that maps RAM. The depth request maps no memory.
