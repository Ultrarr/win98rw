# VxD services: clean-room specification

This file describes, in words, how a set of Windows 95/98 services behave
as a VxD sees them. It is written under [CLEANROOM.md](../CLEANROOM.md)
from published documentation, published headers, open-source projects
and Ralf Brown's Interrupt List only. No Microsoft binary was
disassembled, dumped or read for it. Some behaviour was observed from
outside, by running test programs and test drivers of our own on Windows
98 SE, and unmodified drivers on win98rw. Those passages say so.

Every statement names its source in square brackets. Where no public
source says something, the text says **not documented**; where this file
recommends a behaviour for our kernel that no source prescribes, it says
**our choice**. An implementer should treat "our choice" items as
reasonable defaults that may be revised when real drivers are observed.

Numbers given here (device ids, service order, flag values, error codes,
structure members) come only from the published headers named next to
them.

## Sources and the short names used for them

- **[DDK95: name]** Windows 95 DDK online documentation, page `name`
  (the HTML edition mirrored at techshelps.github.io/MSDN/WIN95DDK).
- **[DDK31: name]** Windows 3.1 DDK, "Virtual Devices" reference
  (vdag31qh.hlp, mirrored at dos-help.soulsphere.org), page `name`.
- **[vmm.h]**, **[vxdldr.h]**, **[vxdldr.inc]**, **[v86mmgr.inc]**,
  **[vpicd.h]**, **[configmg.h]**, **[ios.h]**, **[vcache.h]**,
  **[mmdevldr.h]** Windows 95 DDK headers (copyright 1993-95), from the
  public mirror github.com/JackTrapper/WindowsInclude.
- **[mssndsys]** Windows 95 DDK sample `mmedia/samples/mssndsys/vxd/
  cnfgmgr.h` (inline wrappers of the boot log services), and
  **[vxdwraps.h]** the Windows 98 DDK's C wrapper prototypes, both from
  the public mirror github.com/steward-fu/wadk.
- **[RBIL #n]** Ralf Brown's Interrupt List, release 61 text files
  (mirror github.com/sebras/rbil), table or entry number `n`.
- **[KB Qn]** Microsoft Knowledge Base article `n`.
- **[MSDN-dynvxd]** MSDN technical article "Dynamically Loading VxDs"
  (msdn_dynvxd).
- **[SDK-devio]** Win32 SDK, "Loading and Opening the VxD" (devio_0yqs).
- **[Win95-static]** MSDN "Windows 95" overview, "Initializing Static
  VxDs at Startup" (DNWIN95 S6F38).
- **[Win95-blockio]** MSDN "Windows 95" overview, "Block I/O Subsystem"
  (DNWIN95 S678E).
- **[RK95-devices]** Windows 95 Resource Kit, "Devices: The Basics"
  (TechNet cc751098).
- **[OW]** Open Watcom v2 linker sources (open source): `bld/watcom/h/
  exeflat.h` and `bld/wl/c/loadflat.c`.
- **[8259A]** Intel 8259A Programmable Interrupt Controller data sheet
  (cited from memory of that public document).

---

## 1. VXDLDR (device id 27h)

### 1.1 Identity and service list

- Device id: 27h (`VXDLDR_DEVICE_ID` [vmm.h]).
- Service numbers are the positions in the published service table
  [vxdldr.h, vxdldr.inc], counting from 0:

  | No. | Service | Kind |
  |---|---|---|
  | 0 | VXDLDR_GetVersion | register call |
  | 1 | VXDLDR_LoadDevice | register call |
  | 2 | VXDLDR_UnloadDevice | register call |
  | 3 | VXDLDR_DevInitSucceeded | register call |
  | 4 | VXDLDR_DevInitFailed | register call |
  | 5 | VXDLDR_GetDeviceList | register call |
  | 6 | VXDLDR_UnloadMe | register call |
  | 7 | _PELDR_LoadModule | C call |
  | 8 | _PELDR_GetModuleHandle | C call |
  | 9 | _PELDR_GetModuleUsage | C call |
  | 10 | _PELDR_GetEntryPoint | C call |
  | 11 | _PELDR_GetProcAddress | C call |
  | 12 | _PELDR_AddExportTable | C call |
  | 13 | _PELDR_RemoveExportTable | C call |
  | 14 | _PELDR_FreeModule | C call |
  | 15 | VXDLDR_Notify | hook point (see 1.8) |
  | 16 | _PELDR_InitCompleted | C call |
  | 17 | _PELDR_LoadModuleEx | C call |

  The DDK reference says VXDLDR "exports eight services" and eight PE
  loader services [DDK95: Reference (VXDLDR)]; the header has the
  eighteen entries above, the last two being later additions.

- Constants [vxdldr.h]:
  - `VXDLDR_INIT_DEVICE` = 1 (flag for LoadDevice).
  - Error codes: `VXDLDR_ERR_OUT_OF_MEMORY` 1, `VXDLDR_ERR_IN_DOS` 2,
    `VXDLDR_ERR_FILE_OPEN_ERROR` 3, `VXDLDR_ERR_FILE_READ` 4,
    `VXDLDR_ERR_DUPLICATE_DEVICE` 5, `VXDLDR_ERR_BAD_DEVICE_FILE` 6,
    `VXDLDR_ERR_DEVICE_REFUSED` 7, `VXDLDR_ERR_NO_SUCH_DEVICE` 8,
    `VXDLDR_ERR_DEVICE_UNLOADABLE` 9, `VXDLDR_ERR_ALLOC_V86_AREA` 10,
    `VXDLDR_ERR_BAD_API_FUNCTION` 11; `VXDLDR_ERR_MAX` 11.
  - Notification codes: `VXDLDR_NOTIFY_OBJECTUNLOAD` 0,
    `VXDLDR_NOTIFY_OBJECTLOAD` 1.
  - V86/PM API function codes: `VXDLDR_APIFUNC_GETVERSION` 0,
    `VXDLDR_APIFUNC_LOADDEVICE` 1, `VXDLDR_APIFUNC_UNLOADDEVICE` 2.
- Meanings of the error codes as the DDK words them [DDK95:
  VXDLDR_LoadDevice]: bad device file = "the VxD file cannot be used";
  device refused = the requested operation is not permitted (the
  device's control procedure said no); duplicate device = the operation
  has already been performed on this device; file open error = the file
  could not be opened; file read = the file could not be read; in DOS =
  "a system error occurred"; no such device = the device was not found;
  out of memory. The DDK page gives no text for 9, 10 and 11; their
  names are the only description: the device cannot be unloaded; a V86
  data area could not be allocated; bad API function number (RBIL also
  lists 0Bh as "invalid function number" for the V86/PM API [RBIL
  #02667]).

### 1.2 VXDLDR_GetVersion

- No input. Output: EAX holds the version, major in AH, minor in AL
  [DDK95: VXDLDR_GetVersion]. The C wrapper in the header returns it as
  a WORD [vxdldr.h].
- Error reporting: none documented.
- The value Windows 98 returns: **not documented**.

### 1.3 VXDLDR_LoadDevice

- Input [DDK95: VXDLDR_LoadDevice]:
  - EDX = linear address of a zero-terminated string holding the VxD's
    file name.
  - EAX = flags: `VXDLDR_INIT_DEVICE` to have the system initialise the
    device; 0 to have the calling VxD do the initialisation itself and
    send Sys_Dynamic_Device_Init.
- Output on success: carry clear, EAX = address of the device's DDB
  (VxD_Desc_Block), EDX = device handle. The header's C wrapper confirms
  this: on success it stores EAX as the DDB pointer and EDX as the
  `DeviceInfo` pointer, so **the device handle is the address of that
  device's DeviceInfo structure** [vxdldr.h, DL_LoadDevice].
- Output on failure: carry set, EAX = one of the error codes in 1.1.
- Registers used: EAX and EDX [DDK95: VXDLDR_LoadDevice].
- Only files marked dynamically loadable are loaded: "The VxD loader
  (VXDLDR) loads only VxDs with that flag" [DDK95: About the VxD
  Loader]. The mark is the LE module flags value for a dynamic VxD
  (section 12). What error a static VxD gets: **not documented**
  (`VXDLDR_ERR_BAD_DEVICE_FILE` is the natural fit; our choice).
- With flags = 0 the caller must later call VXDLDR_DevInitSucceeded or
  VXDLDR_DevInitFailed "to free the system resources tied to the VxD",
  and do so before calling VXDLDR_UnloadDevice [DDK95:
  VXDLDR_LoadDevice].
- How the system initialises a device with `VXDLDR_INIT_DEVICE`: it sends
  Sys_Dynamic_Device_Init to the device's control procedure [DDK95:
  SYS_DYNAMIC_DEVICE_INIT]. A dynamic VxD does **not** receive
  Sys_Critical_Init, Device_Init or Init_Complete [DDK95:
  Initialization]. If the control procedure returns carry set, the load
  is refused (the control procedure "can reject either a load or an
  unload request" [DDK95: Initialization]); the error code then is, by
  its name, `VXDLDR_ERR_DEVICE_REFUSED` (the mapping of the refusal to
  this code is our reading of the names; the DDK does not say it in one
  sentence).
- The DDB returned is used by callers: IOS reads the driver's DRP
  address from the `DDB_Reference_Data` member of the DDB returned by
  the loader [DDK95: Device Driver Loading]. So the DDB must be the
  device's real DDB inside its loaded image, with its fields intact.

**Where the file is looked for.** The DDK says only "address of a
null-terminated string containing the VxD's filename" [DDK95:
VXDLDR_LoadDevice]. A search order for a bare file name is **not
documented** in any source consulted. Related public facts:
- RBIL, for the V86/PM API, marks the location as uncertain: "driver
  must reside in current directory or Windows system directory???"
  [RBIL #02666].
- The Win32 article passes a bare file name, `\\.\VDYNDEBD.VXD`, to
  CreateFile and does not describe a search [MSDN-dynvxd].
- IOS keeps its port, miniport and value-added drivers in
  `SYSTEM\IOSUBSYS` and loads them from there [DDK95: Device Driver
  Loading] (so IOS evidently passes names that already point into that
  directory; whether as full paths is **not documented**).
- Static VxDs are taken from `SYSTEM\VMM32` when present there
  [Win95-static].

**Duplicates.** Whether loading a module that is already loaded returns
the existing device or an error is **not documented** as such. Public
hints:
- `DI_LoadCount` is commented "Reference Count" [vxdldr.h] (the DDK page
  calls the same member `DI_Loaded`, "nonzero if the VxD is currently
  loaded" [DDK95: DeviceInfo]).
- For Win32 opens, "it is loaded into memory only once" and is unloaded
  "after all applications that opened the VxD have closed it"
  [MSDN-dynvxd]; "The SYS_DYNAMIC_DEVICE_INIT message will be sent only
  once" [MSDN-dynvxd].
- IOS loads "every .VXD file in SYSTEM\IOSUBSYS that isn't already
  loaded", sending Sys_Dynamic_Device_Init only to those not previously
  loaded [DDK95: Device Driver Loading]: IOS itself avoids double loads.
- `VXDLDR_ERR_DUPLICATE_DEVICE` exists [vxdldr.h].

**Devices the kernel has built in.** Sound VxDs load DSOUND.VXD by file
name (ES1688.VXD tries `dsound.vxd`, then `SYSTEM\`, `VMM32\` and
`IOSUBSYS\`; seen on 86Box, G09b). Our DirectSound device is built in
(section 20), so there is no file. When no file is found and the name
without path and extension is a built-in device's DDB name, LoadDevice
succeeds with that DDB and EDX = 0 (no handle; our choice: Windows 98
would have loaded the file and returned the loaded device).

### 1.4 VXDLDR_DevInitSucceeded and VXDLDR_DevInitFailed

- Input: EDX = device handle as returned by LoadDevice [DDK95:
  VXDLDR_DevInitSucceeded, VXDLDR_DevInitFailed].
- Output: carry clear on success; carry set and EAX = error code on
  failure. Uses EAX.
- Use: after a VxD loaded another one with flags = 0 and sent it
  Sys_Dynamic_Device_Init itself, it reports the outcome with one of
  these. What VXDLDR does on DevInitFailed beyond "free the system
  resources tied to the VxD" (in particular whether it unloads the image
  at once) is **not documented**.
- What happens if neither is called, or one is called for a device that
  was loaded with `VXDLDR_INIT_DEVICE`: **not documented**.

### 1.5 VXDLDR_UnloadDevice and VXDLDR_UnloadMe

- UnloadDevice input: BX = device id of the device to unload; if the id
  is -1 (FFFFh in BX), EDX = address of a zero-terminated string holding
  the VxD's module name [DDK95: VXDLDR_UnloadDevice]. The header's C
  wrapper loads only BX and EDX [vxdldr.h, DL_UnloadDevice]. Output:
  carry clear on success, carry set and EAX = error code on failure.
  Uses EAX.
- The DDK UnloadMe page names the "undefined" id `UNDEFINED_DEVICE_ID`
  [DDK95: VXDLDR_UnloadMe], whose value in vmm.h is 0 [vmm.h]; the
  UnloadDevice page and RBIL say -1 / FFFFFFFFh [DDK95:
  VXDLDR_UnloadDevice, RBIL #02666]. The two sources disagree;
  accepting both 0 and FFFFh as "use the name in EDX" is our choice.
- The module name is "the module name as stored in LE header" [vxdldr.h,
  DI_ModuleName]; RBIL says the comparison is case-sensitive [RBIL
  #02666].
- UnloadMe input: BX = VxD id, or the undefined id with DS:EDX = name;
  carry clear/set on success/failure; "unloads a self-loaded VxD"
  [DDK95: VXDLDR_UnloadMe]. When the unload takes effect relative to the
  caller's own return (the caller's code is being unloaded) is **not
  documented**.
- Before unloading, the device's control procedure receives
  Sys_Dynamic_Device_Exit and may refuse [DDK95: Initialization]. The
  VxD must release its own hooks and resources then; "the unloading
  services perform no cleanup" (examples given: Unhook_V86_Int_Chain,
  Cancel_Call_When_Idle) [DDK95: Initialization].
- "A dynamically loadable VxD that provides VXD services cannot be
  dynamically unloaded" [DDK95: Limitations of Dynamically Loadable
  VxDs]; the matching error is by name `VXDLDR_ERR_DEVICE_UNLOADABLE`.
- Unloading a device that is not loaded: by name
  `VXDLDR_ERR_NO_SUCH_DEVICE`.
- Reference counting on unload (whether an unload of a device loaded
  twice only decrements the count): **not documented** beyond the
  "Reference Count" comment.

### 1.6 VXDLDR_GetDeviceList

- No input. Output: EAX = address of the first DeviceInfo structure in
  VXDLDR's list [DDK95: VXDLDR_GetDeviceList]. The list is linked through
  `DI_Next`, NULL at the end [DDK95: DeviceInfo].
- Whether statically loaded VxDs appear in the list: **not documented**
  (the header calls it "the list dynamically loaded vxds" [vxdldr.h]).
- Empty list: presumably EAX = 0; **not documented**.

### 1.7 DeviceInfo and ObjectInfo structures

Members, in this order [vxdldr.h, vxdldr.inc, DDK95: DeviceInfo]:

| Member | Type | Meaning |
|---|---|---|
| DI_Next | pointer | next DeviceInfo, NULL at the end |
| DI_LoadCount (alias DI_Loaded) | byte | reference count; nonzero while loaded |
| DI_DDB | pointer | the device's DDB |
| DI_DeviceID | word | the device id |
| DI_ModuleName | pointer | module name as stored in the LE header |
| DI_Signature | dword | value used to verify the structure |
| DI_ObjCount | dword | number of ObjectInfo entries |
| DI_ObjInfo | pointer | array of ObjectInfo, one per object of the VxD |
| DI_V86_API_CSIP | dword | save area for the V86 API entry point |
| DI_PM_API_CSIP | dword | save area for the PM API entry point |

- Layout: the assembler header declares the structure with no alignment
  [vxdldr.inc], which packs it: offsets 0, 4, 5, 9, 0Bh, 0Fh, 13h, 17h,
  1Bh, 1Fh, size 23h. The C header has no packing pragma [vxdldr.h], so
  a C compiler with default alignment would place the members at 0, 4,
  8, 0Ch, 10h, 14h, 18h, 1Ch, 20h, 24h (size 28h). Which of the two the
  real VXDLDR builds is **not documented**.
- The signature value is **not documented**.
- "Do not use the DI_DDB member ... because the DDB may have been freed"
  when handling an unload notification [DDK95: VXDLDR_Notify].

ObjectInfo [vxdldr.h, DDK95: ObjectInfo]: four dwords,
`OI_LinearAddress` (start of object), `OI_Size` (bytes), `OI_ObjType`,
`OI_Resident` ("static object?", zero for non-dynamic VxDs). Object
types [DDK95: ObjectInfo]: RCODE_OBJ -1 (real-mode stub, ignored for
dynamic VxDs), LCODE_OBJ 1 (locked code), LDATA_OBJ 2 (locked data),
PCODE_OBJ 3 (pageable code), PDATA_OBJ 4 (pageable data), SCODE_OBJ 5 /
SDATA_OBJ 6 (static code/data, dynamic VxDs only), CODE16_OBJ 7 (16-bit
V86 segment), ICODE_OBJ 11h, IDATA_OBJ 12h, ICODE16_OBJ 13h
(initialisation-only code, data, V86 code).

Static objects of a dynamic VxD "are never unloaded" and are where a
dynamic VxD keeps non-releasable things such as V86/PM breakpoints
between loads [DDK95: Limitations of Dynamically Loadable VxDs].

### 1.8 VXDLDR_Notify

Not a service to call but a hook point: a VxD that wants to know about
loader activity hooks this service with Hook_Device_Service; VXDLDR calls
it internally "at various stages of its operation" [DDK95:
VXDLDR_Notify]. On entry EAX = notification code; for
`VXDLDR_NOTIFY_OBJECTUNLOAD`: EDI = DeviceInfo of the device, EBX =
ObjectInfo of the object being unloaded, EDX = object number. Each hook
must preserve all registers and chain to the previous one. The exact
moments at which notifications are sent (and the register contents for
`VXDLDR_NOTIFY_OBJECTLOAD`) are **not documented**.

### 1.9 Control messages to a dynamic VxD

- `SYS_DYNAMIC_DEVICE_INIT` = 1Bh, `SYS_DYNAMIC_DEVICE_EXIT` = 1Ch
  [vmm.h].
- Init is sent once, when the device is loaded: by the system when
  LoadDevice got `VXDLDR_INIT_DEVICE`, otherwise by the VxD that loaded
  it [DDK95: SYS_DYNAMIC_DEVICE_INIT]. Exit is "the last message the
  VxD receives when it is unloaded" [MSDN-dynvxd].
- Success is carry clear; the article's sample also returns EAX = 1
  [MSDN-dynvxd]. Failure is carry set [DDK95: SYS_DYNAMIC_DEVICE_EXIT].
- Register contents besides EAX (EBX VM handle etc.) are **not
  documented** on these pages.
- Control dispatch of a dynamic VxD should be in locked code [DDK95:
  SYS_DYNAMIC_DEVICE_INIT].
- Services that only work during system initialisation are not available
  to dynamic VxDs; the DDK lists them, among them
  `_Allocate_Temp_V86_Data_Area`, `_Free_Temp_V86_Data_Area`,
  `_Allocate_Global_V86_Data_Area`, `_AddFreePhysPage`, the
  Get_Profile_* family, `V86MMGR_Set_Mapping_Info`, `V86MMGR_SetLocalA20`,
  `V86MMGR_NoUMBInitCalls`, `V86MMGR_SetAvailMapPgs`,
  `VDMAD_Reserve_Buffer_Space` [DDK95: Limitations of Dynamically
  Loadable VxDs].
- Plug and Play: a dynamic VxD loaded by Configuration Manager or a
  device loader also receives `PNP_NEW_DEVNODE` (section 11).
- Win32 opens: after Sys_Dynamic_Device_Init, the VxD gets
  `W32_DEVICEIOCONTROL` (23h [vmm.h]) with DIOC_OPEN on each open and
  DIOC_CLOSEHANDLE on each close; when the count drops to zero it gets
  Sys_Dynamic_Device_Exit and is unloaded [SDK-devio, MSDN-dynvxd].

### 1.10 V86 and PM API of VXDLDR

Reached through INT 2Fh AX=1684h, BX=0027h [DDK95: Protected-mode API
Elements, RBIL INT 2F/AX=1684h/BX=0027h]. Function in AX (RBIL: EAX):
- 0 = get version. DDK: version in DX [DDK95: Get VXDLDR Version]; RBIL:
  carry clear, AX = 0, DH = major, DL = minor [RBIL #02666].
- 1 = load device: DS:DX = file name. Carry clear on success; carry set
  and AX = error code on failure [DDK95: Load Device]. RBIL adds that on
  success AX = 0 and ES:DI = the loaded VxD's API entry point [RBIL
  #02666].
- 2 = unload device: BX (RBIL: EBX) = device id, or -1 with DS:DX = module
  name [DDK95: Unload Device, RBIL #02666].
- Any other function: carry set, AX = 0Bh [RBIL #02666].

---

## 2. V86MMGR (device id 6)

### 2.1 Service list

Device id 6 (`V86MMGR_DEVICE_ID` [vmm.h]). Service numbers are positions
in the published table [v86mmgr.inc] (RBIL gives the same list [RBIL INT
20 Vx=0006h]):

0 V86MMGR_Get_Version, 1 Allocate_V86_Pages, 2 Set_EMS_XMS_Limits,
3 Get_EMS_XMS_Limits, 4 Set_Mapping_Info (init only), 5 Get_Mapping_Info,
6 Xlat_API, 7 Load_Client_Ptr, 8 Allocate_Buffer, 9 Free_Buffer,
0Ah Get_Xlat_Buff_State, 0Bh Set_Xlat_Buff_State, 0Ch Get_VM_Flat_Sel,
0Dh Map_Pages, 0Eh Free_Page_Map_Region, 0Fh LocalGlobalReg,
10h GetPgStatus, 11h SetLocalA20 (init only), 12h ResetBasePages,
13h SetAvailMapPgs (init only), 14h NoUMBInitCalls (init only),
15h Get_EMS_XMS_Avail, 16h Toggle_HMA, 17h Dev_Init, 18h Alloc_UM_Page.

### 2.2 V86MMGR_Get_Version

No input. Output: AH = major, AL = minor, carry clear. Uses EAX and flags
[DDK95: V86MMGR_Get_Version]. The Windows 98 value is **not documented**.

### 2.3 The translation buffer

- What it is: an area in V86 memory of a VM, used to pass data between
  protected-mode callers and V86 code (MS-DOS, BIOS) [DDK95:
  V86MMGR_Get_Xlat_Buff_State, V86MMGR_Allocate_Buffer]. The KB
  separately describes a "global API translation buffer" placed in the
  same address in every VM, sized in 4 KiB multiples from the minimum and
  maximum that VxDs request with V86MMGR_Set_Mapping_Info, and claimed
  with V86MMGR_Map_Pages / Free_Page_Map_Region; the per-VM buffer used
  by Allocate_Buffer/Free_Buffer is the "local" one [KB Q92407].
- **V86MMGR_Get_Xlat_Buff_State** [DDK95]: EBX = VM handle. Returns EAX
  = V86 segment of the buffer (high word zero), ECX = number of unused
  bytes, EDX = total size in bytes (at most 10000h). Uses EAX, ECX, EDX,
  flags. "Always call this service to find the segment"; the buffer can
  move, so callers must not cache size or location.
- **V86MMGR_Set_Xlat_Buff_State** [DDK95]: EBX = VM handle ("any VM is
  valid"), EAX = V86 segment of the new buffer (high word must be zero),
  ECX = free bytes in it, EDX = total size (at most 10000h). No return
  value. Intended for code that needs a private buffer: get the state,
  set a new one, make the MS-DOS call, restore the old state.
- **V86MMGR_Allocate_Buffer** [DDK95]: EBX = current VM (which must be in
  protected mode), EBP = its client register structure, ECX = byte count,
  carry set on entry to copy ECX bytes from FS:ESI into the buffer, carry
  clear to only reserve. Returns carry clear on success, ECX = bytes
  actually allocated (may be smaller than asked when copying, because
  the copy must stay inside the FS segment limit), EDI = V86 address of
  the buffer, segment in the high word. Buffers form a stack: "the last
  buffer allocated must be the first buffer freed".
- **V86MMGR_Free_Buffer** [DDK95]: same registers; ECX = the count that
  Allocate_Buffer returned; carry set on entry to copy the buffer back to
  FS:ESI before freeing. No return value.
- **V86MMGR_Load_Client_Ptr** [DDK95]: EBX = current VM (in protected
  mode), EBP = client registers, AH/AL = identifiers of the client
  segment and offset register (offsets of those fields in the client
  register structure). Returns FS:ESI = that client far pointer; for a
  16-bit client the high word of ESI is cleared, for 32-bit or VxD
  execution mode it is not.
- **V86MMGR_Get_VM_Flat_Sel** [DDK95]: EBX = VM handle; returns EAX = a
  writable selector whose base is the start of the VM's V86 address
  space and whose limit is 11000h bytes (so the HMA is included). The
  selector is in the VM's LDT and only valid while that VM runs.
- **V86MMGR_Xlat_API**: a script interpreter whose script bytes are the
  `Xlat_*` codes in [v86mmgr.inc] (Exec_Int 0, Fixed_Len 1, Var_Len 2,
  Calc_Len 3, ASCIIZ 4, Jmp_To_Proc 5, Return_Ptr 6, Return_Seg 7,
  ASCIIZ_InOut 8). Its exact register interface is **not documented** in
  the sources consulted for this file.
- RBIL lists a V86MMGR callout, INT 2Fh AX=1607h BX=0006h CX=0, by which
  V86MMGR asks DOS-side software about the local A20 state [RBIL
  INT 2F/AX=1607h/BX=0006h].

---

## 3. VMM semaphores

### 3.1 Services and constants

- Create_Semaphore, Destroy_Semaphore, Wait_Semaphore, Signal_Semaphore
  are VMM services in the early part of the table; Signal_Semaphore_No_
  Switch is a later one [vmm.h]. (Our kernel's service name table already
  carries the Windows 98 numbering.)
- The handle type is a DWORD (`VMM_SEMAPHORE` [vmm.h]).
- Wait flags [vmm.h, "flags for Begin_Critical_Section, Enter_Mutex and
  Wait_Semaphore"]: `BLOCK_SVC_INTS` 1, `BLOCK_SVC_IF_INTS_LOCKED` 2,
  `BLOCK_ENABLE_INTS` 4, `BLOCK_POLL` 8, `BLOCK_THREAD_IDLE` 10h,
  `BLOCK_FORCE_SVC_INTS` 20h.

### 3.2 Create_Semaphore

ECX = initial token count. Returns carry clear and EAX = handle, or carry
set if the semaphore could not be created (memory). Uses EAX and flags
[DDK31: Create_Semaphore]. The header's C wrapper turns carry-set into a
handle of 0 [vmm.h, Create_Semaphore wrapper], so callers written in C
test for 0: a failing Create must leave carry set (EAX content then does
not matter to C callers).

### 3.3 Destroy_Semaphore

EAX = handle. No return value [DDK31: Destroy_Semaphore]. Behaviour when
threads are still waiting, or for an invalid handle: **not documented**.

### 3.4 Wait_Semaphore

- EAX = handle, ECX = flags. No return value [DDK31, DDK95:
  Wait_Semaphore].
- Semantics: if the token count is greater than zero the service
  decrements it and returns at once; otherwise the caller blocks until
  another VM or thread signals the semaphore [DDK95: Wait_Semaphore].
  The Windows 3.1 text describes the same thing with a separate "unblock
  count": a wait returns at once if the unblock count is nonzero
  (consuming one) or the token count is positive (consuming one), and
  blocks otherwise [DDK31: Wait_Semaphore].
- Flags [DDK95: Wait_Semaphore]:
  - `BLOCK_SVC_INTS`: while blocked, events and simulated interrupts for
    the blocked VM are still serviced; events only when the critical
    section is free or owned by the blocked thread, unless
    `BLOCK_FORCE_SVC_INTS` is also set.
  - `BLOCK_SVC_IF_INTS_LOCKED`: service them even if the VM has
    `VMStat_V86IntsLocked` set.
  - `BLOCK_ENABLE_INTS`: force interrupts on in the VM while serviced;
    only meaningful with one of the two flags above.
  - `BLOCK_FORCE_SVC_INTS`: service events and simulated interrupts even
    when the critical section is not available, taking and holding it
    meanwhile; can deadlock if VMM or real-mode DOS resources are held:
    "If in doubt, do not use this flag."
  - `BLOCK_POLL`: do not switch away from the blocked VM unless a
    higher-priority VM must run.
  - `BLOCK_THREAD_IDLE`: the thread counts as idle while waiting.
- Observed on SE: called with interrupts disabled and flags 5, the
  service returned with IF set ([VOTEST](../BENCH.md#g10b-caller-state-and-page-faults)).
- Observed on SE ([VRTEST](../BENCH.md#g10c-posts-during-a-wait-and-unrelated-interrupts)):
  a wait that finds a token takes it even when a caller of higher
  priority is already blocked. Interrupts and events that are pending on
  entry are served inside the service. If one of them signals, the
  highest-priority caller gets the token, counting the one that is just
  entering, which wins a tie. Nested waits in event callbacks return
  innermost first whatever the order of the signals.
- Observed on SE ([VTTEST](../BENCH.md#g10d-disk-waits-shared-owners-and-missing-completions)):
  a process whose call is blocked has its exit code at once, but its
  handle is signalled only after the call returned, also after its own
  ExitProcess and after more than 31 seconds. Waiting calls of several
  processes share one queue. A close by one process does not unload the
  driver while another has it open.
- Error reporting: none documented.

### 3.5 Signal_Semaphore

EAX = handle. No return value. Releases one blocked thread if any; the
highest-priority waiter goes first regardless of waiting time; if it has
higher priority than the caller and the VMM is not re-entered, the
switch happens immediately. Returns with interrupts enabled [DDK95:
Signal_Semaphore]. In the Windows 3.1 wording: increment the token
count; if the new count is zero or less, increment the unblock count and
schedule a wake-up for a blocked VM; otherwise return [DDK31:
Signal_Semaphore].

### 3.6 Signal_Semaphore_No_Switch

EAX = handle. No return value. Like Signal_Semaphore (one waiter
released, highest priority first) but it "never causes an immediate
context switch": released threads run the next time events are serviced.
It preserves the interrupt flag: if interrupts were disabled on entry
they are still disabled on return [DDK95: Signal_Semaphore_No_Switch].
This is the variant that may be called where interrupts must stay off
(IOS even exports its own wrapper, `IOS_Signal_Semaphore_No_Switch`
[ios.h]).

### 3.7 Invariant implied by the above

Taken together, the count behaves as a classical counting semaphore:
the number of successful returns from Wait never exceeds the initial
count plus the number of Signals, and a Signal with no waiter is not lost
(it lets a later Wait pass) [DDK31: Wait_Semaphore, Signal_Semaphore].

---

## 4. _GetPhysPageInfo and the temporary V86 data area

### 4.1 _GetPhysPageInfo

- C calling convention: arguments first physical page number, number of
  pages, flags (must be 0) [DDK95: _GetPhysPageInfo].
- Returns in EAX: `PHYSINFO_NONE` 0 (none of the pages exist),
  `PHYSINFO_SOME` 1, `PHYSINFO_ALL` 2 [DDK95: _GetPhysPageInfo, vmm.h].
- "Exist" means the pages "exist and are recognized by the memory
  manager" [DDK95: About Free Physical Page Management]; the purpose is to
  let a VxD avoid handing the memory manager pages it already controls.
- Uses EAX, ECX, EDX, flags. Available after initialisation too; being
  pageable, a call after initialisation may block [DDK95:
  _GetPhysPageInfo].
- Whether ROM, adapter space (A0000h-FFFFFh) or memory-mapped device
  space count as existing: **not documented**.

### 4.2 _Allocate_Temp_V86_Data_Area

- C call with two arguments: number of bytes, flags. The DDK says flags
  must be 0 [DDK95: _Allocate_Temp_V86_Data_Area]; the Windows 95 header
  defines one flag, `TVDANeedTilInitComplete` = 1 [vmm.h], whose
  behaviour is **not documented** (its name suggests "the block is needed
  until Init_Complete").
- Returns EAX = ring-0 linear address of the block, or 0 on failure. Uses
  EAX, ECX, EDX, flags.
- The block is for the exclusive use of the caller, paragraph aligned,
  zero filled, and meant as a buffer for DOS or BIOS calls made with
  Simulate_Int inside a nested execution block. Only one temporary block
  can exist at a time: a second request while one is allocated fails. It
  should be freed as soon as possible [DDK95:
  _Allocate_Temp_V86_Data_Area].
- Being "V86 data", the block lies inside the V86 address space, so its
  linear address divided by 16 is a usable real-mode segment; this is
  implied by its stated purpose, not stated in words.
- Available only during system initialisation [DDK95:
  _Allocate_Temp_V86_Data_Area]; not available to dynamic VxDs [DDK95:
  Limitations of Dynamically Loadable VxDs]. The exact first and last
  control message during which it may be called is **not documented**.

### 4.3 _Free_Temp_V86_Data_Area

No arguments. Returns EAX nonzero if the block was freed, 0 on error
(for example, nothing allocated). Uses EAX, ECX, EDX, flags. Only during
initialisation. After the call the old address is invalid [DDK95:
_Free_Temp_V86_Data_Area].

### 4.4 Interaction with _Allocate_Global_V86_Data_Area

_Allocate_Global_V86_Data_Area "cannot be called while a temporary
block ... is still allocated" [DDK95: _Allocate_Global_V86_Data_Area,
_Free_Temp_V86_Data_Area]. This suggests the temporary block is taken
from the same place global V86 data is carved from (the free area at the
top of the V86 low memory), but that is **not documented** explicitly.

### 4.5 _Allocate_Global_V86_Data_Area

Sources: [DDK31: _Allocate_Global_V86_Data_Area], [DDK95:
_Add_Global_V86_Data_Area, Structure of the DOS Arena], the flag values
of `vmm.h` (Windows 98 DDK).

- C call with two arguments: number of bytes, flags. Returns EAX = the
  ring-0 linear address of the block (below 1 MiB), or 0 on error; the
  DDK tells callers to treat an error as fatal. Only during system
  initialisation, not for dynamic VxDs (section 3). The bytes "should"
  be a multiple of 4096 (a recommendation; NDIS2SUP asks 4096, VRTWD.386
  1024 and 4096).
- The block is in the V86 global area: the same physical memory in
  every VM (linear = physical there), for data that a VxD shares with
  V86 code. Most of these blocks are taken during Device_Init. Taking
  one moves the first V86 page up, so each VM has less conventional
  memory [DDK95: Structure of the DOS Arena; GVDAInquire below].
- Flags [vmm.h]:

| Flag | Value | Meaning |
|---|---|---|
| `GVDAWordAlign` | 001h | word aligned; the four alignment flags exclude each other |
| `GVDADWordAlign` | 002h | dword aligned |
| `GVDAParaAlign` | 004h | paragraph aligned |
| `GVDAPageAlign` | 008h | page aligned; the only one that allows `GVDAReclaim` |
| `GVDAInstance` | 100h | instance data: each VM its own copy, through `_AddInstanceItem` done by the service; excludes `GVDAReclaim` |
| `GVDAZeroInit` | 200h | zero filled; without it the contents are undefined |
| `GVDAReclaim` | 400h | unmap the block's physical pages, map the null page there, free the pages |
| `GVDAInquire` | 800h | take nothing: return the size of the largest block with that alignment that does not move the first V86 page (0 if every block would); the byte count is ignored |
| `GVDAHighSysCritOK` | 1000h | the block may come from high DOS memory (UMBs), only during Sys_Critical_Init |
| `GVDAOptInstance` | 2000h | not described |
| `GVDAForceLow` | 4000h | not described (by its name: never from high memory) |

- Not while a temporary V86 data block is allocated (section 4.4).
- `_Add_Global_V86_Data_Area` (VMM, Windows 3.1 and later) adds a region
  below 1 MiB, outside the VM's V86 pages, to the regions this service
  takes blocks from; it is meant for Sys_Critical_Init.

---

## 5. What IOS and VCACHE expect, as far as public sources say

### 5.1 Identities

- IOS: device id 10h (`IOS_Device_ID`, the same as `BLOCKDEV_DEVICE_ID`
  [ios.h, vmm.h]). Its version constants are 3.0Ah [ios.h].
- VCACHE: the published header gives device id **48Bh**
  (`VCache_Device_ID` [vcache.h]); RBIL agrees [RBIL INT 20 Vx=048Bh].
  In vmm.h id 48h belongs to `PERF_DEVICE_ID`. (The request that led to
  this file said "48h"; the published id is 48Bh.)

### 5.2 IOS: documented dependencies

- IOS is a required system VxD that loads and initialises protected-mode
  block drivers and routes their I/O [DDK95: About Input and Output
  Supervisor, Win95-blockio]. It is initialised before its clients
  (APIX, *INT13) [Win95-blockio].
- It loads drivers through the VxD loader ("VXDLDR_LoadDriver" in the
  page, evidently VXDLDR_LoadDevice) and reads the driver's DRP from the
  returned DDB's `DDB_Reference_Data` [DDK95: Device Driver Loading]. So
  **IOS needs VXDLDR** with a working LoadDevice that returns the real
  DDB.
- Drivers live in `SYSTEM\IOSUBSYS`: `.PDR` port drivers, `.MPD` SCSI
  miniports, `.VXD` value-added drivers. When IOS loads a port driver it
  loads and initialises it, then loads every `.VXD` in that directory not
  yet loaded and sends Sys_Dynamic_Device_Init to each new one (and
  AEP_CONFIG_DCB to ones already loaded) [DDK95: Device Driver Loading].
  IOS sends the Sys_Dynamic_Device_Init itself; this matches the
  "flags = 0" path of LoadDevice (section 1.3), although the page does
  not name the flag.
- A port driver registers during Sys_Dynamic_Device_Init by calling
  IOS_Register with its DRP and checks `DRP_reg_result` [DDK95: Driver
  Initialization and Registration]. A port driver that finds no hardware
  is unloaded [DDK95: Device Driver Loading].
- Port and miniport loading is triggered by Configuration Manager after
  detection [DDK95: Device Driver Loading]; IOS is one of the
  configuration manager's device loaders (`*IOS` appears as the loader in
  the registry for SCSI miniports [Win95-static]).
- IOS takes over real-mode block drivers only when it knows it is safe:
  the safe driver list `IOS.INI` names DOS drivers and TSRs that may be
  replaced, with qualifiers do_not_care, must_chain, must_not_chain,
  non_disk, monolithic, and a `[CDUnsafe]` section. With must_chain, I/O
  goes through the real-mode mapper to the end of the INT 13h chain; with
  must_not_chain the mapper is not used [RK95-devices]. IOS "issues
  INT 25 calls to all logical volumes" to see whether each is served by
  INT 13h, ASPI or CAM, and writes `IOS.LOG` when it cannot use a
  protected-mode driver [RK95-devices]. So **IOS expects DOS to be
  callable** (nested V86 execution of INT 25h and INT 13h) during its
  initialisation.
- The real-mode mapper is part of IOS and forwards protected-mode
  requests to DOS drivers that have no protected-mode replacement; all
  such I/O is serialised [Win95-blockio].
- IOS uses VMM semaphores (it exports `IOS_Signal_Semaphore_No_Switch`
  [ios.h]); what it waits on, and with which flags: **not documented**.
- What IOS reads from IO.SYS or the DOS kernel (lists of drivers, INT 13h
  hook points): **not documented** in Microsoft sources. RBIL has only
  partial, unverified entries:
  - INT 2Fh AX=1690h, "MS-DOS 7 kernel - GET/SET ???": ES:BX in, ES:BX
    out points to data whose first dword "appears to list the installed
    drivers" and whose second dword stores the value passed in [RBIL
    #02722]. Who calls it is not stated.
  - INT 2Fh AX=1612h: returns ES:BX to DOS 7 kernel data, "called by
    VTD.VXD"; one item vectors through an INT 13h hook in the IO.SYS
    segment [RBIL #02641].
  - INT 2Fh AH=13h, "set disk interrupt handler": IO.SYS keeps its own
    INT 13h pointer that DOS block drivers call [RBIL INT 2F/AH=13h].
  - INT 2Fh AX=1684h BX=0010h, IOS API entry point: functions 0-3 with
    only partly known meaning, all returning AX = 0 and carry clear on
    success, AX = FFFFh and carry set on error [RBIL #02654].
  - INT 2Fh AX=1607h BX=0010h: the Windows 3.1 BLOCKDEV callout for
    FastDisk compatibility tests (CX = 1, 2, 3) [RBIL INT 2F/AX=1607h/
    BX=0010h].
  Anything beyond these entries is **not documented**.
- Registry: IOS and port drivers find their configuration through the
  registry and Configuration Manager [DDK95: Device Driver Loading,
  RK95-devices]; registry access exists in protected mode for VxDs
  [DDK95: New Services in the VMM32 Real Mode Loader].

### 5.3 VCACHE: documented dependencies

- Services (order from [vcache.h]): VCache_Get_Version (returns EAX =
  version, EBX = options, carry clear), VCache_Register, GetSize,
  CheckAvail, FindBlock, FreeBlock, MakeMRU, Hold, Unhold, Enum,
  TestHandle, VerifySums, RecalcSums, TestHold, GetStats, Deregister,
  AdjustMinimum, SwapBuffers, RelinquishPage, UseThisPage, and the
  lookup-cache services _VCache_CreateLookupCache, _CloseLookupCache,
  _DeleteLookupCache, _Lookup, _UpdateLookup.
- `VCache_Register` "may only be called during DEVICE_INIT" [vcache.h]:
  file systems register with VCACHE in Device_Init, so VCACHE must be a
  static VxD that has itself initialised before them.
- VCACHE trades pages with the memory manager: VCache_RelinquishPage and
  VCache_UseThisPage are "services to be used by the memory manager
  only" [vcache.h]. So the Windows VMM calls into VCACHE to take pages
  back and to give it pages; a VMM that never calls them is merely not
  using that path (VCACHE is documented to keep working with what it has;
  how it gets its initial pages is **not documented**).
- Cache buffers are one page each (`VCACHE_BUFSIZE` 4096 [vcache.h]).
- At start VCACHE sets its maximum cache size from the installed RAM and
  reserves linear address space for that maximum in the system arena
  (C0000000h-FFFFFFFFh), internally limited to 800 MB; `MaxFileCache=`
  in the `[vcache]` section of SYSTEM.INI, in KiB, limits it [KB
  Q253912]. So VCACHE expects the VMM to report the amount of RAM and to
  allow large reservations of system address space.
- The lookup cache keeps data in locked memory and saves it to the
  registry in the background [vcache.h, DDK95: Lookup Cache Services]:
  VCACHE expects registry services.
- What VCACHE expects from DOS: **not documented**.

---

## 6. Notes for our kernel (sections 1 to 5)

The kernel runs VxD code in ring 0 on one CPU with no preemptive kernel
threads: a VxD service runs to completion, and only hardware interrupts,
VMM events and the scheduler's switch between VMs interleave with it.
The items below describe behaviour; they do not prescribe code.

### 6.1 VXDLDR

1. Provide device 27h as a built-in device with the eighteen services of
   1.1. The register-call services return with carry as described; the
   PELDR services may stay unimplemented (logged, returning 0 or
   `PELDR_ERR_*` failure values from [vxdldr.h]) until a driver needs
   them (our choice).
2. Get_Version: return a fixed version in AX, carry clear. 4.0 is a
   reasonable value (our choice; the real value is not documented).
3. LoadDevice:
   - Resolve the file name (our choice, since the order is not
     documented): a name with a drive or a backslash is used as given;
     a bare name is tried in the current directory of the system VM,
     then in the Windows SYSTEM directory, then SYSTEM\VMM32, then
     SYSTEM\IOSUBSYS. A file that cannot be opened gives error 3, a read
     failure error 4, an image that is not a dynamic LE VxD error 6, no
     memory error 1.
   - If a device loaded through VXDLDR with the same module name is
     already loaded, do not load it again: increment its load count and
     return its DDB and handle with carry clear, sending no second
     initialisation message (our choice, following "loaded into memory
     only once" and the reference-count comment).
   - If the new image's DDB names a device id other than the undefined
     id that is already taken by another device (static, built-in or
     dynamic), fail with error 5 (our choice).
   - Otherwise load and relocate the image, create its DeviceInfo
     (load count 1, the DDB, the id, the module name from the LE header,
     the object list), link it at the head or tail of the list, make its
     services reachable for INT 20h dynalinks, and:
     - with `VXDLDR_INIT_DEVICE`: send Sys_Dynamic_Device_Init; on carry
       set, remove the device again and return error 7; on success
       return carry clear, EAX = DDB, EDX = DeviceInfo;
     - with flags 0: send nothing; return EAX = DDB, EDX = DeviceInfo
       and mark the device "initialisation pending" until
       DevInitSucceeded or DevInitFailed.
   - Never send Sys_Critical_Init, Device_Init or Init_Complete to a
     device loaded this way.
4. DevInitSucceeded: clear the pending mark, carry clear. DevInitFailed:
   remove the device (no Sys_Dynamic_Device_Exit, since it never
   initialised; our choice), carry clear. An unknown handle: carry set,
   EAX = 8.
5. UnloadDevice / UnloadMe: find the device by id, or by module name
   when BX is FFFFh or 0. Not found: error 8. If its load count is above
   one, decrement it and return success (our choice). Otherwise send
   Sys_Dynamic_Device_Exit; carry set means refused (error 7, device
   stays). Then unlink and free it. A dynamic device whose DDB declares a
   service table cannot be unloaded: error 9 (our choice of check). For
   UnloadMe the actual freeing must wait until the calling code has
   returned (for example, from an event); our choice.
6. GetDeviceList: EAX = first DeviceInfo or 0. Keep the DeviceInfo
   records in the packed layout of [vxdldr.inc] (our choice: assembler
   callers, which IOS-style drivers are, see that layout; the choice
   should be revisited if a C driver is seen reading the list).
7. Run VXDLDR_Notify through the normal Hook_Device_Service mechanism:
   the loader calls its own service 15 (so hooks see it) with
   EAX = `VXDLDR_NOTIFY_OBJECTLOAD` after each object is loaded and
   `VXDLDR_NOTIFY_OBJECTUNLOAD` before each object is freed, with the
   registers of 1.8 (our choice of timing).
8. The V86/PM API (INT 2Fh AX=1684h BX=27h) maps functions 0, 1, 2 to the
   same operations; unknown function: carry set, AX = 0Bh.

### 6.2 V86MMGR

1. Provide device 6 as a built-in device. Get_Version: AH = 4, AL = 0,
   carry clear (our choice).
2. Keep, per VM, one translation buffer in that VM's V86 memory below
   1 MiB (a few KiB are enough; at most 64 KiB), with a "free bytes"
   counter. Get_Xlat_Buff_State reports segment, free bytes and size;
   Set_Xlat_Buff_State replaces the three values for that VM without
   checking them.
3. Allocate_Buffer/Free_Buffer use the buffer as a stack from its start,
   copying to and from FS:ESI when carry is set on entry, and report the
   V86 address in EDI as segment:offset. Requests that do not fit fail
   with carry set.
4. Load_Client_Ptr and Get_VM_Flat_Sel only need to be implemented when
   a driver links to them; the kernel logs unimplemented services by name
   already.

### 6.3 Semaphores

1. A semaphore is a small object holding a signed token count (and, if
   the kernel ever gets kernel threads, a list of waiters). Create fails
   with carry set only when memory runs out. Destroy frees it; destroying
   an unknown handle is ignored (our choice).
2. Signal and Signal_No_Switch increment the count. Signal_No_Switch
   leaves the interrupt flag as it was; Signal may return with interrupts
   enabled. Neither ever switches away from the caller in our kernel.
3. Wait with a positive count decrements it and returns at once. This is
   the only case most drivers hit during initialisation (a semaphore
   created with count 1 used as a lock, or a completion semaphore that
   has already been signalled).
4. Wait with a count of zero or less cannot suspend a ring-0 thread in a
   single-threaded VMM. It must still not return before a Signal has
   arrived, because a completion that has not happened would then be
   treated as done. The behaviour is therefore:
   - the waiter polls: it enables interrupts if `BLOCK_ENABLE_INTS` is
     given or the caller had them enabled, and repeatedly lets pending
     hardware interrupts run and processes pending global events and
     the events of the current VM (and, with `BLOCK_SVC_INTS`, simulated
     interrupts into the current VM), until the count has been raised by
     a Signal from an interrupt handler or event; it then consumes one
     token and returns with the caller's interrupt state restored;
   - if nothing that could signal is pending or possible (no interrupt
     source armed, no event queued) the wait is a deadlock: log the
     semaphore handle and the caller's return address, and stop the
     system with a clear message rather than return (our choice);
   - a wait with interrupts disabled and none of the BLOCK_SVC flags can
     only be satisfied by a Signal already made; otherwise it is the
     same deadlock.
5. Error reporting: none to the caller (no service returns an error
   except Create).

### 6.4 _GetPhysPageInfo, temporary V86 data area

1. _GetPhysPageInfo: count, over the range, the pages that are RAM known
   to the kernel's frame allocator (in use or free); return 2 if all are,
   0 if none, 1 otherwise. ROM, adapter and device ranges count as
   "not existing" (our choice). Nonzero flags: treat as 0.
2. _Allocate_Temp_V86_Data_Area: allowed from Sys_Critical_Init until
   Init_Complete has been delivered to all devices (our choice of
   window), only by static VxDs. Take a paragraph-aligned zeroed block in
   the system VM's V86 memory (below 1 MiB, reachable as segment:0) of
   the requested size; return its linear address, which in our kernel
   must be the address at which the system VM's V86 memory is visible to
   ring-0 code while that VM is current. Refuse (return 0) when a block
   is already allocated, when no space is left, or outside the allowed
   window. Accept the flag value 1 as if it were 0.
3. _Free_Temp_V86_Data_Area: release the block and return 1; return 0
   when none is allocated.
4. _Allocate_Global_V86_Data_Area must fail while a temporary block is
   allocated.
5. _Allocate_Global_V86_Data_Area: blocks come from the last part of the
   loader's resident area (16 KiB, `loader/w98rw.asm` `v86_pool`), so
   they lie below the VMs' private memory and are global (`vm.c`). When
   initialisation ends (`vmm_gv86_close`, before VM 1 runs) the kernel
   writes the length used back to the loader's boot information and the
   loader stays resident with only that much: like Windows 98, a block
   costs conventional memory, and an unused pool costs none. Later
   requests fail, also from the kernel, which takes its own blocks (the
   MSCDEX device header, the VBE protected-mode table) before the end.
   Alignment as the flags ask, a paragraph when none is given (our
   choice); `GVDAInquire` returns what is left at that alignment;
   `GVDAInstance` adds the block to the instance data VM 1 swaps (all
   VMs are made later from VM 1); `GVDAReclaim` leaves the pages mapped,
   and `GVDAHighSysCritOK` and `GVDAForceLow` change nothing, as all
   blocks are low memory. Checked by TESTVXD (VXDTEST 15).

### 6.5 Hosting IOS and VCACHE

These are consequences of section 5, stated as requirements on our
kernel if IOS.VXD and VCACHE.VXD are ever to be loaded:

1. VXDLDR (6.1) with the flags-0 path, real DDBs and correct
   Sys_Dynamic_Device_Init delivery, and file lookup that finds
   `SYSTEM\IOSUBSYS\*.PDR`, `*.MPD`, `*.VXD`.
2. Configuration Manager able to name `*IOS` as a device loader and to
   request port-driver loads (section 11 describes our CONFIGMG).
3. Nested V86 execution of INT 13h and INT 25h in the system VM during
   initialisation (already present: Begin/End_Nest_Exec, Exec_Int).
4. Semaphores per 6.3, including Signal_Semaphore_No_Switch at interrupt
   time.
5. Registry read access for VxDs.
6. For VCACHE: a static load before the file systems, Device_Init
   delivered in init order, and the ability to reserve large ranges of
   system linear address space.
7. Unknown INT 2Fh functions from the IOS/VCACHE side (AX=1690h, 1612h,
   etc.) are DOS functions: they go to DOS in V86 mode like any other
   INT 2Fh. The kernel must not invent answers for them.

---

## 7. I/O port trapping: local and global

### 7.1 What the sources say

- Install_IO_Handler: ESI = callback, EDX = port. Installs the callback
  and enables trapping of that port; carry set if a callback already
  exists for the port or the system limit is reached. "Only one procedure
  may be installed for a given port." Since Windows 95 it may be called
  after initialisation. The callback gets EBX = current VM, ECX = I/O
  type, EDX = port, EBP = client registers, EAX = output data (input:
  callback returns data in EAX) [DDK95: Install_IO_Handler].
- Mechanism: the VMM sets the port's bit in the I/O permission map so
  that an access by a VM faults into the VMM, which calls the callback
  [DDK95: About I/O Trapping]. Ports nobody trapped are free: "The IOPM is
  clear when the VMM is initialized", so any port is accessible unless a
  VxD traps it [KB Q100947].
- Per-VM state: there is one TSS; "When a VM switch occurs, the TSS IOPM
  is updated to reflect the local IOPM of the incoming VM" [KB Q100947].
  Each VM therefore has its own trapping state per port.
- Enable_Global_Trapping / Disable_Global_Trapping (EDX = port): turn
  trapping on/off for the port **in every VM**; "the system applies the
  current global trapping state to each new virtual machine as it's
  created"; global trapping is on by default for a port that has a
  handler [DDK95: Enable_Global_Trapping, Disable_Global_Trapping].
- Enable_Local_Trapping / Disable_Local_Trapping (EBX = VM, EDX = port):
  turn trapping on/off for that VM only [DDK95: Enable_Local_Trapping,
  Disable_Local_Trapping].
- All four may only be used for a port whose handler was installed (with
  Install_IO_Handler or Install_Mult_IO_Handlers), and a VxD must not
  change the trapping state of a port another VxD owns. None returns a
  value. [DDK95, same pages.]
- Whether the calls nest (counts) or are plain on/off switches, and
  whether a later global call overrides earlier local calls for VMs that
  already exist: **not documented**. (The plain reading of "in every
  virtual machine" is that a global call sets the state of every
  existing VM.)
- Behaviour for a port without a handler: **not documented** beyond
  "must not be used".

### 7.2 Notes for our kernel

1. Keep one trapping bit per (VM, port) for every port that has a
   handler; the hardware IOPM of the running VM is built from that VM's
   bits on every switch to it (or kept per VM and swapped).
2. Install_IO_Handler sets the bit in every existing VM and records that
   new VMs start with it set.
3. Global enable/disable set or clear the bit in all existing VMs and
   change the default for VMs created later. Local enable/disable change
   only the given VM. All are plain switches, not counters (our choice).
4. A change to the running VM's bit must take effect immediately (update
   the live IOPM), not only at the next VM switch.
5. A call for a port without a handler is ignored and logged (our
   choice), so a driver bug cannot untrap a port the kernel itself
   virtualises.
6. A port that is not trapped in a VM is accessed directly by that VM,
   with no callback.

---

## 8. VPICD: IRQs that no VxD has virtualised

### 8.1 What the sources say

- VPICD installs a default handler for every IRQ at initialisation;
  default handling stops for an IRQ as soon as some VxD virtualises it,
  and that VxD then decides where interrupts go [DDK95: Default Interrupt
  Handling].
- **Global IRQ**: one that is unmasked when Windows starts. A global
  interrupt "will always be reflected into the currently executing
  virtual machine", and any VM may mask or unmask it [DDK95: Default
  Interrupt Handling]. The reason: a DOS driver or TSR loaded before
  Windows exists in every VM's address space, so whichever VM runs can
  handle it [KB Q68250].
- **Owned IRQ**: one that is masked when Windows starts becomes owned by
  the VM that unmasks it; all its interrupts then go to that VM. If a
  second VM tries to unmask an owned IRQ, that VM is terminated (Windows
  may suggest restarting) [DDK95: Default Interrupt Handling]. When a
  handler installed in one VM after Windows started must run while
  another VM is executing, Windows switches to the owning VM to deliver
  it [KB Q68250].
- `VPICD_Force_Default_Owner` (EAX = IRQ, EBX = VM or 0) lets a VxD set
  the owner of a non-virtualised IRQ, or make it global with VM = 0.
  High-word flags: `VPICD_FDO_NO_CONTENTION` 10000h (do not report
  contention to the user), `VPICD_FDO_FAVOR_FOCUS` 20000h (deliver to the
  focus VM rather than the current VM when the critical section is not
  owned). Carry set if the IRQ is virtualised or invalid [DDK95:
  VPICD_Force_Default_Owner, vpicd.h].
- When ownership of an owned IRQ ends (when the owner masks it again,
  when the owner VM is destroyed): **not documented**.
- What happens to an owned IRQ's interrupt that arrives while the owner
  VM has the IRQ masked or interrupts disabled: **not documented**
  beyond the general rule of 9.1 that a request waits until the VM can
  take it.

### 8.2 Notes for our kernel

1. At start, record which IRQs were unmasked in the real PIC: those are
   global; the rest are unowned.
2. A global IRQ is delivered to the VM that is running when it arrives
   (or to VM 1, the system VM, if the CPU was in the kernel; our choice).
3. When a VM that is not the owner unmasks an unowned IRQ at its virtual
   PIC, that VM becomes the owner, and the IRQ is physically unmasked.
   Interrupts of an owned IRQ go to the owner, even when another VM is
   running (the owner gets the request set and is scheduled soon).
4. A second VM unmasking an owned IRQ is contention. Windows terminates
   that VM; terminating a DOS box is harsh in our setting, so our choice
   is to refuse the unmask for the second VM (its virtual mask bit stays
   set) and log it.
5. Ownership ends (our choice, because not documented) when the owner VM
   is destroyed, and when the owner masks the IRQ again at its virtual
   PIC and has no request pending for it. The IRQ then returns to the
   unowned state and is physically masked.
6. A DOS program in a DOS box that hooks the vector itself and unmasks
   the IRQ (a game driving a Sound Blaster) is exactly case 3: the DOS
   box becomes the owner and receives every interrupt of that IRQ, which
   is what the program expects.
7. While the owner runs with interrupts enabled, an interrupt goes
   straight in and the program's handler ends it at the real PIC, as
   without Windows. Not while the owner is in the handler of a more
   urgent virtual line (its virtual timer tick, which a program can run
   with interrupts enabled): a real 8259 would hold the IRQ back until
   the tick's EOI, and a non-specific EOI from the IRQ's handler would
   be taken as the end of the tick and never reach the real PIC (Mortal
   Kombat 2's Sound Blaster stopped that way). Then the interrupt goes
   the way it does while another VM runs: masked, ended at the PIC and
   requested in the owner, which gets it after the tick's EOI.
8. Once a VxD virtualises the IRQ, none of this applies to it.
9. The system VM's protected-mode code (16-bit drivers, Win32 programs)
   runs with IOPL 3 here, so its `OUT 21h`/`OUT 0A1h` are not trapped
   and change the real PIC (Windows traps them as the system VM's
   virtual mask). A 16-bit sound driver unmasks its IRQ that way, and its
   VxD masks and unmasks around register access according to the system
   VM's mask and the VxD's Mask_Change_Proc (ES1688). For a virtualised
   IRQ the kernel therefore compares the real PIC with the state VPICD
   set, on every timer tick, every interrupt and before VPICD answers a
   VxD: unmasked at the PIC means the system VM unmasked it; masked
   while VPICD had it unmasked means the system VM masked it (while
   VPICD masks the line itself a masked bit says nothing). The system
   VM's virtual mask follows, the VxD's Mask_Change_Proc is called, and
   the real PIC is set back to VPICD's state. DIOCTEST code 9.
   A VxD may also open the line itself (`VPICD_Physically_Unmask`) and
   then ask for the interrupt in the system VM (`VPICD_Set_Int_Request`)
   while that VM's virtual mask bit is still set. The 16-bit driver never
   touches the PIC then, so nothing would clear the bit and the interrupt
   would wait for ever (ESS Solo-1, `ESSOLO.DRV`). When the system VM has
   hooked the vector the kernel clears the bit and calls
   Mask_Change_Proc (our choice). DIOCTEST code 9 step 5.
10. A Win16 driver's interrupt handler (INT 31h 0205h from 16-bit code,
   ES1688.DRV for IRQ 7) is 16-bit: in Windows 98 the system VM's client
   is 16-bit, so the handler gets a 16-bit frame on a 16-bit stack and
   returns with a 16-bit IRET. Our system client is 32-bit (Win32
   threads), so when such a handler (its code selector is 16-bit) takes
   an interrupt that stopped 32-bit code, the host runs it on a 16-bit
   stack of its own with a frame that returns to a 16-bit host stub,
   which restores the interrupted state. The same holds for an interrupt
   that stops V86 code, DOS or the BIOS working for the client: in
   Windows the VM's protected-mode handler gets it whatever mode the VM
   is in. Without that `MSSBLST.DRV` missed the end of a DMA block that
   fell into a DOS call and never gave its buffers back. Interrupting 16-bit code on a
   16-bit stack, it gets its 16-bit frame there. The handler sends its
   EOI to the real PIC (IOPL 3), which VPICD never sees, so the return
   from the handler counts as the system VM's virtual EOI: a VxD that
   virtualises the IRQ gets its EOI_Proc then. DIOCTEST code 9 steps 3
   and 4. The stack stays allocated from one client to the next, but its
   selector belongs to the client's LDT and is made anew for each;
   `DIOCTEST /I` checks that in a second program.

---

### 8.3 Several VxDs on one IRQ

- `VPICD_Virtualize_IRQ` succeeds a second time for a line when all its
  descriptors have `VPICD_OPT_CAN_SHARE` (2; `READ_HW_IRR` is 1,
  `REF_DATA` 4) [DDK95: VPICD_IRQ_Descriptor, vpicd.h]. Each VxD has a
  handle of its own.
- An interrupt goes to the `Hw_Int_Proc`s in the order they came until
  one clears CF; CF says "not mine" [DDK95: Hw_Int_Proc]. When nobody
  wants it the line is opened again.
- `VPICD_Force_Default_Behavior` takes one VxD away; the others keep the
  line.
- Our choice: the callbacks for the virtual interrupt (`Virt_Int_Proc`,
  `EOI_Proc`, `Mask_Change_Proc`, `IRET_Proc`) are those of the VxD that
  requested it last.

Aureal's Vortex 2 needs it: the sound VxD and the MPU-401's use the one
PCI interrupt.

## 9. The extended BIOS data area in a multi-VM system

### 9.1 What the sources say

- The EBDA's segment is stored in the BIOS data area word at
  0040h:000Eh on PS/2 and newer BIOSes; its first byte is its length in
  KiB. The IBM layout includes the POST error log, the pointing-device
  driver entry point and flags, and saved INT 07h vector; AMI and
  Phoenix layouts differ [RBIL MEM 0040h:000Eh, Tables M0001 ff.].
  The pointing-device (PS/2 mouse) BIOS keeps its state there [RBIL
  same entry].
- The BIOS usually lowers the conventional memory size (BDA 0040h:0013h,
  the INT 12h value) to sit below the EBDA. Memory hidden this way is not
  mapped into VMs by Windows; a VxD is needed to map it into VMs, which
  the DDK's EBIOS sample does with _PhysIntoV86 and
  _Assign_Device_V86_Pages [KB Q83726]. The DDK sample list describes
  EBIOS as "the Extended BIOS virtual device driver, for machines such as
  the PS/2" [DDK95: BASE (samples)]; device id 12h is `EBIOS_DEVICE_ID`
  [vmm.h].
- Instance data: memory that global code uses but that needs a copy per
  VM is marked at initialisation as instance data; each VM gets its own
  copy, which starts as a copy of a snapshot taken at Windows start,
  swapped on VM switches; instanced pages often mix global and instanced
  bytes [KB Q90796].
- Whether Windows maps the EBDA as global (the same physical pages in
  every VM) or as instanced: **not documented**. The KB text implies
  "global" for the EBIOS approach (mapping the physical pages into VMs),
  but does not say so.
- Observed on win98rw: the page holding the EBDA is private to each VM in our kernel, because
  COMMAND.COM was seen keeping per-VM state there; the EBDA bytes are
  carried across VM switches.

### 9.2 Notes for our kernel

1. The EBDA belongs to the BIOS, and the BIOS runs in every VM: the
   pointing-device state, keyboard/mouse callbacks and other BIOS state
   in it must stay consistent with the single physical device. That
   argues for the EBDA bytes being the same in every VM.
2. When the kernel gives each VM a private copy of the page (or pages)
   at the top of conventional memory that contain the EBDA (needed
   because DOS-side software in a VM keeps its own data in the rest of
   that page), then:
   - the bytes that belong to the EBDA (from segment × 16 for "length in
     KiB" × 1024 bytes, from the BDA pointer and the EBDA's first byte)
     must be copied from the outgoing VM's page to the incoming VM's
     page on every VM switch, so that every VM sees the latest BIOS
     state; the rest of the page stays private;
   - the copy must also be made before the kernel itself calls the BIOS
     on behalf of a VM other than the one whose page is mapped;
   - the BDA word 0040h:000Eh must point to the same segment in every
     VM, and the INT 12h memory size must not be raised above the EBDA
     in any VM;
   - a new VM starts with the current EBDA contents.
3. If the EBDA does not share a page with anything that a VM writes,
   the simpler correct choice is to map the same physical pages in every
   VM (global, as with EBIOS).

---

## 10. Virtual PIC delivery order

### 10.1 What a real 8259A does [8259A]

- Each of the eight inputs has a bit in the Interrupt Request Register
  (IRR), the In-Service Register (ISR) and the Interrupt Mask Register
  (IMR). In edge-triggered mode a rising edge sets the IRR bit; repeated
  edges before acknowledgement are not counted (one bit).
- Fully nested mode (the PC default): IR0 has the highest priority, IR7
  the lowest. The PIC raises INT to the CPU only for the highest-priority
  unmasked request whose priority is higher than every bit currently set
  in the ISR. On acknowledge it sets that ISR bit and clears the IRR bit.
- A request of equal or lower priority than an in-service one waits
  until an EOI clears the in-service bit; a higher-priority request can
  interrupt the running handler if the CPU has interrupts enabled.
- A non-specific EOI clears the highest-priority ISR bit; a specific EOI
  clears the named one.
- In the PC/AT cascade the slave sits on master IR2, so the overall order
  is IRQ 0, 1, 8-15, 3-7. The slave's request reaches the CPU only
  through master IR2; both PICs need an EOI for a slave interrupt.
- Special mask mode and rotating priority exist but are not used by the
  standard PC BIOS.
- Consequence: with strict priority a frequently requesting
  high-priority input (the timer) can delay lower inputs, but never
  starves them on real hardware as long as each timer interrupt is
  acknowledged and EOI'd before the next edge arrives, because at most
  one request per line is ever pending.

### 10.2 What VPICD documents

- VPICD_Set_Int_Request (EAX = IRQ handle, EBX = VM) sets a virtual
  request; the interrupt is simulated at once or later. It is not
  simulated immediately if the VM has interrupts disabled, has masked
  the IRQ, has a higher-priority virtual IRQ in service, or is suspended
  or cannot run. The virtual PIC is level triggered: after a virtual EOI
  another interrupt is simulated immediately unless the request was
  cleared with VPICD_Clear_Int_Request; clearing before simulation
  prevents it [DDK31: VPICD_Set_Int_Request].
- VID_Virt_Int_Proc is called when the simulated interrupt starts; from
  then on the request can no longer be cancelled. VID_IRET_Proc marks the
  end; VID_EOI_Proc and VID_Mask_Change_Proc report EOIs and mask
  changes. Callbacks run with interrupts disabled [DDK95: Virtualized IRQ
  Callback Procedures, VID_Virt_Int_Proc].
- How VPICD orders several pending virtual requests of one VM: **not
  documented** beyond "a higher-priority virtual IRQ in service" blocks
  lower ones, i.e. the 8259 nested rule.
- How missed timer ticks are delivered: **not documented** in the VPICD
  pages consulted.

### 10.3 Notes for our kernel

1. Per VM, keep a virtual IRR, ISR and IMR per line, with the PC
   priority order IRQ 0, 1, 8-15, 3-7.
2. A delivery opportunity exists when the VM is about to run with its
   virtual interrupt flag set. At each one, pick the highest-priority
   line that has a request, is not masked, and is higher than every line
   in service; set its ISR bit, clear its IRR bit (edge sources) and
   simulate the interrupt. Only one interrupt is simulated per
   opportunity; the next one waits until the VM runs again with
   interrupts enabled (so a handler that enables interrupts can be
   nested by a higher line, as on hardware).
3. A virtual EOI clears the ISR bit (highest for non-specific) and
   immediately re-evaluates; for a VxD-requested (level) line whose
   request is still set, the next interrupt of that line becomes
   eligible at once, as documented.
4. A line has one request bit, never a counter. Sources that produce
   more events than the VM consumes (timer ticks missed while the VM was
   not running) must not be presented as a burst on one line: the timer
   device may keep a count of owed ticks, but it raises the timer request
   only when the previous tick has been EOI'd and, before raising it
   again, lets the priority logic consider other pending lines (our
   choice). This keeps the timer from starving the keyboard or a
   VxD-requested IRQ, while every owed tick is still delivered.
5. A request for a masked line stays pending (IRR set) and is delivered
   when the VM unmasks it; a request cleared before delivery is dropped.
6. A read of 20h or A0h (OCW3 0Ah/0Bh, kept per VM) shows the VM's virtual
   lines together with the real chip's, so a handler that looks at the ISR
   before its EOI sees its own line (PICTEST check 3). The keyboard line,
   which we raise outside the chip for a VM, is ended by the first
   non-specific or IRQ 1 EOI while it is in service: it is above IRQ 3-15,
   and a nested keyboard handler must not end the sound card's line.

---

## 11. CONFIGMG and Plug and Play for a legacy Sound Blaster

### 11.1 What the sources say

- Registry and INF: a device's INF writes the device loader and driver
  into the device's software key with AddReg lines. With Configuration
  Manager as device loader: `DevLoader` = `*CONFIGMG` and the driver
  value names the VxD; a dynamic VxD is given with extension
  (`MYDEVICE.VXD`), a static one with a leading asterisk and no
  extension (`*MYDEVICE`). "DevLoaders other than Configuration Manager
  may have different .inf driver name format requirements" [KB Q180578,
  KB Q140731]. Those KB articles call the driver value `DeviceDriver`.
- MMDEVLDR (device id 44Ah: `Multimedia_OEM_ID` 440h + 10 [mmdevldr.h])
  is a device loader for multimedia devices ("The main include file for
  the DevLoader" [mmdevldr.h]). Its services: MMDEVLDR_Register_Device_
  Driver (EAX = devnode, EBX = config handler, ECX = reference data),
  SetDevicePresence, Set/Get/Remove/AddEnvironmentString [mmdevldr.h].
  The registry value names that a Windows 98 audio INF writes when it
  names MMDEVLDR as loader: **not documented** in the sources consulted.
- Device loaders: a static VxD declares itself a device loader with
  CONFIGMG_Register_DevLoader; loaders load enumerators and drivers with
  CONFIGMG_Load_DLVxD and read DDBs with CONFIGMG_Get_DDBs [DDK95:
  Device Loader Services and Messages].
- PNP_NEW_DEVNODE (22h): "Configuration manager or a devloader is
  telling a DLVxD that a new devnode has been created. EBX is the handle
  of the new devnode and EDX is the load type". It is a C-style system
  control call: the return value in EAX is a CR_* code, and carry must be
  set whenever that code is not CR_SUCCESS [vmm.h]. Load types
  in `configmg.h` include `DLVXD_LOAD_ENUMERATOR` 0, `DLVXD_LOAD_DEVLOADER` 1,
  `DLVXD_LOAD_DRIVER` 2. Configuration Manager itself sends only
  DEVLOADER; the default device loaders load enumerators and drivers
  with ENUMERATOR and DRIVER [configmg.h, comment before the DLVXD
  constants]. A dynamic VxD is loaded "when there is a DEVLOADER=...
  line in the registry, or when someone calls CM_Load_Device"
  [configmg.h].
- So for `DevLoader=*CONFIGMG`, `DeviceDriver=X.VXD`: CONFIGMG is the
  default loader and X.VXD gets PNP_NEW_DEVNODE with
  `DLVXD_LOAD_DRIVER`. For a separate loader VxD, the loader gets
  `DLVXD_LOAD_DEVLOADER` and then loads the driver itself. Which load
  type MMDEVLDR passes on to the audio driver it loads: **not
  documented**.
- The driver then registers a configuration handler with
  CONFIGMG_Register_Device_Driver (flags `CM_REGISTER_DEVICE_DRIVER_
  STATIC` 0, `_DISABLEABLE` 1, `_REMOVABLE` 2 [configmg.h]) to receive
  CONFIG_* calls [KB Q140731]. The handler is called with (function,
  subfunction, devnode to, devnode about, reference data, flags)
  [configmg.h].
- CONFIG_* function codes [configmg.h]: FILTER 0, START 1, STOP 2,
  TEST 3, REMOVE 4, ENUMERATE 5, SETUP 6, CALLBACK 7, APM 8,
  TEST_FAILED 9, TEST_SUCCEEDED 0Ah, VERIFY_DEVICE 0Bh, PREREMOVE 0Ch,
  SHUTDOWN 0Dh, PREREMOVE2 0Eh, READY 0Fh, PROP_CHANGE 10h, PRIVATE 11h,
  PRESHUTDOWN 12h. CONFIG_START subfunctions: `CONFIG_START_DYNAMIC_
  START` 0, `CONFIG_START_FIRST_START` 1. A handler must return
  CR_DEFAULT for functions it does not handle; at CONFIG_START it should
  look only at the allocated configuration; failing START or STOP is
  "really bad" [configmg.h].
- Order in the normal case: an enumerator creates the devnode; CM loads
  the node's driver, which registers its handler; after resource
  balancing every new devnode gets CONFIG_START [configmg.h, comment on
  config handlers].
- Logical configuration kinds [configmg.h]: BASIC 0, FILTERED 1,
  ALLOC 2, BOOT 3, FORCED 4.
- CONFIGMG_Get_Alloc_Log_Conf returns the device's allocated (or boot)
  resources "in table format" [DDK95: Logical Configurations]. Flags:
  `CM_GET_ALLOC_LOG_CONF_ALLOC` 0, `CM_GET_ALLOC_LOG_CONF_BOOT_ALLOC` 1
  [configmg.h].
- The table is `CMCONFIG` (struct Config_Buff_s), declared under
  `#pragma pack(1)` [configmg.h], so it is packed, 216 bytes:

  | Member | Size | Meaning |
  |---|---|---|
  | wNumMemWindows | word | number of memory windows used |
  | dMemBase[9] | 9 dwords | memory window bases |
  | dMemLength[9] | 9 dwords | memory window lengths |
  | wMemAttrib[9] | 9 words | memory window attributes |
  | wNumIOPorts | word | number of I/O ranges |
  | wIOPortBase[20] | 20 words | I/O bases |
  | wIOPortLength[20] | 20 words | I/O lengths |
  | wNumIRQs | word | number of IRQs |
  | bIRQRegisters[7] | 7 bytes | IRQ numbers |
  | bIRQAttrib[7] | 7 bytes | IRQ attributes |
  | wNumDMAs | word | number of DMA channels |
  | bDMALst[7] | 7 bytes | DMA channel numbers |
  | wDMAAttrib[7] | 7 words | DMA attributes |
  | bReserved1[3] | 3 bytes | reserved |

  (`MAX_MEM_REGISTERS` 9, `MAX_IO_PORTS` 20, `MAX_IRQS` 7,
  `MAX_DMA_CHANNELS` 7 [configmg.h].)
- The device id `*PNPB003` for a Sound Blaster 16-compatible device and
  how a legacy (non-PnP) card's devnode is created in Windows 98
  (detection, root enumerator, the `ROOT\...` hardware key): **not
  documented** in the sources consulted.

### 11.2 Notes for our kernel

1. When a devnode is given a driver, the order is: load the VxD
   (dynamic: through the VXDLDR path of 6.1, sending
   Sys_Dynamic_Device_Init first), then send PNP_NEW_DEVNODE with
   EBX = devnode and EDX = `DLVXD_LOAD_DRIVER` (or `DLVXD_LOAD_DEVLOADER`
   when the registry names that VxD as loader), then, once a handler has
   been registered for the devnode (directly or through MMDEVLDR), call
   it with CONFIG_START / `CONFIG_START_FIRST_START`.
2. A PNP_NEW_DEVNODE answer with carry set or EAX not CR_SUCCESS means
   the driver did not take the node; the node then has no driver.
3. If the software key names MMDEVLDR as loader, our built-in MMDEVLDR
   receives the node, loads the `Driver` VxD and passes the node on with
   `DLVXD_LOAD_DRIVER` (our choice, since not documented), and accepts
   MMDEVLDR_Register_Device_Driver from it.
4. CM_Get_Alloc_Log_Conf fills the 216-byte packed CMCONFIG from the
   node's allocated configuration (or the boot one with flag 1), counts
   first, unused entries zero.
5. A handler's CR_DEFAULT for an unknown function is success.

---

## 12. LE module flags: static and dynamic VxDs

### 12.1 What the sources say

- A dynamic VxD has the same file format as a static one and is marked
  dynamically loadable "through module flags"; the DDK build marks it by
  adding `DYNAMIC` to the LIBRARY line of the .DEF file [DDK95: About the
  VxD Loader, Building Dynamically Loadable VxDs].
- The LE header's module flags are the dword at offset 10h of the LE
  header [OW exeflat.h, `flags` after signature, byte/word order, level,
  cpu, os, version]. The Open Watcom linker, when it writes a Windows VxD
  [OW loadflat.c], sets:
  - `VXD_DEVICE_DRIVER_DYNAMIC` = 38000h for a VxD linked as dynamic;
  - `VXD_DEVICE_DRIVER_STATIC` = 28000h for a static Windows 4.x VxD;
  - `VXD_DEVICE_DRIVER_3x` = 8020h for a Windows 3.x VxD;
  [OW exeflat.h]. In the OS/2 meaning of these bits [OW exeflat.h]:
  8000h = "library module", 10000h = "protected memory library",
  20000h = "device driver", 28000h = virtual device driver; 20h =
  "external fixups done". So bits 15 to 17 form the module type and a
  dynamic VxD is "virtual device driver" plus the protected-library bit.
- The same linker writes the OS type field as 4 ("Windows 386 (VxD)"),
  CPU type 2 (386), and in the Windows-specific tail of the header
  (offsets C0h and C2h) the device id and the DDK version copied from the
  DDB, plus offsets B8h/BCh for a version-information resource
  [OW exeflat.h, loadflat.c].

### 12.2 Notes for our kernel and tools

1. The loader treats a module as dynamic when its flags have all of the
   bits 38000h set, static Windows 4.x when the type bits are 28000h,
   and Windows 3.x when the type bits are 8000h.
2. VXDLDR (6.1) loads only modules marked dynamic; the boot-time loader
   (`W98RW file.VXD` and system VxDs) gives dynamic modules
   Sys_Dynamic_Device_Init and static ones the normal init sequence;
   what SYSTEM.INI and `StaticVxD` name is always static (22.1).
3. A tool that builds a **static** VxD sets the module flags to 28000h;
   one that builds a dynamic VxD sets 38000h. In both cases it should
   set OS type 4, CPU type 2, and put the DDB's device id and SDK version
   at header offsets C0h and C2h, matching what the DDB says, so that
   loaders that read the header (rather than the DDB) see the same id.

---

## 13. LDT selectors and descriptors for VxDs

From [DDK31: _Allocate_LDT_Selector], [DDK31: _GetDescriptor],
[DDK31: _SetDescriptor] and [DDK31: _Allocate_GDT_Selector], with
[DDK95: _Allocate_LDT_Selector] and [DDK95: _GetDescriptor]. In every one, the
"DescDWORD1" argument is the high doubleword of a descriptor and
"DescDWORD2" the low one; `_GetDescriptor` returns the low doubleword in
EAX and the high one in EDX.

| VMM service | Arguments (C convention) | Result |
|---|---|---|
| 78h `_Allocate_LDT_Selector` | VM, high, low, count, flags | EAX = first selector (the others follow at +8), RPL = the descriptor's DPL; EDX = LDT selector in the low word, LDT size in selectors in the high word; both 0 on failure. Flag ALDTSpecSel (1): count is the selector wanted |
| 79h `_Free_LDT_Selector` | VM, selector, flags | nonzero on success |
| 7Bh `_GetDescriptor` | selector, VM, flags | EDX:EAX = descriptor, 0 if invalid |
| 7Ch `_SetDescriptor` | selector, VM, high, low, flags | EAX nonzero on success |

win98rw uses the current DPMI host's LDT and ignores the VM argument.
The LDT alias is a ring 0 data selector in the GDT made on first use; its
limit follows the LDT, which [grows](../DOSRUN.md#dpmi-in-dos-windows) up to 8192 selectors.
`_SetDescriptor` refuses the kernel's own GDT entries.

The system host outlives individual clients. Selectors allocated by
`_Allocate_LDT_Selector` remain in that host's LDT across client
exit until freed. This applies to every entry in a contiguous range
and to requests for a particular selector. A client selector changed
by `_SetDescriptor` still belongs to the client. A DOS VM with its
own DPMI host keeps its separate LDT.

Windows 9x lets ring 3 code use the shared system arena above C0000000h.
`ATI2VXAE.VXD` relies on it: it points the display driver's data selector
(DPL 3) at its own data. Our choice: when `_SetDescriptor` gives an LDT
selector of DPL 3 a base at or above C0000000h, the mapped pages it
covers (up to 4 MB) are opened to ring 3, and the kernel logs it; other
system pages stay closed.

A flat DPL 3 selector (base below C0000000h, limit into the system
arena) from `_Allocate_LDT_Selector` or `_Allocate_GDT_Selector` opens
the memory VxDs own instead: the objects of every loaded VxD, the blocks
`_PageAllocate` gave them and their `_MapPhysToLinear` device mappings,
then and from then on. `ATI2VXAG.VXD` (EXTRA's Radeon package)
allocates a flat code and data selector at boot. The 16-bit display
driver runs USE32 code on them and calls `ATI2CQAG.DLL`, which reads the
VxD's data, writes pages the VxD allocated and draws through the frame
buffer address the mini-VDD returns. Our kernel's own memory stays
closed. The kernel logs `vmm: VxD memory is user accessible`. A Win16
driver that takes the LDT's selector ([3dfx.md](3dfx.md#2-the-ms-dos-entry))
opens the same memory, and so does an [installed display
driver](vdd.md#loading-the-installed-driver) from its start: a mini-VDD hands its DLLs plain addresses
(SE's `MGAXDD32.DLL`).

`_MapPhysToLinear` of an address that the kernel's own map of low memory covers, such as the
registers of a Matrox Impression at AC000h, opens those pages as well.

INT 31h AX=0800h from the system's DPMI client gives the same linear address as
`_MapPhysToLinear` for the same physical one, and the mapping stays when
the client ends. The Matrox driver maps the frame buffer both ways and
its DirectDraw half compares the addresses. A DOS VM's client gets a mapping of its own.

## 14. Services of the driver pack's display VxDs

The mini-VDDs and other VxDs of the driver pack's display drivers
([../DRIVERPACK-SURVEY.md](../DRIVERPACK-SURVEY.md)) import these. Names,
numbers, flag values and structures from [vmm.h] / `vmm.inc` and
`configmg.inc` of the Windows 95 DDK; behaviour from [DDK95] where it
documents it (`_GetRegistryPath`: [DDK95: _GetRegistryPath]); the GART
services (Windows 98 DDK) are not in our sources by signature, only by
number.

### 14.1 Pages (C convention)

The [Virtual Device Adaptation Guide](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/)
describes PageAllocate returning a handle in EAX and a linear address
in EDX. It warns callers against assuming a relationship between them.
We choose to return the linear base in both registers for our locked
blocks. The kernel tracks each block's length separately.

Observed on QEMU RV100 with EXTRA's ATI2VXAG.VXD in a diagnostic
boot that sent PNP_NEW_DEVNODE for the PCI display node. A one-page
PG_SYS allocation (flags 89h) was followed by registry operations.
At PageFree the first eight bytes at the returned handle held string
data. Keeping the allocation metadata there had led to a bad frame
number. With the separate records the call completes. Before PCI
reads were supported the driver then returned CR_WRONG_TYPE (26h)
without a configuration handler. This boot used an experimental
notification outside the normal path.

TESTVXD exercises writes through the handle, growth with zero fill,
a global lock of the second page, release and a size query after free.

#### Remapping individual pages of an allocation

The [DDK guide, PageAllocate](https://www.pcjs.org/documents/books/mspl13/win/w3ddkvxd/)
defines PG_VM (type 0), PG_SYS (type 1), PageUseAlign (2), PageContig
(4) and PageLockedIfDP (100h). The last flag concerns locking. It does
not select a different address space or imply that the pages are empty.

On 86Box 11669, Windows 98 SE ATIR3.VXD asked for 16 PG_VM pages
with flags 100h. It wrote to the returned address, then called
_PageCommitPhys twice with count 1 and flags 60000h (user, writable).
It replaced page 1 and then page 0. The physical page numbers were
E07FFh and E0FFFh on PCI, E27FFh and E2FFFh on AGP. The driver then
set a selector base to the start of the allocation. Reserving empty
space alone caused a write fault at that base before either commit.
The separate 41-page request used flags 0Fh and an alignment mask of
1Fh. It still needs physical allocation constraints.

Our choice for PG_VM without PageUseAlign or PageContig is to reserve
linear space and commit writable RAM immediately. A later physical
commit replaces only the selected pages. This keeps the kernel's direct
RAM mapping intact. The same reservation table also serves explicit
_PageReserve calls, but only allocations have a _PageGetSizeAddr size.
_PageFree releases the remaining owned frames and removes borrowed
mappings. _PageReAllocate refuses to copy an uncommitted or borrowed
page and leaves the old block intact in that case.

Each reservation records the RAM allocated for each page separately
from its page table entries. A mini-VDD can change the frame number
and leave the software bits alone. On [a second BASE registration](vdd.md#repeating-base-registration)
the old ownership bit made `_PageFree` try to release the display
aperture at E0FFF000h as RAM. The reservation now retains the original
frame until replacement through a page service or decommit.

TESTVXD writes to both pages of a PG_VM allocation and maps the text
screen over the second. It checks the first page, the physical address
and permissions, rejection of a request crossing the end of the block,
failed growth over the borrowed page, size and release.

#### Page service reference

| VMM service | Arguments | Result |
|---|---|---|
| 53h `_PageAllocate` | nPages, pType, VM, AlignMask, minPhys, maxPhys, PhysAddr, flags | EAX = handle, EDX = linear address, both zero on failure. minPhys and maxPhys are page numbers; maxPhys 100000h (ATI2VXAG with `PAGEUSEALIGN`) is all of 4 GiB; maxPhys FFh (the first megabyte, VIWD) gives memory below 16 MB (our choice: the first megabyte is DOS's) |
| 11Dh `_PageReserve` | page, nPages, flags | linear address of nPages of reserved space, -1 on failure. page = `PR_PRIVATE` 80000400h, `PR_SHARED` 80060000h, `PR_SYSTEM` 80080000h, or a page number; `PR_4MEG` (1) aligns to 4 MB |
| 11Eh `_PageCommit` | page, nPages, hpd, PagerData, flags | memory for reserved pages; `PC_WRITEABLE` 20000h, `PC_USER` 40000h; nonzero on success |
| 128h `_PageCommitPhys` | page, nPages, physpg, flags | the physical pages from physpg (`PC_INCR` 40000000h: consecutive, else all the same) at reserved pages; nonzero |
| 11Fh `_PageDecommit` | page, nPages, flags | nonzero |
| 156h `_PageCommitContig` | page, nPages, flags, AlignMask, minPhys, maxPhys | physical address of contiguous memory committed at the pages (`PCC_ZEROINIT` 1, `PCC_NOLIN` 10000000h: not mapped); 0 on failure |
| 55h `_PageFree` | hMem, flags | also frees a reservation (hMem = its address) |
| 54h `_PageReAllocate` | hMem, nPages, flags | EDX:EAX = new address and handle |
| 58h `_PageGetSizeAddr` | hMem, flags | EAX = pages, EDX = address |
| `_GetFreePageCount` | flags | EAX = free pages, EDX = those that can be locked (ours: the same). VSGL.VXD (PowerVR) takes the size of its DMA buffers from EDX |
| 59h `_PageGetAllocInfo` | flags | EAX = free pages, EDX = largest contiguous run |
| 133h `_PageModifyPermissions` | page, nPages, AND, OR | of the `PC_WRITEABLE` and `PC_USER` bits; nonzero |
| 63h, 64h `_LinPageLock`, `_LinPageUnLock` | HLinPgStart, nPages, flags | nonzero; with `PAGEMAPGLOBAL` (40000000h) the lock returns the address usable in every context |
| 56h, 57h `_PageLock`, `_PageUnLock` | hMem, nPages, PageOff, flags | the same for allocated memory |
| 61h `_CopyPageTable` | LinPgNum, nPages, PageBuf, flags | one page table entry per page into PageBuf; nonzero |
| 67h `_PageCheckLinRange` | HLinPgStart, nPages, flags | how many of the pages may be used |
| 6Ch `_MapPhysToLinear` | physical byte address, byte count, flags | linear address with the original offset within the page. The pages are open to ring 3 (SE, SVCTEST). A count of 0 maps one byte: Windows 98 SE returned a nonzero address for (F0000000h, 0) on RV100, and ATI2VXAG skips its register setup when it gets 0 |
| 6Fh `_GetDemandPageInfo` | pDemandInfoStruc, flags | fills `DemandInfoStruc` (16 dwords: total, physical, free, unlocked, linear base, total free, fault and paging counters, paging file, committed, reserved) |
| 6Eh `_SelectorMapFlat` | VM, selector, flags | the selector's base, -1 if invalid |
| 60h `_ModifyPageBits`, 5Eh `_PhysIntoV86` | (VM pages) | see [24.4](#244-v86-pages) |

Pages in the VMM arena stay resident. _LinPageLock brings a program's
pages into memory and pins them against swap. They remain pinned after
unlock. During protected-mode display registration the lock and unlock
also update the [display driver's view](vdd.md#the-display-directory-query)
of its buffers. The last unlock removes the corresponding translations.

Reserved space comes from E0000000h-F0000000h
whatever the PR_ value (between the map of physical memory and device
memory); committed physical pages are cached as the MTRRs decide;
`PAGEMAPGLOBAL` addresses of the current VM's first 4 MB are its
High_Linear alias; `_CopyPageTable` reads the current context's
tables.

#### Repeated device mappings

On 86Box Rage Pro PCI, a test VxD requested addresses with flags zero
without accessing the device. Windows 98 SE with both the inbox and
BASE display drivers returned the same linear address for all three
requests for 8 MiB at E0000000h. Between them, E0000400h for 800h
bytes and E0001000h for 7000h bytes returned that address plus 400h
and 1000h respectively. E0FFF000h for 2000h bytes also retained its
address across a request starting 400h earlier.

The active display already has mappings. For example, on both SE
installs 10h bytes at E0800000h followed the first 8 MiB linearly,
but 8 MiB at that same address had a different base. This experiment
does not establish how Windows reserves space around a new mapping.

win98rw reuses the first permanent VMM mapping whose pages cover the
whole request. A partial overlap alone requires a new contiguous
mapping. Private kernel windows such as the BIOS block move scratch
pages stay separate. Empty or wrapping requests return zero.

### 14.2 AGP

1ADh `_RegisterGARTHandler`, 1AEh `_GARTReserve`, 1AFh `_GARTCommit`,
1B0h `_GARTUnCommit`, 1B1h `_GARTFree` and 1B2h `_GARTMemAttributes`
are [GART services](gart.md#4-the-vmm-services). The VMM registers all
six entries. win98rw uses the host bridge's chipset miniport and rejects
registration of a replacement handler. Without a working miniport,
reservations fail and the display driver keeps to local video memory.
See the [440BX and test miniport checks](../testing/gart.md).

### 14.3 Events and time-outs (register based)

| Service | In | Out |
|---|---|---|
| 0Eh `Schedule_Global_Event`, 10h `Call_Global_Event` | ESI procedure, EDX reference data | ESI handle |
| 0Fh `Schedule_VM_Event`, 11h `Call_VM_Event` | EBX VM, ESI, EDX | ESI handle |
| 14h `Call_Priority_VM_Event`, 15Ah `Call_Restricted_Event` | EAX boost, EBX VM (or thread), ECX flags, EDX, ESI, EDI time-out | ESI handle |
| 12h, 13h, 15h, 15Bh `Cancel_Global/VM/Priority_VM/Restricted_Event` | ESI handle (0 allowed) | |
| 3Ch `Set_Global_Time_Out`, 0FEh `Set_Async_Time_Out` | EAX ms, EDX, ESI | ESI handle, 0 on failure and for 0 ms (SE, all four kinds) |
| 3Dh `Set_VM_Time_Out` | EAX ms, EBX VM, EDX, ESI | ESI handle |
| 3Eh `Cancel_Time_Out` | ESI handle (0 allowed) | |
| 161h `Time_Slice_Sleep` | EAX ms | |

Callbacks get EBX = the VM (the current one for global events and
time-outs), EDX = the reference data, EBP = that VM's client registers;
time-outs also ECX = how many ms late. Our choices: the timer interrupt
(and a ring 0 wait's timer tick) runs whatever is due in the order it
was made, with interrupts off, and so does the return from a hardware
interrupt that a VxD's VPICD handler took while a VM ran: an event that
the handler scheduled runs then, not up to a timer period later
(SB16.VXD passes MIDI input on to SB16SND.DRV from an event, and
SB16SND stamps each message then: with the events on the tick alone and
the PIT at 55 ms, the stamps were up to 55 ms late, where SE's are on
time); nothing runs inside the scheduling call, so the Call_ services always return a handle; priority conditions and
time-outs of priority events are not needed (the callback sees CF
clear); `Time_Slice_Sleep` runs what is due and returns.

A VxD may work with interrupts on, and VFAT.VXD does. On Windows 98 SE
only asynchronous time-outs come in between then: in 200 ms of such work
global and VM time-outs of 20 ms and a global event did not run, and a
register service and a C one gave the interrupt flag back as it was
(SVCTEST, on SE and here). So a timer interrupt in a VxD's own code runs
the asynchronous time-outs only (IOS's too); the rest waits until the VxD
returns or blocks. The kernel's own code runs with interrupts off except
where it waits. They go off when a VxD calls a service or returns to the
kernel, and `csvc_common` (`kernel/vxdcall.asm`) does that for services
with C's calling convention, for up to 16 arguments. Before that, filling
a FAT32 disk through VFAT failed in about half of the runs: IRQ 14 came
while a disk write was being set up, which then waited for ever, or a
time-out entered VFAT in the middle of its work and damaged its lists.

#### How exact time-outs are

Measured on Windows 98 SE on QEMU's Pentium and 486 with an idle desktop
(QuickInstall 1.1.0). A probe VxD set 20 time-outs of each length, one
after another, and read `VTD_Get_Real_Time` before and in the callback.

- SE's PIT keeps one period, whether a time-out waits or not: 5 ms (a
  count of 5965, 200 interrupts a second) in three of seven boots of the
  same disk, 1 ms, which it also has during the start, in the other four.
  What makes the difference is not known.
- A time-out runs at the first timer interrupt after it is due: 0 to 5 ms
  late, 0 to 1 ms with the PIT at 1 ms. ECX is that delay. Global, VM,
  thread and asynchronous time-outs do not differ.
- 0 ms gives no time-out: the handle is 0 and nothing is called.

| Time-out | SE at 5 ms, delay from the call | win98rw before | win98rw now |
|---|---:|---:|---:|
| 1 ms | 4.2–5.2 ms | 54.6–55.0 ms | 1.6–8.2 ms |
| 5 ms | 4.8–10.2 ms | 54.5–55.0 ms | 4.8–9.1 ms |
| 10 ms | 9.5–15.4 ms | 54.4–55.2 ms | 9.3–10.3 ms |
| 20 ms | 19.7–25.3 ms | 54.7–55.0 ms | 19.5–20.5 ms |
| 50 ms | 49.8–55.1 ms | 54.7–55.1 ms | 49.6–50.0 ms |
| 100 ms | 99.6–105.0 ms | 109.6–109.9 ms | 99.6–100.2 ms |

(Shortest and longest of 20, SE on the Pentium, win98rw on the 486; 1 ms
includes a late callback of the host.)

Ours takes the coarser of SE's two steps, 5 ms, without its 200
interrupts a second (our choice). The PIT stays
at the period the VMs and programs want, 55 ms on an idle desktop. Where
an event waits or a time-out is due, `vtd_arm` (`kernel/vtd.c`) programs
one interrupt more, at the next multiple of 5 ms, and then the rest of
the 55 ms, so the VMs' own ticks stay where they were. Several time-outs
in the same step share the interrupt. One due less than 1 ms before the
regular tick waits for that. IOS's asynchronous time-outs use the same
steps. With the PIT at 5 ms or faster nothing is added. While the PC speaker plays samples the PIT is
not touched; the kernel's timer comes after fewer samples instead.
[What it costs](../BENCH.md#time-outs-of-vxds). The threads of the Win32 programs use the same steps:
while two of them want the CPU, and where a wait with a time ends
([why](../BENCH.md#a-game-next-to-a-busy-program)).

Interrupts can be off for longer than a period, while a driver's 16-bit
code opens the card for example. The 8259 then keeps one IRQ 0 of
several. `vtd_ms_irq0` finds the PIT period that runs from the counter,
not by counting interrupts: before that the schedule stayed a period
behind for good, `vtd_arm` took every time to be past and each time-out
came with the 55 ms tick (ESS Solo-1: 0.5 s of sound took 850 ms, 612 ms
now; its driver sends each 40 ms block from a time-out).

### 14.4 The rest

| Service | Ours |
|---|---|
| 16Eh `_GetRegistryPath(ddb, lpszPath, cbPath)` | the bytes copied (with the NUL) or needed when cbPath is too small; 0 when the device drives no node with a driver key. The path is `System\CurrentControlSet\Services\Class\` + the node's `Driver` value |
| 17Dh `_lmemcpy`, 18Eh `_lstrcmpi`, 18Fh `_strupr` | as the C library |
| 158h `_LocalizeSprintf(buf, table, number, ...)` | message `number` (from 1) of the driver's own table, formatted into buf; the length, 0 for a number not in the table. The table is what the DDK's `msgmacro.inc` makes: count, address of the texts, version (dwords), then a word per message, its text's offset |
| 159h `_LocalizeStackSprintf(table, number, ...)` | the same message left on the caller's stack. The high word of `number` is how many bytes the caller pushed (0Ch with one argument). On return ESP is below the text: [ESP] is what to add to ESP to drop the text and the arguments, [ESP+4] the text's length, EAX = ESP+8 the text; the other registers are kept (registers and stack before and after VFAT's call, observed on Windows 98 SE; TESTVXD) |
| 173h `_Assert_Range` | nonzero |
| 12Dh `_Debug_Printf_Service`, 0F3h `_Trace_Out_Service`, 0F4h `_Debug_Out_Service`, 0E2h `Clear_Mono_Screen`, 0E4h `Out_Mono_String` | logged in test mode or nothing |
| 0F5h `_Debug_Flags_Service(flags)` | nothing. The service takes the argument off the stack itself, although its name has the underscore of a cdecl one; EAX and the carry flag stay (SE, SVCTEST) |
| 0C1h `Test_Debug_Installed`, 0C4h `In_Debug_Chr` | ZF set: no debugger, no character |
| 166h, 167h `Get/Set_Thread_Win32_Pri` | 8 (our choice), nothing |
| 1Dh `Map_Lin_To_VM_Addr` | EAX linear, ECX limit: CX:EDX = segment and offset in the first megabyte, CF otherwise |
| 22h, 23h `Claim/Release_Critical_Section`, 0F1h `Get_Crit_Status_No_Block` | as Begin/End_Critical_Section and Get_Crit_Section_Status |
| 147h `Directed_Sys_Control` | EAX message, EBX VM, ECX the device's DDB, EDX/ESI/EDI parameters: the message to that device only; EAX and CF as it returns them (AU30AUD.VXD calls AU30CORE.VXD with W32_DEVICEIOCONTROL this way) |
| 115h `_Deallocate_Device_CB_Area` | nonzero; the area stays unused |
| CONFIGMG 0Dh, 33h, 35h, 37h, 40h, 58h (`Remove_SubTree`, `Reenumerate_DevNode`, `Reset_Children_Marks`, `Remove_Unmarked_Children`, `Disable_DevNode`, `Broadcast_Device_Change_Message`) | CR_SUCCESS: the tree is made once |
| CONFIGMG 54h (`Call_Enumerator_Function`) | PCI configuration reads and writes as described in [Microsoft KB 140730](https://www.betaarchive.com/wiki/index.php/Microsoft_KB_Archive/140730). Pass the PCI devnode, function 0 (read) or 1 (write), byte offset, buffer, byte count and flags 0. Access stays within the 256-byte configuration space of that function; see [configmg.md](configmg.md#pci-enumerator-functions). DDC remains unsupported. |
| CONFIGMG 2Fh (`Load_DLVxDs`) | CR_FAILURE, no loading here |
| CONFIGMG 4Eh (`Call_At_Appy_Time(handler, ref, 0)`, [configmg.h]) | the handler gets `ref` at application time ([section 21](#21-application-time-and-posted-messages)) |

TESTVXD checks reserve, commit, commit of physical pages, the page table
entry, decommit and free (svc_bits 40h), and a global event followed by
a time-out (80h); VXDTEST wants all eight bits.

## 15. SHELL, VWIN32, VTD and VKD (built in)

Display and sound drivers' VxDs link to these four Windows 98 system
devices (`kernel/vxdsys.c`), and sound VxDs to the boot log services
(`kernel/vmmpage.c`). Service numbers from `shell.inc`, `vwin32.inc`,
`vtd.inc` and `vkd.inc` of the Windows 95 DDK; registers from [DDK31:
VTD_Get_Version], [DDK31: VTD_Begin_Min_Int_Period], [DDK31:
SHELL_SYSMODAL_Message], [DDK31: SHELL_Message] (the callback gets
EAX = the answer and EDX = the reference data; EBX may not be the VM),
[DDK31: VKD_Local_Enable_Hot_Key], [DDK31: VKD_Local_Disable_Hot_Key],
[DDK31: SHELL_Resolve_Contention], [DDK95:
VTD_Get_Real_Time], [DDK95: VWIN32_DIOCCompletionRoutine] and [DDK95:
OpenVxDHandle]; the C-convention prototypes from `shell.h`.
`_VWIN32_SetWin32Event` and `_VWIN32_ResetWin32Event` take the handle in
EAX and return a BOOL in EAX (their use in the open-source WinPcap 9x
driver, Packet9x/VXD/Read.c); not documented in our sources:
`_VWIN32_CloseVxDHandle`'s register (we take EAX, as for the other two).
The boot log's
registers come from [mssndsys] (`Write_Boot_Log`: EDX = the string, ECX
= its length; observed: `MSSBLST.VXD` passes 0 for a text that ends with
a NUL) and [vxdwraps.h] (`Open_Boot_Log` returns a DWORD, "0 means
success"); what Windows 98 writes them to is not documented here. Everything not
listed logs "not implemented" with carry set.

Application time, posted messages and calls into 16-bit DLLs (SHELL 6,
0Dh-0Fh and 13h-18h) are in
[section 21](#21-application-time-and-posted-messages).

| Service | Ours |
|---|---|
| SHELL 0 `Get_Version`, VWIN32 0, VKD 0 | EAX = 0400h, CF clear |
| SHELL 1 `Resolve_Contention` (EAX owner, EBX contender, ESI name) | EBX = the owner, CF clear: the owner keeps it (our choice) |
| SHELL 3 `SYSMODAL_Message` (EBX VM, EAX MB_ flags, ECX text, EDI caption) | the text goes to the log; EAX = IDOK, or IDIGNORE (MB_ABORTRETRYIGNORE), IDYES (MB_YESNO[CANCEL]), IDCANCEL (MB_RETRYCANCEL) |
| SHELL 5 `GetVMInfo` | EAX = ECX = 0 |
| SHELL 0Ch `Update_User_Activity` | nothing |
| SHELL 7 `_SHELL_ShellExecute` | [section 21](#21-application-time-and-posted-messages) |
| SHELL 10h `_BroadcastSystemMessage` | 0 (not sent) |
| SHELL 12h `_UnhookSystemBroadcast` | nothing |
| SHELL 11h `_HookSystemBroadcast(fn, ref, order)` | a handle (1, 2, ...); the hook is never called |
| VWIN32 1 `DIOCCompletionRoutine` (EBX ring-0 event) | sets the event |
| VWIN32 2 `_VWIN32_QueueUserApc` | nothing (no ring-3 APCs, our choice) |
| VWIN32 0Dh `GetCurrentProcessHandle` | the current VM's handle (processes are KERNEL32's, in ring 3; our choice) |
| VWIN32 0Eh, 10h `_Set/_ResetWin32Event` (EAX) | sets or clears it; EAX = 1, 0 for a handle that is not an event |
| VWIN32 14h `_CloseVxDHandle` (EAX) | nothing to free; EAX as above |
| VWIN32 11h, 12h, 1Ah: waits and the error box | [section 25.6](#256-vwin32-waits-and-the-error-box) |
| VTD 0 `Get_Version` | EAX = 0400h, EBX = 1 and ECX = 54 (fastest and slowest period, ms; as SE) |
| VTD 2 `Get_Interrupt_Period` | EAX = how exact time-outs are, in ms: the PIT's period, at least 1 and at most 5, SE's |
| VTD 3 `Begin_Min_Int_Period` (EAX ms), 4 `End_Min_Int_Period` | time-outs are at least this exact until the matching End; the shortest of all requests counts. They are exact to 5 ms without a request ([below](#how-exact-time-outs-are)), so only 1 to 4 ms make the PIT faster. CF for 0 or more than 54 ms (SE). An End too many is no error (SE). DEVTEST checks it: 20 time-outs of 10 ms in a row take 201 ms here and 218 to 272 ms on SE |
| VTD 5, 6, 8: trapping, the date | [section 25.2](#252-vtd-v86mmgr-and-pageswap) |
| VTD 7 `Get_Real_Time` | EDX:EAX = PIT counts (0.838 us) since boot |
| VKD 1 `Define_Hot_Key`, 2 `Remove_Hot_Key` | a handle, CF clear; the key never fires (the desktop's keyboard is ring 3's) |
| VMM 116h `Remove_IO_Handler` (EDX port) | the handler and its trap go; CF when the port has none |
| SHELL 4 `SHELL_Message` (EBX VM, EAX MB_ flags, ECX text, EDI caption or 0, ESI callback or 0, EDX reference data) | logged like `SYSMODAL_Message`; CF clear, EAX = a handle. The box counts as closed at once with the same answer: the callback runs later, from a global event, with EAX = that answer, EBX = the VM given and EDX = the reference data. CF set when 16 messages wait for their callbacks |
| VKD 3 `Local_Enable_Hot_Key`, 4 `Local_Disable_Hot_Key` (EAX key, EBX VM) | nothing to change (our keys never fire); a handle that `Define_Hot_Key` did not give is logged. No return value |
| VMM 188h `Open_Boot_Log` | EAX = 0 (success) |
| VMM 189h `Write_Boot_Log` (EDX text, ECX length, 0 = up to the NUL) | the text, up to 159 bytes and the first NUL, ends of lines dropped, goes to the kernel's log as one `bootlog:` line (`C:\W98RW.LOG` with LOGFILE on); there is no `BOOTLOG.TXT` (our choice) |
| VMM 18Ah `Close_Boot_Log` | nothing |

**Ring-0 event handles.** KERNEL32's `OpenVxDHandle(hEvent)` returns
the flat address of the event object, which begins with three bytes:
type (6 = event), manual reset, signalled. VWIN32 checks the type byte
(and that the page is mapped, below C0000000h) and writes the signalled
byte; KERNEL32's waits poll it, so a set from ring 0 ends a wait. The
handle is valid while the event exists. `OpenVxDHandle` returns 0 for a
handle that is not an event. DIOCTEST checks a set and a reset through
a VxD, with SHELL's and VTD's versions and two `Get_Real_Time` reads.
Its code 7 writes a boot log line, sends a `SHELL_Message` with a
callback (which must not run inside the call and must run once, with
IDYES for MB_YESNO and the reference data, by the next call 200 ms
later) and defines a hot key to disable and enable locally.

## 16. NTKERN's services for VxDs

`NTKERN.VXD` (device 4Bh) has a service table of its own, and plain VxDs
link to it (the driver pack's Matrox and PowerVR mini-VDDs call service
9). Names, order, the stdcall/C split and the stdcall argument counts
from `ntkern.inc` / `ntkern.h` of the Windows 98 DDK (`NTKERN_Ver_Maj`
04h, `NTKERN_Ver_Min` 10h; the Windows Me DDK adds three services after
these 15). The arguments of the stdcall file services are those of the
NT functions of the same name in the Windows 2000 DDK: `ZwCreateFile`,
`ZwClose`, `ZwReadFile`, `ZwWriteFile`, `ZwDeviceIoControlFile`,
`ZwLoadDriver`, `ExQueueWorkItem` and `NtCancelIoFile` (handle, I/O
status block). `_NtKernSetPhysicalCacheTypeRange` takes a
PHYSICAL_ADDRESS (two dwords), a length and a `MEMORY_CACHING_TYPE`
(our reading of its name and argument count).
`_NtKernPhysicalDeviceObjectToDevNode` takes a PDO and returns the
device node, as its name says. Implementation:
[../WDM.md](../WDM.md), "Services for VxDs".

| # | Service | Convention, arguments |
|---|---|---|
| 0 | `_NTKERN_Get_Version` | register: EAX = version |
| 1 | `_NtKernCreateFile` | stdcall, 11 |
| 2 | `_NtKernClose` | stdcall, 1 |
| 3 | `_NtKernReadFile` | stdcall, 9 |
| 4 | `_NtKernWriteFile` | stdcall, 9 |
| 5 | `_NtKernDeviceIoControl` | stdcall, 10 |
| 6 | `_NtKernGetWorkerThread` | C (a work queue type): a thread |
| 7 | `_NtKernLoadDriver` | stdcall, 1 |
| 8 | `_NtKernQueueWorkItem` | stdcall, 2 |
| 9 | `_NtKernPhysicalDeviceObjectToDevNode` | C (PDO): device node |
| 10 | `_NtKernSetPhysicalCacheTypeRange` | stdcall, 4 |
| 11 | `_NtKernWin9XLoadDriver` | C, not documented |
| 12 | `_NtKernCancelIoFile` | stdcall, 2 |
| 13 | `_NtKernGetVPICDHandleFromInterruptObj` | C (interrupt object): VPICD IRQ handle |
| 14 | `_NtKernInternalDeviceIoControl` | stdcall, 10: as 5, `IRP_MJ_INTERNAL_DEVICE_CONTROL` |

Our choices: EAX = 0410h for the version; the requests are synchronous
(an event is set when the request is over, APC routines are not called,
cancel has nothing to do); without NTOSKRNL there are no names or handles,
and a work item runs in the caller; services 6, 11 and 13 return 0;
service 10 follows [section 17](#caching-of-a-physical-range).

### 16.1 Kernel functions by number (INT 2Eh in ring 0)

No DDK document describes this; everything here was observed on Windows
98 SE in QEMU (RV100 with the EXTRA Radeon package), with the debugger
stopping at the vector's handler and at the places execution came back
to. Only registers, stack words and the addresses execution passed
through were recorded.

- Ring 0 code executes `INT 2Eh` with a function number in EAX. The
  vector is a level 0 interrupt gate. VMM itself does this at boot
  (about 40 places), and so does ATI2VXAG.VXD (Radeon, EXTRA). On
  win98rw, ATIR3.VXD (Rage Pro, BASE) stopped at this vector with the
  same EAX = 800000ECh.
- The `INT 2Eh` sits in a stub that follows a 5-byte instruction. The
  stub is called; its return address is the dword right above the
  interrupt frame and the function's arguments follow it.
- Execution never resumes after the `INT 2Eh`. Windows resolves the
  number on the first call, changes the call site (the stub or the
  caller's call to it) and runs it again; later calls from that site no
  longer reach the vector.
- The function then returns to the stub's caller. Functions that take
  arguments remove them (stdcall); others take them in ECX (fastcall).
- Bit 31 of EAX was set at some sites and not at others; the same number
  with and without it reached the same function.

| EAX (bit 31 cleared) | Stack arguments | What was seen |
|---|---|---|
| 0ECh | 1 | KeQueryPerformanceCounter: the argument points to 8 bytes that get 1193182 (high dword 0); EDX:EAX = a count that grows at that rate (ECX = EAX, EDX = 0 at boot) |
| 0EBh, 10Eh, 10Fh, 138h, 5Dh, 68h | 0 | VMM's own calls; 10Fh with ECX = 2 returned 0, 10Eh then got ECX = 0. Not identified |
| 5Ch | 2 | VMM; not identified |
| 52h | 3 | VMM; not identified |
| 108h, 18Eh | 5 | 108h from a VxD outside VMM with (5, 0, 0, pointer, 20h); 18Eh from VMM. Not identified |

The RV100 boot of ATI2VXAG.VXD reaches 0ECh while it handles
PNP_NEW_DEVNODE, after the BIOS Find PCI Device calls and the 8000h-byte
mapping of the register BAR.

Notes for our kernel: the kernel handles ring 0 `INT 2Eh` itself
(`vmm_int2e`). It does not change the caller's code: it runs the
function and returns to the stub's caller through a `RET n` for the
function's argument count, so every call takes the vector. Only 0ECh is
implemented, from the PIT count the kernel keeps (`vtd_counts`), with
ECX = EAX as observed. Another number stops the kernel with a message
naming it and the stub's caller; add a function only once its behaviour
is observed.

## 17. The DirectDraw device's services for display VxDs

Device 4Ah is the DirectDraw device (`DDS_DEVICE_ID` in `vmm.inc` of the
Windows 98 DDK; DirectX's `DDRAW.VXD`). Display drivers' VxDs and AGP
miniports of the driver pack link to two of its services, 17 files in
all (mini-VDDs of 3dfx, Intel 740, S3 Savage/Trio3D/UniChrome, Silicon
Motion, Trident, NVIDIA, ALi and the generic VESA driver VBEMP; the
ALi PCI miniports). Built in: `kernel/vxdsys.c`.

Sources: what those third-party drivers do around the calls (their
dynamic links and the registers and stack they set up, read from their
own code, which is not Microsoft's) and KB244665 "DOC:
PCISetPhysicalCacheTypeRange() Parameters and Return Values" with the
`MEMORY_CACHING_TYPE` and `NTSTATUS` values of the Windows 2000 DDK's
`wdm.h` and `ntstatus.h`. No Microsoft code was read.

- **Service 0, `Get_Version`** (register based). Callers check carry
  (VBEMP, SM712, Savage) or a non-zero AX (3dfx, ALi, Intel 740) before
  they use service 1; a driver that finds no device keeps the frame
  buffer's caching as it is.
- **Service 1, set the caching of a physical range** (the service pops
  its 16 bytes of arguments, as `stdcall`; the C callers of the pack
  that also add 16 to ESP restore it from their frame pointer). Arguments, first to last: the `PHYSICAL_ADDRESS`
  as two dwords (low, high: every caller pushes 0 for the high one), the
  length in bytes, a `MEMORY_CACHING_TYPE`. Returns an `NTSTATUS` in EAX
  (3dfx and ALi store it; nobody else looks). The callers pass the
  frame buffer's physical address (the PCI BAR, or the VBE LFB the
  driver looked up) and its size, with type 2 (`MmWriteCombined`). 3dfx
  first passes type 0 (`MmNonCached`) for the range it set before a
  mode change, then 2 for the new one. The same arguments and meaning as
  NTKERN's `_NtKernSetPhysicalCacheTypeRange` (section 16) and
  `PCISetPhysicalCacheTypeRange` of PCI miniports (KB244665).

Measured on Windows 98 SE (86Box P3B-F, Pentium II, `DIOCTEST /P`: a
test VxD keeps ESP aside around the call): service 0 returns EAX =
0101h with carry clear; service 1 returns 0 for an uncached range,
`STATUS_NOT_SUPPORTED` (C00000BBh) for a high dword of 1, and leaves no
argument bytes on the stack. win98rw answered 0400h, C000000Dh and
left 16 bytes until #478. With the caller-pops service, `ATIR3.VXD`
(Windows 98's Rage Pro mini-VDD) faulted on the AGP Pentium II
profile: its next `RET` took the frame buffer address (the first
argument) as return address, EIP = CR2 = E2000000h. The Pentium MMX PCI
profile has no MTRRs, so service 0 said no and the call never came.

Our diagnostic override `W98RW_DDRAW_WC=0` withholds this optional
capability independently of the CPU: both services answer as on a
processor without MTRRs.

| Service | Ours |
|---|---|
| 0 `Get_Version` | EAX = 0101h, CF clear if the processor supports variable write-combining MTRRs. Otherwise EAX = 0, CF set. Both as SE. |
| 1 (low, high, length, type) | [the rules below](#caching-of-a-physical-range). Without MTRRs `STATUS_NOT_SUPPORTED`. Pops its arguments. |

The rest of the table logs "not implemented" with carry set. DIOCTEST
checks both results of service 0 against the processor and still calls
service 1 on a CPU without MTRRs. That entry stays linkable. A PAT
entry for one mapping cannot change a physical range for every mapping.

#### Caching of a physical range

Measured on Windows 98 SE with `DIOCTEST /P`, `/P /O` and `/P /N` on
25 December 2026 (S3 Trio64V2/DX PCI in 86Box, the [three
boards](../testing/s3.md#write-combining-with-and-without-mtrrs-e01)):
the NTSTATUS of each call and the variable MTRRs after it. DDRAW's
service 1 and NTKERN's service 10 give the same answers and the same
MTRRs on the Pentium II. win98rw does the same in `kdrv_cache_range`
(`kernel/kdrv.c`).

| Request | Answer | MTRRs |
|---|---|---|
| type 0 `MmNonCached` | success | the range becomes uncached (type 0), also when it was write combining |
| type 1 `MmCached` | success | write back (6) |
| type 2 `MmWriteCombined` | success | write combining (1) |
| types 3, 4, 5, 7 | `STATUS_INVALID_PARAMETER` (C000000Dh) | unchanged |
| type 6 | success | unchanged |
| length 0 | success | unchanged |
| address or length not a multiple of 4 KiB, a high dword | `STATUS_NOT_SUPPORTED` (C00000BBh) | unchanged |
| more MTRRs needed than there are | `STATUS_UNSUCCESSFUL` (C0000001h) | unchanged |
| any, without MTRRs (486, Pentium MMX) | NTKERN: `STATUS_NOT_SUPPORTED`; DDRAW has no service 1 | none |

- The request replaces what the range had. Ranges in its way are cut,
  the BIOS's range for the memory too, and neighbours of one type join.
- Each range takes one MTRR per aligned power of two in it: 3 MiB take
  two, 2 MiB at an odd MiB two, 1 MiB uncached inside 4 MiB write
  combining makes 1 + 1 + 2 MiB. The MTRRs are sorted by address.
- Which error wins when several apply was not measured, except that
  without MTRRs type 7 also gives C00000BBh.

Without MTRRs service 0 on SE returns EAX = 0 with carry set, also while
a program holds a DirectDraw object, and a call of service 1 stops the
system with "Invalid VxD dynamic link call ... to device 004A, service
1". Display VxDs ask service 0 first. Our service 1 stays linkable there
and refuses (our choice).

On the [86Box 486 PCI control](../testing/s3.md)
S3.VXD queried service 0 before asking for type 2 on the 2 MiB frame
buffer. Reporting the missing capability lets it skip the request.
Changing the error from service 1 alone did not help.

## 18. Single VMM, VMD, V86MMGR and VTD services of display VxDs

What the driver pack's display VxDs still linked to after section 17,
one to five files each (3dfx, Cirrus 546x, Intel 740, Rendition,
Silicon Motion, S3 Savage/Trio3D, 3Dlabs, SiS, ATI, NVIDIA, Trident,
PowerVR). Numbers from `vmm.inc`, `vmd.inc`, `v86mmgr.inc`, `vtd.inc`
and the C prototypes of `vxdwraps.h` and `vtd.h` (Windows 95/98 DDK);
registers from [DDK31: Call_When_VM_Returns], [DDK31: Suspend_VM],
[DDK31: Simulate_IO], [DDK95: VMD_Get_Mouse_Owner] and [DDK95:
VMD_Get_Mouse_Data]. Where no page was at hand, the registers the
drivers themselves load before the call (their own code, not
Microsoft's) settled it; those are marked "callers". No Microsoft code
was read. Built in: `kernel/vmm.c`, `kernel/vm.c`, `kernel/vxdsys.c`,
`kernel/v86mmgr.c`.

### 18.1 VMM (register based)

| Service | Registers | Ours |
|---|---|---|
| 0Dh `Call_When_VM_Returns` | EAX = time-out in ms (0: none; negative: called at the time-out and again at the return), EDX = reference data, ESI = callback | The client's CS:IP (where the interrupt being reflected, or the call being simulated, returns) is saved and replaced by a V86 stub; when the VM gets there, CS:IP is put back and the callback runs with EBX = VM, EDX = reference data, EBP = client registers, CF and ZF clear. At a time-out first: CF set; on the return after it, ZF set (negative time-out only). One stub for all: a VM's returns come back in the reverse order (our choice of bookkeeping). During `Exec_Int` for a protected-mode client it acts on the V86 frame being run. A hook of an interrupt that INT 31h 0300h simulates may call it too: the changed address goes into the interrupt's frame, where the handler returns (V2000VDD.VXD; DPMITEST check 29). V86 only (our choice) |
| 1Eh `Adjust_Exec_Priority` | EAX = change, EBX = VM | nothing: the scheduler has no priorities (our choice) |
| 2Bh `Suspend_VM` | EBX = VM; CF on failure | a count; the first sends `VM_Suspend` (0Eh) to every device; a suspended VM is not scheduled. Fails for the system VM (as documented) and for a handle that is not a VM |
| 2Ch `Resume_VM`, 2Dh `No_Fail_Resume_VM` | EBX = VM; CF on failure | the last one sends `VM_Resume` (0Fh); CF if it was not suspended |
| ECh `Close_VM` | EAX = time-out (callers: 5000h), EBX = VM, ECX = flags (`CVF_CONTINUE_EXEC` 1) | the VM ends as if it had ended itself, at its next timer tick in V86 mode outside DOS (our choice: DOS's shared state stays whole); CF for the system VM |
| 94h `Simulate_IO` | EAX = output data, EBX = VM, ECX = I/O type, EDX = port (an I/O callback jumps to it) | word and dword accesses become byte accesses; a byte goes to the port's handler if the port has one and it is trapped in that VM, else to the hardware. EAX = input data (the bytes above the size kept). String I/O (`String_IO` 20h) is not done: logged once, input reads FFh (our choice) |
| 130h `Simulate_VM_IO` | the same, EBX = the VM (callers: `Word_Output`, EBX = a VM handle) | the same |
| 118h `Unhook_V86_Int_Chain` | EAX = interrupt, ESI = the hook given to `Hook_V86_Int_Chain`; CF if it is not there | the hooks also see the interrupts that DPMI programs simulate with INT 31h AX=0300h (CDFS answers INT 2Fh AX=1510h there) |
| 13Eh `VMM_GetVxDLocationList` | none | EAX = a list, ECX = entries, EDX = its size. Layout (callers: Trident walks it): per VxD its DDB address (4 bytes), number of objects (1), then for each object its address (4), size (4) and a type byte (ours: 0 the first, 1 the rest). Built-in devices: their DDB, no objects. Made again on every call |

#### Get_DDB for VMM

`Get_DDB` (146h) takes EAX = device id and EDI = name (0 to search
by id) and returns the DDB in ECX. On Windows 98 SE with RV100,
ATI2VXAG asked for id 1 and got VMM's own DDB: name `VMM     `, SDK
version 040Ah, version 4.0Ah, the service table and Service_Size 1BEh.
The driver then read the size and the table entry of `_GARTReserve`
(1AEh), called it and passed the entry to `_GetVxDName`. win98rw now
returns a DDB for VMM with the same fields over its own table (446
services). TESTVXD checks the name, id, size and entry 1AEh, and
that `_GetVxDName` names that entry `VMM(`.

### 18.2 VMM (C convention)

| Service | Arguments | Ours |
|---|---|---|
| 157h `_GetCurrentContext` | none | the handle of the one memory context: KERNEL32's processes share one address space here (our choice) |
| 132h `_ContextSwitch` | the new context | returns the old one; nothing changes |
| FAh `_BlockOnID` | ID, flags | no ring-0 threads to switch to (whatever wakes the caller runs at interrupt time): waits for the next interrupt and returns; callers test their condition again (callers: Intel 740 loops on a lock). Our choice |
| 127h `_SignalID` | ID | nothing to wake (see above) |
| 17Eh `_GetVxDName` | linear address, buffer | `PVOID` result (`vxdwraps.h`): the buffer, holding "NAME(nn)+oooooooo" (object from 01, offset in hex; the format is our choice). An address in the kernel (built-in devices, their DDBs and service entries; the kernel plays VMM32) is named `VMM(01)+` its offset from C0000000h: ATI's mini-VDDs pass VMM's `_GARTReserve` entry and report AGP only if it is named. Otherwise 0 and an empty string |

### 18.3 Other devices

| Service | Registers | Ours |
|---|---|---|
| VMD (0Ch) 0 `VMD_Get_Version` | | EAX = 0400h |
| VMD 2 `VMD_Get_Mouse_Owner` | EBX = the VM that gets mouse input | the VM with the focus |
| VMD 7 `VMD_Get_Mouse_Data` | AL = IRQ, AH = mouse type (`VMD_Type_PS2` 4), ECX = BallPoint id (0), DH = buttons, DL = serial port | the kernel's PS/2 mouse: AL = 12, AH = 4, DH = 3, DL = 0; all 0 without a mouse (our choice) |
| V86MMGR (06h) 0Ch `V86MMGR_Get_VM_Flat_Sel` | EBX = VM; EAX = selector, CF on failure | a ring-0 data selector in the GDT for the VM's 1 MiB + 64 KiB at its high linear address, one per VM, kept (our choice: Windows gives one in the VM's LDT) |
| VTD (05h) 0Ah `VTD_Delay` | ECX = microseconds (`vtd.h`: `VTD_Delay(ULONG cus)`), returned unchanged | waits on the PIT count; at most 100 ms (our choice: one caller passes the count in EAX, so ECX may hold anything) |

The rest of the VMD table logs "not implemented" with carry set. The
VMD device is the one display VxDs ask; mouse minidrivers'
`VMD_Set_Mouse_Data` and `VMD_Post_Pointer_Message` are not there (the
desktop's mouse is the kernel's own driver). DIOCTEST calls all of the
above from a VxD.

## 19. What native sound drivers rely on

Found while running Windows 98's 16-bit sound drivers with their VxDs
(the rest of that protocol: [mmsystem-drivers.md](mmsystem-drivers.md)).

- `_BuildDescriptorDWORDs`: without `BDDExplicitDPL` (in the flags) the
  descriptor gets the DPL of protected-mode applications, 3 (DDK
  reference). A VxD builds such selectors to its own memory for the
  16-bit driver; Windows 9x keeps system-arena pages user-accessible, so
  our kernel sets the user bit on the pages under any present DPL 3
  descriptor it allocates or sets (`mm_user_range`).
- `VDMAD_Phys_Unmask_Channel`: EDX = DMA handle, EBX = VM;
  `VDMAD_Phys_Mask_Channel`: EAX = DMA handle.
- `VDMAD_Get_Phys_Count` (0004h, 1Ch) takes the DMA handle in EAX
  and returns the raw 16-bit count in ECX. A transfer of N units has
  count N - 1. The units are words on channels 5–7. Observed with
  Windows 98 SE's `SB16.VXD` on QEMU DMA 5, the driver adds one and
  doubles the result to find the bytes left in the DirectSound primary.
  Converting to bytes in VDMAD too made the play cursor run twice as
  fast and wrap halfway through the ring.
- `Begin_Nest_Exec` while a protected-mode application runs in the VM
  executes in protected mode on a locked PM stack even if the VM was in
  V86 mode when the event came; `End_Nest_Exec` restores the mode,
  segment registers, CS:EIP and SS:ESP saved by Begin.
  `Begin_Nest_V86_Exec` always runs in V86 mode: for a client in
  protected mode on the DPMI host's V86 stack, and `End_Nest_Exec` goes
  back (APPYTEST: `Simulate_Int` and `Simulate_Far_Call` from a
  `DeviceIoControl` give the same on Windows 98 SE). A nested execution
  inside another takes the stack below the current one. Simulate_Far_Call,
  Simulate_Push/Pop and Simulate_Far_Ret work on the PM client stack, 16-
  or 32-bit by the B bit of SS.
- `Begin_PM_App` (15h) / `End_PM_App` (16h) go to every VxD when a DPMI
  client enters protected mode and when it ends. A far call a VxD
  simulates to a PM address of a client that has ended is skipped with a
  log line instead of jumping into freed selectors.
- `Map_Flat` on a protected-mode client reads the selector from the
  client register structure (Client_ES..GS at 38h-44h, DDK reference:
  AH and AL are offsets in that structure). A VxD that a client calls
  through its PM API or through a callback from `Allocate_PM_Call_Back`
  may put another selector there first and map it: the Yamaha DS-XG
  VxD (`YDSXG.VXD`) maps a wave header from the client's ES:BX, then
  stores the header's data selector in Client_ES and maps that too.
  Our kernel keeps a protected-mode client's selectors outside that
  structure, so for the length of both kinds of call it copies them
  into Client_ES..GS and back, and the client returns with what the VxD
  left there (`pm_slots_in`/`pm_slots_out`, test-mode selftest at boot).
- The [ES1370 test](../DRIVERPACK.md#sound-checks-with-individual-packages)
  also observed `Map_Flat` with AH = 0Ah and AL = 08h. Those offsets
  select the high and low words of Client_EBP. The first mapping
  used a stack selector and subsequent ones used the selector of the
  waveset buffer. Our choice is to accept a packed 16:16 address in
  one general register, excluding the reserved slot at 0Ch. Even with
  a 32-bit segment only the low word contributes to the offset. The
  boot selftest checks this case and rejects mismatched word pairs.
- A VM handle is the linear address of the VM's control block. On Windows
  98 SE it is 74h into a page for every VM seen (system VM C2920074h, a
  DOS VM C8520074h). `EAPCI.VXD` relies on low bits being set: observed
  from outside (service log, registers at the handler's service calls,
  port log), after `Test_Sys_VM_Handle` its interrupt handler goes on with
  AL, the handle's low byte. With a page aligned handle it never
  acknowledged the card's DAC2 interrupt and read the status register for
  ever. Our control blocks start at the same offset, 74h
  (`CB_OFS` in `kernel/vmm.c`, checked by TESTVXD).

## 20. The DirectSound device's services for sound VxDs

Device 357Eh is the DirectSound device (DirectX's `DSOUND.VXD`). 41 VxDs
of the driver pack's sound folders link to it, always to services 1 and
2 and to nothing else (dynamic links counted by `tools/drvsurvey.py`).
Built in: `kernel/vxdsys.c`.

Sources: the Windows 98 DDK reference pages of the two functions and the
`IDsDriver` interface of a public `dsdriver.h` (Wine's). No Microsoft code was read; the
callers' code was not read either.

- **Service 0, `Get_Version`** (register based): EAX = 0400h, carry
  clear, as every built-in device answers. No pack VxD links to it.
- **Service 1, `DSOUND_RegisterDeviceDriver(PIDSDRIVER pIDsDriver,
  DWORD dwFlags)`** (C convention, the caller pops 8 bytes; HRESULT in
  EAX). A sound VxD with a DirectSound HAL passes its ring-0
  `IDsDriver` object when its card starts. The device keeps the object
  and the flags for [DirectSound](../directx/dsound.md). Our device
  calls none of the object's methods when it is registered. A null
  object, or one already registered, gets `DSERR_INVALIDPARAM`
  (80070057h); more than 8 objects get `DSERR_OUTOFMEMORY` (8007000Eh).
- **Service 2, `DSOUND_DeregisterDeviceDriver(PIDSDRIVER pIDsDriver,
  DWORD dwFlags)`** (C convention, the caller pops 8 bytes; HRESULT in
  EAX). Called when the card stops or the VxD unloads. Takes the object
  back. An object that is not registered gets `DSERR_INVALIDPARAM`.
  Our device returns `DSERR_ALLOCATED` while the primary is in use.
- The kernel logs registration and deregistration separately.

The error values, the limit of 8 and the answer for an object registered
twice are our choice. Windows 98 is undocumented on them (point 30).

**Playback.** The method layouts follow Wine's public `dsdriver.h`.
On the [ES1688 test](../testing/sound.md#directsound-on-a-sound-vxd),
`GetDriverDesc` returned the same DEVNODE that CONFIGMG gave WINMM,
VxD 33F6h, device 0 and flags 9. `Open` and `GetCaps` returned success
with all four primary format flags, one primary and no hardware mixing
buffers. `CreateSoundBuffer` with `DSBCAPS_PRIMARYBUFFER` returned a
32 KiB DMA ring for 22050 Hz, 16-bit stereo PCM. These are stdcall
methods with the object as the first argument.

Our vendor API 41Dh (`kernel/dsound.c`) keeps both interfaces in ring 0.
WINMM takes the card (419h) and passes the node and PCM format of its
first wave output device. It maps only whole, contiguous pages of the
VxD's ring (up to 64 KiB). `Play` loops, `GetPosition` gives the byte
offset, and `Stop` pauses playback. Closing or losing the DPMI client
unmaps the ring before `Release` and `Close`.

**What the drivers ask for.** `GetDriverDesc` returns `DSDDESC_*` flags
(names and values from the public `dsdriver.h`). Seen in 86Box, each
driver called through the interface only:

| VxD | Flags | Primary | What follows |
|---|---|---|---|
| ES1688 (33F6h) | 9: `DOMMSYSTEMOPEN`, `DONTNEEDPRIMARYLOCK` | 32 KiB | plays with or without a wave open |
| `CM8338.VXD` | 4: `USESYSTEMMEMORY` | 24 KiB | 22050 Hz, 16-bit stereo only: `GetCaps` leaves the other formats out |
| `CTPCI9X.VXD` (SBPCI128) | 10h: `DONTNEEDSECONDARYLOCK` | 32 KiB | see the position below |
| `CWDAUDIX.VXD` (CS4236B) | 0Bh: `DOMMSYSTEMOPEN`, `DOMMSYSTEMSETFORMAT`, `DONTNEEDPRIMARYLOCK` | 24 KiB | `Open` fails until a wave device is open |

- With `DOMMSYSTEMSETFORMAT` WINMM opens the wave device of the 16-bit
  driver first, in the primary's format and with the flag
  `WAVE_DIRECTSOUND` (80h, public `mmddk.h`), and closes it after
  `Close`. Nothing is written to it. A new format is a new open. With
  `DOMMSYSTEMOPEN` alone it does so only when `Open` fails without
  (our choice: ES1688's wave device does not work in 86Box).
- Without `DONTNEEDPRIMARYLOCK` each write into the primary is between
  `Lock` and `Unlock`. The program writes through its own mapping, so an
  answer that is not the ring's own memory ends the locking (a log line).
- When the driver refuses the format, the primary opens at 22050 Hz,
  16-bit stereo and DirectSound converts. `SetFormat` succeeds and
  `GetFormat` returns what the card has, as on Windows 98 SE.
- A method may change EBX, ESI and EDI, which stdcall says it keeps
  (SBPCI128 stopped the kernel), and may wait for its interrupt
  (`YDSXG.VXD`: `Release` of the primary buffer did not return). So the
  call saves the registers itself and runs with interrupts enabled.
- `CTPCI9X.VXD` returns the position of the sound before for about 10 ms
  after `Play`, then starts at 0; now and then it steps back by up to
  1 ms. WINMM keeps the last good position meanwhile (`ds_settled`,
  `w32/winmm/drv16.c`), else either would count as once round the ring.

### Secondary buffers

A driver whose `GetCaps` names hardware mixing buffers gets the secondary
buffers, too ([rules](../directx/dsound.md#hardware-buffers)). The functions
are 41Dh's operations 9 to 20 (`W98RW_DS_*` in `common/vendor/drivers.h`),
the methods those of `IDsDriver` and `IDsDriverBuffer` in the public
`dsdriver.h`; what the drivers do with them was watched in 86Box through
the interface only.

- **Create.** `CreateSoundBuffer` with the format, the program's `DSBCAPS_*`
  flags and the size. The driver gives the memory; with `USESYSTEMMEMORY`
  (`YDSXG.VXD`) the kernel gives it contiguous locked memory. The program
  writes into that memory through its own mapping. A driver with
  `DOMMSYSTEMSETFORMAT` gets no secondary buffers.
- **Voices.** `GetCaps` is called again each time a program asks. On DS-XG
  and Vortex 2 a stereo buffer takes two voices.
- **Volume** goes as `DSVOLUMEPAN`: volume and pan in hundredths of a decibel
  and the amplification of both sides, FFFFh being all of it.
- **Duplicates.** `DuplicateSoundBuffer`; the two share the memory, which is
  freed with the last of them.
- **Lock.** A driver without `DONTNEEDSECONDARYLOCK` gets `Lock` and `Unlock`
  after each write, for the bytes that were written.
- **Write cursor.** Without `DONTNEEDWRITELEAD` 10 ms are added to the
  driver's, which gives SE's distances (216 and 866 bytes at 11025 Hz 8-bit
  and 22050 Hz 16-bit mono on SBPCI128).
- **End of a sound.** The interface has no notice of it. The position of a
  sound that does not loop stays at the buffer's size or beyond; DirectSound
  sees that when it looks, and stops the buffer.
- `YDSXG.VXD` turns a looping sound into one that ends only from a stop, so
  such a `Play` stops it first.
- The calls save the registers and run with interrupts enabled, as those of
  the primary.

`DSCAPS_CERTIFIED` is not reported.

## 21. Application time and posted messages

Written for Sony's VxDs of the VAIO PCG-C1X (BatteryScope's `VSBS.386`
and `VSMB.386`, the power key's `TGLBTN.VXD`, `SXBIOS.VXD`): their import
tables name the services below. Sources: [DDK95: Application Time
Events], [DDK95: Two-way Communication] and the pages of the services
named there; the numbers from `shell.h` and `vmm.h`; [Win95-static] for
the registry; and APPYTEST (below), a probe of ours run on Windows 98 SE
in QEMU. "SE" marks what only that run told us. The code is in
`kernel/appy.c`, `kernel/vmmev.c`, `kernel/vm.c` and `kernel/vmm.c`.

### 21.1 Services

| Service | Result |
|---|---|
| SHELL 0Dh `_SHELL_QueryAppyTimeAvailable()` | nonzero when the desktop can serve application time |
| SHELL 0Eh `_SHELL_CallAtAppyTime(fn, ref, flags, ms)` | a handle, 0 without memory. `fn(ref, flags)` runs once, cdecl, when application time comes. `CAAFL_TIMEOUT` (2): after `ms` at the latest; its flags then have bit 1 set and the services below may not be used. `CAAFL_RING0` (1): it needs no application time and runs from a global event with flags 0 (SE) |
| SHELL 0Fh `_SHELL_CancelAppyTimeEvent(h)` | the event does not come; 0 is ignored |
| SHELL 6 `_SHELL_PostMessage(hwnd, msg, wParam, lParam, fn, ref)` | nonzero when it is queued. `fn(rc, ref)`, if given, follows once it is posted. `rc` is nonzero also when there is no such window (SE). Message 0 posts nothing and only calls `fn`. The high word of `msg` (`SPM_UM_*`) says how to schedule it: every message is scheduled here, none is posted inside the call (the DDK allows both, SE posts at once from the system VM) |
| SHELL 7 `_SHELL_ShellExecute(packet)` | what `ShellExecute` returns: above 32 when the program started, 2 without the file. The packet (`SHEXPACKET` of `shell.h`): total size, size of the header (32), then offsets from its start, 0 for none, of the operation, file, parameters and directory, a reserved one, and the `SW_` value. Without a directory it is the Windows directory (SE) |
| SHELL 15h `_SHELL_LoadLibrary(name)` | the 16-bit instance handle, below 32 an error (2: no such file) |
| SHELL 16h `_SHELL_FreeLibrary(h)` | nothing: modules stay loaded here ([win16-thunks.md](win16-thunks.md)) |
| SHELL 17h `_SHELL_GetProcAddress(h, name or ordinal)` | the 16:16 address, 0 if there is none |
| SHELL 18h `_SHELL_CallDll(dll, name or ordinal, n, args)` | loads the DLL, calls the function in ring 3 with the `n` bytes at `args` on its stack as they are (Pascal: the last argument first) and returns DX:AX. 2 without the DLL, 0 without the function. With `dll` 0 the second operand is a 16:16 address |
| SHELL 13h `_SHELL_LocalAllocEx(flags, n, init)` | EAX = 16:16 address, EDX = linear address, both 0 on failure. `LMEM_STRING` (10000h): `init` is a string and gives the size. The block is always zeroed first; it is a segment of its own, not a part of a local heap (our choice) |
| SHELL 14h `_SHELL_LocalFree(p)` | frees it |

7 and 13h to 18h work at application time only; outside it they do nothing,
return 0 and leave a line in the log (the DDK warns of a crash).

| VMM service | Result |
|---|---|
| 34h `Get_Time_Slice_Granularity`, 35h `Set_Time_Slice_Granularity` (EAX) | the time slice of the VMs in ms. Ours starts at 20 (`MinTimeSlice`'s documented default), SE's at 16 |
| 0FDh `Set_Thread_Time_Out` (EAX ms, EDI thread, EDX reference data, ESI callback; SE does not look at EBX) | ESI = handle, 0 on failure. The callback gets ECX = ms late, EDX = the reference data, EDI = the thread. It runs from the system VM's event queue when the time is up, not when that thread is next scheduled (our choice: ring-3 threads have no event queue of their own here) |
| 13Fh `VMM_GetDDBList` | EAX = the first DDB, the VMM's; `DDB_Next` leads through all VxDs, the built-in ones too |

### 21.2 The message server

In Windows 98 the callbacks run in the context of MSGSRV32, a 16-bit
program without a window. Ours is `W16RUN.EXE /MSGSRV`
([win16-thunks.md](win16-thunks.md#10-the-message-server-and-drivers)).
USER32's Close Program thread starts it at the first request, so a system
without such VxDs has no such process. Requests made before the desktop
is up wait for it.

Its thread sleeps in the kernel (vendor API 318h, ECX bit 4) until there
is work, then calls 471h `MSGSRV_STEP`. The kernel begins the callback
inside that call, on an 8 KiB ring-0 stack of its own. When the callback
asks for something only ring 3 can do, its stack is left as it is and
471h returns the request (`common/vendor/msgsrv.h`). The server does it
as any program would and brings the answer with the next 471h, which goes
on with the callback. So a DLL called this way may wait for the disk or
let others run, and no interrupt handler is ever nested over ring 3. One
callback runs at a time, in the order the requests came; a time-out
(`CAAFL_TIMEOUT`) may run while another callback waits for its call, as on
SE.

If the server's process ends inside a callback, application time is over
until the restart. If it ends otherwise, the next request starts it again.

### 21.3 Static VxDs of the registry

Subkeys of `HKLM\System\CurrentControlSet\Services\VxD` with a
`StaticVxD` value name a VxD the VMM loads when it starts
([Win95-static]), as `SXBIOS.VXD`'s setup writes it. They join those of
SYSTEM.INI's `[386Enh] device=`; a name that begins with `*` is a device
built into the VMM and is skipped.

### 21.4 Check

`tests/appytest/`: APPYTST.VXD makes all these calls, APPYDRV.DRV is the
16-bit side, APPYREF.DRV refuses `DRV_LOAD` and APPYTEST.EXE checks the
results. Also here: the waits and the error box of
[section 25.6](#256-vwin32-waits-and-the-error-box) (the box needs Enter once
the log says it is up) and CONFIGMG's device change message. The same files
pass on Windows 98 SE and here. The run with SYSTEM.INI's `drivers=` and
`StaticVxD` is `appy-boot` in `scripts/test-qemu.sh`, the one where the
first request starts the server `appy-ondemand`.

## 22. Static loading and real-mode initialisation

Sources: [DDK95: New Services in the VMM32 Real Mode Loader, VMM32 Real
Mode Loader, LDRSRV_Copy_Extended_Memory, VxD_REAL_INIT_SEG,
Sys_Critical_Init], the names and numbers in the DDK's `vmm.inc`, and
black-box runs of our own VxDs on Windows 98 SE in QEMU (2026-12-23),
marked [SE]. Code: `kernel/rminit.c`, `vmm_init` in `kernel/vmm.c`.

### 22.1 Which VxDs are static

What SYSTEM.INI's `[386Enh] device=` and the registry's `StaticVxD` name
is loaded as a static VxD, whatever its module flags say: a VxD marked
38000h (dynamically loadable) gets Sys_Critical_Init, Device_Init and
Init_Complete and no Sys_Dynamic_Device_Init [SE]. Sony's `TglBtn.VxD` is
such a one. VxDs on W98RW.COM's command line and the display driver's
mini-VDD stand in for what VXDLDR loads on Windows 98, so there the mark
still counts (12.2; our choice).

Windows 98's loader refuses a static VxD whose DDB lacks the `Prev` and
`Rsv` marks in the byte order MASM gives them ("built with an old beta
version of Windows DDK") [SE]. We load it.

### 22.2 The real-mode part

A static VxD may have a 16-bit object that the loader calls before
protected mode. It is the object with neither 2000h (32-bit) nor 10h
(discardable) in its flags; the Microsoft linker writes 1005h. Flags 5, 7
and 1005h were called, 13h, 15h and 17h were not [SE]. The LE header's
entry point gives the offset in it (`NDIS2SUP.VXD` has 11h), but it does not say whether
there is such an object: VxDs of Windows 3.x leave object and offset 0
and are called at 0 [SE].

On entry [SE]:

| Register | Value |
|---|---|
| CS = DS = ES | the object's segment; SS:SP the loader's stack |
| AX | 040Ah, the VMM's version |
| BX | bit 0 the device id is loaded already, bits 1 and 2 the INT 2Fh list of TSRs (`vmm.inc`; 0 here) |
| ECX | the loader services' far address |
| EDX | reference data from that list; 0 |
| SI | the segment of the DOS environment |

The return is near. AX says what becomes of the VxD:

| AX | Meaning | Windows 98 SE |
|---|---|---|
| 0 | load it | loaded |
| 1, 3 | do not load it | "Cannot load a device file that is specified in SYSTEM.INI", waits for a key |
| 8001h | the same, without a message | goes on at once |
| 2 | do not start Windows | does not start; here only the VxD is left out (our choice) |

EDX becomes DDB_Reference_Data and is in EDX with all three init
messages [SE]. BX points to a list of V86 pages not to be used (words, 0
ends it), SI to a list of instance data (far pointer and size in bytes, a
null pointer ends it); 0 for none. We log the pages, as nothing here gives
them away later, and add the instance data (no source found that spells
the two lists out; the layouts are those of the INT 2Fh AX=1605h
structures [RBIL]).

### 22.3 Loader services

A far call with the function in AX. SI points to the section (0:
`[386Enh]`), DI to the key, both in DS. Other registers stay [SE].

| AX | Service | Answer |
|---|---|---|
| 0 | profile string | ES:DX = the string; not there: CF, ES:DX as they were |
| 1 | next string of the same key, ES:DX = the previous one | the same |
| 2 | reserved | nothing changes, no carry |
| 3 | Boolean | ECX = FFFFFFFFh or 0; not there or not a Boolean: CF, ECX as it was |
| 4, 5 | decimal, hexadecimal number | ECX; text without digits gives 0; not there: CF |
| 6 | copy CX bytes at DS:SI to extended memory, DX = kind | EAX = the linear address |
| 7 | memory information | not documented; CF and a log line here |
| 100h-10Bh | the registry, read only | their registers are not documented; CF and a log line here |

### 22.4 How it runs here

The kernel has left real mode by the time it loads VxDs, so the object
runs in virtual 8086 mode in VM 1, from the loader's 32 KiB buffer, right
after its VxD is loaded and before any Sys_Critical_Init. DOS and BIOS
calls work. LMSW, CLTS and MOV CR0 do nothing (`VMCPD.VXD` looks for the
coprocessor that way). The strings of services 0 and 1 live in the same
buffer and are gone after the call.

### 22.5 Heap blocks

`_HeapAllocate` without `HeapZeroInit` promises nothing about a block's
contents. At Sys_Critical_Init on Windows 98 SE blocks of 38h to 1000h
bytes were nevertheless all zero, later ones partly held old data, and a
block freed and allocated again kept what was in it [SE]. Our heap holds
file images before the first VxD runs, so a VxD that forgets the flag saw
code bytes. We clear every block a VxD allocates (our choice; no VxD can
count on old data).

### 22.6 Check

`tests/realinit/`: REALINIT.VXD checks the registers, the services, the
messages, the reference data and that a new block is clean; REALREF.VXD refuses to be loaded. Both
files run unchanged on Windows 98 SE with the same result (`realinit` in
`scripts/test-qemu.sh`). Of Windows 98 SE's own VxDs with such an object,
`VFAT`, `QEMMFIX` and `VMCPD` (reference data 3: a coprocessor) say yes
here; `NDIS2SUP` refuses (8001h), as it does on SE; `NDIS` answers 8001h
and `VSERVER` 8003h without a network.

## 23. The HMA

On Windows 98 SE pages 100h to 10Fh of a VM map physical 100000h to
10FFFFh, in low memory and at `CB_High_Linear` alike: HIMEM.SYS is always
loaded, DOS lives in the HMA and A20 stays on. The first bytes are
HIMEM's `VDISK3.3` mark, `00 00 00 56 44 49 53 4B ...` [SE].

VxDs see the difference. Sony's `SXBIOS.VXD` looks for a table in the
BIOS area; when there is none its pointer ends at `CB_High_Linear` +
0FFFFFh, and its time-out procedure tests the word at 100000h that
follows. With A20 off that was the vector of INT 0, the test succeeded
and it called a BIOS entry that did not exist (measured in QEMU on both
systems by its reads, 2026-12-23).

So A20 starts enabled here too, with an HMA of zeros (no mark: our
choice, as the HMA is free for a program to take). XMS function 04h
still turns it off, where Windows 98 answers 94h (still enabled).

## 24. Handlers, V86 pages, time slices, must-complete sections

VMM services of the driver packs' sound and display VxDs (Aureal, ESS
Solo, SB Live!, Riptide, Crystal, VIA, Yamaha and Trident).
Sources: the Windows 95 DDK reference (VMM services), `VMM.H`/`VMM.INC`
of the Windows 98 DDK, and what Windows 98 SE answered to
`SVCTEST.VXD` (24.8). "Our choice" marks what neither says.

### 24.1 Fault handlers

`Hook_V86_Fault` (7Fh), `Hook_PM_Fault` (80h), `Hook_VMM_Fault` (81h):
EAX = fault (0-4Fh, not 2), ESI = handler; returns ESI = the previous
handler, 0 if there is none; CF for a bad number. The handler gets EBX =
the current VM, EBP = client registers. It handles the fault, or jumps to
the previous one. A procedure declared with `BeginProc ..., HOOK_PROC,
var` has in front of it a short jump over `jmp [var]`; the service puts
the previous handler in `var`, never 0: the last one in a chain gets the
address of a routine that leaves the fault to the VMM.

- For ring 0 faults EBP points to a frame laid out as client registers:
  EDI to EAX in dwords 0-7, the error code at 8, EIP at 9, CS, EFLAGS
  (SE).
- SE has handlers of its own, so ESI is not 0, for V86 faults 6, 7, 0Dh,
  0Eh; every protected-mode fault but 2; VMM faults 7, 0Ah, 0Eh. During
  `Sys_Critical_Init`, before any device hooked one: none, the same, 0Ah.
- A V86 0Dh handler is not called for the `INT n` and `HLT` instructions
  that the VMM emulates (SE). Here: a handler sees what the kernel's own
  emulation (privileged instructions, port and page traps, FPU switch,
  callbacks) leaves over, in all three modes.
- The DDK: handlers installed during `Sys_Critical_Init` are called after
  the VMM's own, later ones before. With the rule above the chain is one
  list, the newest first.
- A chain that nobody ends goes on as without VxDs: V86 faults 0-7 to the
  VM's interrupt vector, others end the program or the VM; a ring 0 fault
  is a panic.

`Unhook_V86_Fault` (119h), `Unhook_PM_Fault` (11Ah), `Unhook_VMM_Fault`
(11Bh): EAX, ESI as for the hook; CF if the procedure has no `HOOK_PROC`
header or is not in the chain. SE takes away only the first of the chain
(CF for one below it); the DDK does not say so, and here the chain is
searched. SE accepts fault 50h in all these services, here CF (the DDK's
range).

`Get_Fault_Hook_Addrs` (7Eh): EAX = fault; EDX, ESI, EDI = the V86,
protected-mode and VMM handler, 0 for none; CF for fault 2.

### 24.2 NMI

`Get_NMI_Handler_Addr` (16h), `Set_NMI_Handler_Addr` (17h): ESI = the
handler, which jumps to the one that was there before and may call no
service. `Hook_NMI_Event` (18h), `Unhook_NMI_Event` (140h): ESI = a
procedure called after the handlers, when services may be used (EBX = VM,
EBP = client registers). SE calls it later than the NMI in ring 0 code;
here when the VM's code goes on, or at the next timer tick. With no
handler or event the kernel treats an NMI as before.

### 24.3 Invalid page faults

`Hook_Invalid_Page_Fault` (0E9h), `Unhook_Invalid_Page_Fault` (0EAh): ESI
= procedure; CF if there is no room, or it is not hooked. A page fault
that the paging does not resolve calls them, the newest first (SE), with
EBX = the current VM and EDI = `IPF_Data`: linear address, page number,
page table entry, VM, flags (`IPF_PgDir` 1, `IPF_V86Pg` 2, `IPF_V86PgH`
4, `IPF_VMM` 40h, `IPF_PM` 80h, `IPF_V86` 100h). CF clear: the page is
there now, the instruction runs again; CF set: the next procedure, then
the fault handlers. The page number is the VM's V86 page for an address
in its first 1088 KiB, through `CB_High_Linear` too. SE calls them with
interrupts as they were, here they are off (our choice).

### 24.4 V86 pages

Pages 0-10Fh of a VM. `_Assign_Device_V86_Pages` (72h) and
`_DeAssign_Device_V86_Pages` (73h): page, nPages, VM (0: all VMs), flags
0; nonzero if done. Assigning fails if one of the pages is assigned
globally or, for the VM (all of them for a global one), locally; giving
back fails if one is not assigned in that way.
`_Get_Device_V86_Pages_Array` (74h): VM or 0, a buffer of nine dwords, one
bit a page, flags.

On SE only 100h-10Fh are taken during `Sys_Critical_Init`; by
`Device_Init` everything from C0h up is, `EMMExclude` or not: a driver
that wants a page asks during `Sys_Critical_Init`. Here video memory (A0h-BFh), ROMs, the
kernel's [upper memory blocks and EMS page frame](../EMS.md) and
100h-10Fh are taken from the start, and a DOS VM's 0-9Fh for that VM.
The kernel uses all free pages for upper memory unless `W98RW_UMB` names
the ranges it may use, so only with that setting a page is left for a
driver.

`Hook_V86_Page` (71h), `Unhook_V86_Page` (13Dh): EAX = page, ESI =
procedure; CF for a page below A0h or above FFh, one with a hook, or (to
unhook) another procedure. The procedure is called when the page is
touched while not present: EAX = page, EBX = the VM; it maps something
there with a service below. Unhooking puts the system nul page there.
Not said: what happens if it maps nothing; here the nul page goes there
and the log says so.

| Service | Arguments | Does |
|---|---|---|
| 5Dh `_MapIntoV86` | hMem, VM, page, nPages, PageOff, flags | maps pages of a `_PageAllocate` block, or the nul page handle, at the VM's pages 10h-10Fh; nonzero if done |
| 5Eh `_PhysIntoV86` | PhysPage, VM, page, nPages, flags | the same for physical pages |
| 60h `_ModifyPageBits` | VM, page, nPages, AND, OR, type, flags | `P_PRES`, `P_WRITE`, `P_USER` of the pages; without `P_PRES` only for hooked pages with type `PG_HOOKED` (7), which are then empty |
| 6Ah `_GetNulPageHandle` | | the handle of a page that VxDs map where nothing should be; its contents mean nothing. `_PageCommitPhys` takes it as a page number too |

SE also maps at pages below 10h, here that fails, as the DDK has it. A
VM's V86 pages are also at its `CB_High_Linear`; both see the changes, and
both call the hooks. Video memory stays the kernel VDD's: hooking it
fails, the other services answer as if done and change nothing there. A
new VM does not inherit what was mapped for its parent.

`_PageDiscardPages` (69h): page, VM, nPages, flags. Nonzero if all pages
are committed. With `PAGEDISCARD` (10000h) and `PAGEZEROINIT` (1) the
pages read as zero afterwards; fixed and locked ones are left alone, and
without `PAGEDISCARD` nothing visible happens (SE the same). Here only
pages committed with `PD_ZEROINIT` are discarded, and one that was ever
locked no longer is (our choice).

### 24.5 Port tables

`Install_Mult_IO_Handlers` (95h), `Remove_Mult_IO_Handlers` (117h): EDI =
a table: a word, the number of entries, then per entry a word, the port,
and a dword, the handler. On CF, EDX = the port that failed. SE leaves
none of the table's ports hooked then, and so do we.

### 24.6 The scheduler

- `Get_Time_Slice_Priority` (32h): EBX = VM; EAX = its `VMStat_Exclusive`
  (1), `VMStat_Background` (2) and `VMStat_High_Pri_Back` (200h) flags,
  ECX = 100, EDX = 50, ESI = 100 whatever was set (SE).
  `Set_Time_Slice_Priority` (33h): EAX = flags, EBX = VM. SE takes the
  last two and ignores `VMStat_Exclusive`; they show in `CB_VM_Status`.
  A new DOS VM has Background, the system VM none. Here all VMs take turns
  of 20 ms, so High_Pri_Back changes nothing; a VM without Background
  runs only with the focus, or in a window (our choice), and never stops
  inside DOS.
- `Get_Time_Slice_Info` (36h): EAX = VMs scheduled, EBX = the current VM,
  ECX = how many are idle.
- `Adjust_Execution_Time` (37h): EAX = ms (signed, at most 1000 here), EBX
  = VM: this slice, or its next one, is that much longer.
  `Release_Time_Slice` (38h) ends the slice at the next tick; the VM does
  not sleep until it is woken (our choice). `Wake_Up_VM` (39h): EBX = VM,
  which is the next to run.
- `Call_When_Idle` (3Ah), `Cancel_Call_When_Idle` (12Bh): ESI = procedure;
  CF if it cannot be, or was not, installed. When every VM is idle the
  newest one is called, then the others as long as they return CF set
  (SE). EBX = the system VM. At most once a millisecond (our choice).
- `_EnterMustComplete` (135h), `_LeaveMustComplete` (136h) nest. Inside,
  `Suspend_VM` and `Close_VM` of that VM succeed and wait for the last
  Leave. `_GetThreadTerminationStatus` (138h, thread): what waits: 2
  close, 4 suspend, else 0; 0 also inside a section with nothing waiting.
  SE suspends the VM in that Leave; here it stops at the next timer tick.
  `_ResumeExecMustComplete` (137h), `_ExecIntMustComplete` (13Ah) and
  `_ExecVxDIntMustComplete` (13Bh) are `Resume_Exec`, `Exec_Int` and
  `Exec_VxD_Int` inside such a section.

Others: `Build_Int_Stack_Frame` (4Ch): ECX = segment, EDX = offset; pushes
the client's flags, CS and IP and goes on at that address with interrupts
off. `OpenFile` (0B8h): EDX = file name, EDI = room for 260 bytes; looks in
the Windows directory, the current one and those of `PATH`; EAX = DOS
handle and the path at EDI, or CF; only while devices initialise.
`Debug_Test_Valid_Handle` (0C7h) does nothing in the retail VMM.

### 24.7 What sound VxDs take for granted

- `CB_VM_Status` says what the VM's client runs in: `VMStat_PM_Exec` 20h
  (protected mode now), `VMStat_PM_App` 40h, `VMStat_PM_Use32` 80h
  [DDK95: vmm.h]. VIWD.VXD (UltraSound) decides by these bits whether a
  pointer of its Win16 driver is a segment or a selector; without them it
  wrote the device names into DOS's memory. The kernel sets them before
  every call into a VxD and when a nested execution changes the mode.
- `CB_Client_Pointer` names the VM's own client registers again as soon as
  `Exec_Int`, `Resume_Exec` or `Exec_VxD_Int` returns, also when a VxD was
  called meanwhile (an event at a timer tick, a V86 callback) and it named the
  inner frame. DISKTSD.VXD reads it there: with the address of the
  finished frame its INT 2Fh AX=0803h went out with AX = 0, and it followed a
  list of drives from garbage for ever ([boots in series](../BENCH.md#boots-that-stopped-after-the-cd-rom-drive)). VXDTEST checks it.
- `Exec_VxD_Int 21h` also works after boot when the client is in protected
  mode: VIWD opens `VIWD.MLS` when WINMM asks for the names of the
  devices. The data goes through the DPMI host's buffer in DOS memory, a
  long read or write in parts. In a V86 client there is no buffer after
  boot; the call fails and is logged (our limit).
- A VxD may use the FPU. The first instruction traps (#NM) and the state
  of the running VM is loaded, which the VxD saves and restores itself
  (Aureal's Vortex, [3dfx's mini-VDD](3dfx.md#7-the-mini-vdd-uses-the-fpu)).
  DEVTEST does the same with FNSAVE and FRSTOR while CR0.TS is set; the
  VxD finds the program's registers there on Windows 98 SE too.
- INT 2Fh AX=1684h with BX=0: ES:DI is the device's name, eight characters
  padded with blanks. AU30WAVE.DRV finds AU30WAVE.VXD that way; the VxD
  has no id.

### 24.8 Check

`SVCTEST.VXD` and `SVCTEST.COM` (`tests/svctest/`) call all of the above
and write `SVC ...` lines to port E9h; `make test-vxd` runs them, and so
does `test.img`. The same two files pass on Windows 98 SE in QEMU:
`device=C:\SVC\SVCTEST.VXD` and `EMMExclude=D000-DFFF` in `[386Enh]`,
`SVCTEST.COM` from `WIN.INI`'s `run=`, `-debugcon file:LOG` with `-global
isa-debugcon.iobase=0xe9`. Lines that differ are the choices named here.
SE refuses a static VxD ("built with an old beta version of the Windows
DDK") unless the reserved DDB fields hold the DDK's `'Prev'`, `'Rsv1'` to
`'Rsv3'` as MASM stores them: the bytes `verP`, `1vsR` and so on.

### 24.9 The VTDAPI device

INT 2Fh AX=1684h with BX=0442h finds an API entry on Windows 98 without any `device=` line.
`ATI2DRAA.DRV` (Rage 128) waits with it: AX=0004h returns milliseconds in DX:AX. AX=0000h
returns the version, 1 here. Every other function returns AX=0 (our choice; no driver was
seen to use one). W16HIGH.DRV reads the time in its ReEnable.

## 25. Devices next to the VMM that sound and display drivers use

The driver packs' sound and display VxDs also link to services of these
system devices. Numbers and prototypes are those of the DDK's
headers (`vdmad.inc`, `vtd.inc`, `vmcpd.inc`, `vpowerd.h`, `perf.h`,
`vwin32.h`). "SE" marks what `DEVTEST.VXD` and APPYTEST saw on Windows
98 SE. CONFIGMG's are in [configmg.md](configmg.md#6-range-lists).

### 25.1 VDMAD

| Service | Registers | Result |
|---|---|---|
| 0Bh `Scatter_Lock` | EBX = VM, AL = flags, EDI = extended DDS | the physical regions of a buffer. DDS: size, linear offset (dwords), segment or selector (0: the offset is flat), reserved, entries there is room for at 0Ch, entries used at 0Eh (words), entries from 10h: address and size. AL bit 0: page table entries instead, one dword each, and ESI = the offset into the first page. AL bit 1: pages that are not present are not brought in, the list ends before the first. EDX = entries needed, also at 0Eh. ZF set: the whole buffer is described. Otherwise the size field is what the entries that fit cover (SE). CF: a page could not be locked |
| 0Ch `Scatter_Unlock` | the same | CF clear: DMA memory does not move here |
| 15h `Get_EISA_Adr_Mode` | EAX = channel or handle | CL = 0 for channels 0–3, 1 (words) for 5–7 |
| 16h `Set_EISA_Adr_Mode` | and CL | CF set on an ISA machine, nothing changes (SE) |

Regions that touch become one entry here. SE lists a page each when the
pages were committed one by one, even if they touch.

### 25.2 VTD, V86MMGR and PageSwap

- VTD 8 `Get_Date_And_Time`: EDX = days since 1 January 1980, EAX = ms
  since midnight.
- VTD 5 `Disable_Trapping`, 6 `Enable_Trapping` (EBX = VM) are counted;
  one Enable too many does no harm (SE). The timer's ports stay
  trapped all the same: what the VM reads is right, a little slower
  (our choice).
- V86MMGR 4 `Set_Mapping_Info` says how much translation buffer a VxD
  wants. Ours is not sized that way ([section 2.3](#23-the-translation-buffer));
  the request is logged.
- PageSwap 6 `Test_IO_Valid`: CF clear, paging I/O is possible.

### 25.3 VMCPD

| Service | Result |
|---|---|
| 0 `Get_Version` | EAX = 0405h, ECX = 3 with a coprocessor (SE) |
| 1 `Get_Virt_State`, 2 `Set_Virt_State` (EBX = VM, EAX) | the VM's virtual MP and EM bits, 0 at first. Kept only: VMs always use the real coprocessor (our choice) |
| 3 `Get_CR0_State`, 4 `Set_CR0_State` (EDI = thread) | the same for CR0's bits |
| 5 `Get_Thread_State`, 6 `Set_Thread_State` (EDI = thread, ESI = 108 bytes) | the thread's coprocessor state as 32-bit `FNSAVE` writes it, out and in. The state stays as it is after a Get |

A program's `ST(0)` set from ring 0 is there when the program runs on
(DEVTEST, SE and ours).

### 25.4 VPOWERD

On top of the kernel's APM driver (`kernel/apm.c`). Results are `PR_`
codes; those below 100h are the APM BIOS's own, 86h without one.

- 0 version 040Ah; 1 the BIOS version, 0 without; 2 the level: advanced 0,
  standard 1, off 2 (also without a BIOS); 3 sets it.
- 4 device state, 5 system state (standby 1, suspend 2; returns after the
  wake), 6 the BIOS's defaults, 7 power status (AC, battery, flag,
  percent, word time: 7 bytes), 8 device state query.
- 0Ah `Register_Power_Handler(fn, priority)`, 0Bh `Deregister`: a handler
  registered twice is 8000000Ah, one not there 8000000Bh (SE). At most
  16 (our choice).
- 0Ch, 0Dh: the Win32 calls' forms, TRUE or FALSE. Without a battery the
  status is AC 1, flag 80h, percent FFh, times FFFFFFFFh (SE).

Before the machine sleeps, by whoever's wish, the handlers get
`PF_SUSPEND_PHASE1`, `PHASE2` and `INTS_OFF`, highest priority first, and
after the wake the `RESUME` functions in the reverse order. Both phases can
refuse (any answer but PR_SUCCESS and PR_DEFAULT), unless the BIOS says
the suspend is critical. Handlers asked before get the matching resume call.

### 25.5 PERF

`Server_Register`, `Server_Deregister`, `Server_Add_Stat` and
`Server_Remove_Stat` (1–4). A server and its counters are written to
`HKLM\System\CurrentControlSet\Control\PerfStats\Enum\<server>` (`Name`)
and `...\<server>\<counter>` (`Name`, `Description` if given,
`Differentiate` = `TRUE` for a rate), and go when they are removed.
Structures of a level other than 0 and a counter without a server get a
handle all the same (all SE).

A program reads a counter as the binary value `server\counter` of
`HKEY_DYN_DATA\PerfStats\StatData`; the kernel asks the VxD at that
moment (a variable, a function, or the sum of other counters, times or
divided by a factor). Reading the same value of `StartStat` or `StopStat`
first tells the server's control function that somebody looks or has
stopped.

### 25.6 VWIN32: waits and the error box

| Service | Registers | Result |
|---|---|---|
| 11h `_VWIN32_WaitSingleObject` | EBX = ring-0 event handle ([section 15](#15-shell-vwin32-vtd-and-vkd-built-in)), EDX = ms or -1 | EAX = 0, 102h at the time-out, -1 for a handle that is not an event |
| 12h `_VWIN32_WaitMultipleObjects` | ECX = how many, ESI = handles, EDX = ms, AH nonzero: all of them | the same; for one of several its number |
| 1Ah `VWIN32_SysErrorBox` | EBX = `VSEB` | EAX and the first dword = the button pressed, 1 to 3 |

An automatic event is reset by the wait that takes it; a wait for all takes
none until all are set. In a callback at application time the wait lets
all other threads run, so a program can set the event (SE and ours). A
program thread with windows does not run on in SE meanwhile, as USER is
held; here it does. Elsewhere the VxD keeps the processor, as in
`Wait_Semaphore`; an endless wait nothing ends gives up after 30 s with -1
(our choice). There are no ring-3 APCs, so an alertable wait is like any
other.

`VSEB` is packed: result (dword), the buttons 3, 2 and 1 (words, 0 for
none), caption and text (flat). Buttons: 1 OK, 2 Cancel, 3 Yes, 4 No,
5 Retry, 6 Abort, 7 Ignore, 8 Close; 8000h marks the default. The box is
USER's `SysErrorBox` (`USER.320`), system modal, with button 1 on the left.
It is a white box without a title bar
([how it answers](../testing/win32.md#less-common-exports-of-user32)).
Outside application time the box comes up later and the default button is
the answer at once (our choice).

### 25.7 PCI

The PCI bus device (0043h). The Voodoo 3's mini-VDD looks for a device
on all 256 buses with `_PCI_Read_Config`. The arguments were seen in
its calls, the answers come from a probe VxD on SE. Both services are
cdecl.

| Service | Result |
|---|---|
| 0 `PCI_Get_Version` | EAX = 040Ah, the flags stay |
| 1 `_PCI_Read_Config(bus, devfn, offset)` | EAX = the configuration space from the offset to the end of its DWORD, all ones above: offset 1 of a card 0005121Ah gives FF000512h, no card FFFFFFFFh |
| 2 `_PCI_Write_Config(bus, devfn, offset, value)` | EAX = 1, also where there is no device. The low bytes of the value go to the offset and up to the end of its DWORD |

`devfn` is the device number times eight plus the function. Only the low
byte of `bus`, `devfn` and `offset` counts: bus 100h is bus 0. Without a
PCI bus reads give all ones and writes 0 (our choice). Service 3 is not
implemented.

### 25.8 Not there

Named by a driver of the packs and left out on purpose:

- VCOMM (2Bh) and NDIS: modems and network are not part of win98rw.
- VCD (0Eh) 4, 5, 9: the serial ports of the Aureal cards' joystick and
  modem VxDs; with VCOMM.
- VXDLDR 08h–0Bh (`_PELDR_*`): loads PE miniport drivers for disk
  controllers; disks are the kernel's own.
- PCCARD (097Ch) and DWCFGMG (0034h).
- Devices that come with another driver of the same maker, and 3AB7h,
  which six sound VxDs look for and nothing in the packs provides.

### 25.9 Check

DEVTEST ([configmg.md](configmg.md#9-check)) for 25.1 to 25.5 and 25.7, APPYTEST
([section 21.4](#214-check)) for 25.6. On SE DEVTEST runs like SVCTEST
([section 24.8](#248-check)).

## Summary of points marked "not documented"

1. VXDLDR_GetVersion value in Windows 98 (and the V86 API's DX value).
2. Search order for a bare VxD file name passed to VXDLDR_LoadDevice.
3. Behaviour of LoadDevice for a module that is already loaded
   (reference count vs. VXDLDR_ERR_DUPLICATE_DEVICE).
4. Error code LoadDevice returns for a static (non-dynamic) VxD.
5. What DevInitFailed does beyond freeing resources; what happens if
   neither DevInitSucceeded nor DevInitFailed is called.
6. Value of UNDEFINED_DEVICE_ID for UnloadDevice: 0 (vmm.h, UnloadMe
   page) versus -1 (UnloadDevice page, RBIL).
7. Timing of UnloadMe relative to the caller's return.
8. Reference-count semantics of UnloadDevice.
9. Whether static VxDs appear in VXDLDR_GetDeviceList; the empty-list
   return value.
10. Packing of DeviceInfo in the real VXDLDR (packed .inc vs. naturally
    aligned C reading); the DI_Signature value.
11. Exact moments of VXDLDR_Notify calls and the register contents for
    the object-load notification.
12. Register contents (besides EAX) for Sys_Dynamic_Device_Init/Exit.
13. V86MMGR_Get_Version value in Windows 98; the register interface of
    V86MMGR_Xlat_API.
14. Destroy_Semaphore with waiters or an invalid handle; any error
    reporting of the semaphore services.
15. Which ranges _GetPhysPageInfo counts as existing (ROM, adapter,
    device memory).
16. Behaviour of the `TVDANeedTilInitComplete` flag; the exact init
    messages during which the temporary V86 data area may be allocated;
    where the temporary block is placed.
17. How IOS uses semaphores (what it waits on, with which flags).
18. What IOS reads from IO.SYS / the DOS kernel; the meaning of INT 2Fh
    AX=1690h (RBIL has only a partial entry); the IOS V86/PM API
    functions.
19. Whether IOS passes full paths to VXDLDR.
20. How VCACHE gets its initial pages; what VCACHE expects from DOS.
21. Whether global and local trapping calls nest, and whether a global
    call overrides earlier local calls; behaviour for a port without a
    handler.
22. When ownership of an owned (default-handled) IRQ ends; delivery of an
    owned IRQ's interrupt while the owner has it masked.
23. Whether Windows treats the EBDA as global or instanced.
24. How VPICD orders several pending virtual requests beyond the nested
    rule; how missed timer ticks are delivered.
25. Registry value names a Windows 98 audio INF writes when MMDEVLDR is
    the loader; the load type MMDEVLDR passes to the driver it loads.
26. How a legacy Sound Blaster's devnode (`*PNPB003`) is created in
    Windows 98.
27. `_NtKernWin9XLoadDriver`'s arguments and result; what
    `_NTKERN_Get_Version` returns besides EAX; what
    `_NtKernGetWorkerThread` returns for each queue type.
28. The format of `_GetVxDName`'s buffer; the type byte of
    `VMM_GetVxDLocationList`'s objects; whether `VTD_Delay` caps the
    delay; what `VMD_Get_Mouse_Data` returns without a mouse.
29. Ring 0 `INT 2Eh` (16.1): the table of function numbers, what bit
    31 of EAX selects, and how the call site is changed.
30. The DirectSound device (20): what Windows 98 returns for a null or
    twice-registered `IDsDriver`, whether it calls the object's methods
    while registering it, and what `dwFlags` may hold.
31. V86 pages (24.4): what happens when a `Hook_V86_Page` procedure maps
    nothing; the order of fault handlers against the VMM's own for
    instructions other than `INT n` and `HLT`.
