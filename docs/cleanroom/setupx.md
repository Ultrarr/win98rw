# SETUPX: specification

The Windows 95 setup engine's 16-bit entry points, as 16-bit INF
installers call them. Written for W16HOST's built-in SETUPX module
(`w16/setupx16.c`), first for the IExpress "advanced INF" installer:
`ADVPACK.DLL` calls `W95INF32.DLL`, which reaches `W95INF16.DLL` through
a flat thunk ([win16-thunks.md](win16-thunks.md), section 6), which
imports SETUPX. The Visual C++ 6.0 run-time installer
(`VC6RED.EXE` -> `VCREDIST.EXE`) is the first user.

Sources, all allowed by [../CLEANROOM.md](../CLEANROOM.md):

- The Windows 95 DDK: the INF file format (sections, `[Strings]`,
  `[DestinationDirs]`, `CopyFiles`, `RenFiles`, `DelFiles`, `AddReg`,
  `DelReg`, `UpdateInis`) and the logical disk ids.
- Wine's `dlls/setupx.dll16/` (LGPL), read as a description of the
  interface: `setupx.dll16.spec` (ordinals and argument types),
  `setupx16.h` (error codes, `GENINSTALL_DO_*`, `LDID_*`, `VCPFL_*`,
  `LOGDISKDESC`), `infparse.c`, `virtcopy.c`, `setupx_main.c`.
- The Windows SDK's `setupapi.h` for the `CopyFiles` line flags
  (`COPYFLG_*`), which Windows 95 INFs share, and the `AddReg` flags.
- The Windows 95 DDK's reference pages for the device installer:
  `DEVICE_INFO` (field order, the `DI_*` and `DI_FLAGSEX_*` flag names),
  `DRIVER_NODE` (field order and types), `DiGetClassDevs` and
  `DiGetClassDevsEx` (arguments, `DIGCF_*` names), `DiCallClassInstaller`.
  The DDK pages name the flags but give no values; section 5.4 says where
  ours come from.
- Strings in ATI's 16-bit `INFSETUP.EXE` / `ATIIISXX.EXE` and its 32-bit
  `ATIIIEXX.DLL` (which command lines it builds), and the INFs that carry
  them, to see which calls matter. No code of theirs was read.
- Observed behaviour: our host's trace of what `W95INF16.DLL` calls, in
  what order and with what arguments, while `VCREDIST.EXE` runs.

"Our choice" marks decisions that no source dictates.

## 1. Entry points

All Pascal; `RETERR` is a WORD, 0 for success. Strings and buffers are
16:16 pointers.

| ordinal | function | |
|--------:|----------|---|
| 2 | `RETERR IpOpen(LPCSTR file, HINF FAR *)` | open an INF; a bare name not found in the current directory is looked for in the INF directory (LDID 17) |
| 4 | `RETERR IpClose(HINF)` | |
| 38 | `RETERR CtlGetLddPath(LOGDISKID, LPSTR path)` | the path of a logical disk id (up to 260 bytes) |
| 39-53 | `SUReg*` | section 7 |
| 61 | `DWORD suErrorToIds(WORD value, WORD class)` | the string resource of an error message: 0, we have none |
| 101 | `RETERR GenInstall(HINF, LPCSTR section, WORD flags)` | section 3 |
| 103 | `void GenFormStrWithoutPlaceHolders(LPSTR dst, LPCSTR src, HINF)` | `src` with `%...%` substituted (section 2.3) |
| 200 | `RETERR VcpOpen(VIFPROC, LPARAM)` | open the copy queue |
| 201 | `RETERR VcpClose(WORD flags, LPCSTR backupDir)` | do the queued work, close the queue |
| 210 | `RETERR IpGetProfileString(HINF, LPCSTR section, LPCSTR key, LPSTR buf, int size)` | the line's fields (unquoted, substituted) joined by commas |
| 213 | `LRESULT vcpUICallbackProc(LPVOID, UINT msg, WPARAM, LPARAM, LPARAM ref)` | the queue's default user interface: we show none and answer `VCPN_OK` (0) |
| 300 | `RETERR DiBuildCompatDrvList(LPDEVICE_INFO)` | section 5.2 |
| 301 | `RETERR DiBuildClassDrvList(LPDEVICE_INFO)` | section 5.2 |
| 302 | `RETERR DiDestroyDriverNodeList(LPDRIVER_NODE)` | |
| 303 | `RETERR DiCreateDeviceInfo(LPLPDEVICE_INFO, LPCSTR desc, DWORD devnode, HKEY, LPCSTR subkey, LPCSTR class, HWND)` | one `DEVICE_INFO` |
| 304 | `RETERR DiGetClassDevs(LPLPDEVICE_INFO, LPCSTR class, HWND, int flags)` | section 5.1 |
| 305 | `RETERR DiDestroyDeviceInfoList(LPDEVICE_INFO)` | the list and the driver lists of each |
| 306 | `RETERR DiRemoveDevice(LPDEVICE_INFO)` | section 5.3 |
| 308 | `RETERR DiCallClassInstaller(DI_FUNCTION, LPDEVICE_INFO)` | section 5.3 |
| 312 | `RETERR DiSelectDevice(LPDEVICE_INFO)` | no dialog: the best compatible driver (section 5.3) |
| 313 | `RETERR DiInstallDevice(LPDEVICE_INFO)` | section 5.3 |
| 375 | `HPROPSHEETPAGE SUCreatePropertySheetPage(LPCPROPSHEETPAGE)` | COMMCTRL's `CreatePropertySheetPage` ([win16-thunks.md](win16-thunks.md) section 9) |
| 376 | `BOOL SUDestroyPropertySheetPage(HPROPSHEETPAGE)` | COMMCTRL's `DestroyPropertySheetPage`; the handle is a far pointer, 4 bytes (callers push two words; Wine's spec says one) |
| 406 | `RETERR DiGetClassDevsEx(LPLPDEVICE_INFO, LPCSTR class, LPCSTR enumerator, HWND, int flags)` | section 5.1 |
| 508 | `RETERR CtlSetLddPath(LOGDISKID, LPSTR path)` | set (or add) a logical disk id's path |
| 527 | `void InstallHinfSection(HWND, HINSTANCE, LPCSTR cmdline, int show)` | section 6 |

Error codes used: `ERR_IP_INVALID_FILENAME` 101, `ERR_IP_ALLOC_ERR` 102,
`ERR_IP_OUT_OF_HANDLES` 104, `ERR_IP_INF_NOT_FOUND` 105,
`ERR_IP_INVALID_HINF` 107, `ERR_IP_SECT_NOT_FOUND` 109,
`ERR_IP_LINE_NOT_FOUND` 112, `ERR_DI_*` from `DI_ERROR` 500 in the
order of Wine's `setupx16.h` (`ERR_DI_INVALID_DEVICE_ID` 500,
`ERR_DI_REG_API` 502, `ERR_DI_LOW_MEM` 503, `ERR_DI_BAD_DEV_INFO` 504,
`ERR_DI_NOFILECOPY` 508, `ERR_DI_BAD_INF` 510, `ERR_DI_NO_INF` 512,
`ERR_DI_API_ERROR` 518), `ERR_VCP_IOFAIL` 301, `ERR_VCP_QUEUEFULL`
304, `ERR_VCP_BUSY` 310, `ERR_VCP_LDDINVALID` 318, `ERR_VCP_LDDUNINIT`
320, `ERR_VCP_NOTOPEN` 323.

An `HINF` is a small number (1 up to 16 open INFs, our choice).

## 2. INF files

### 2.1 Lines

`[name]` starts a section. A line is `key = value` (the first `=`
outside quotes) or just a value; a value is fields separated by commas
outside quotes. `;` outside quotes starts a comment. A `\` at the end of
a line joins the next one. Blank lines are dropped; spaces around keys
and fields are trimmed. Section names and keys are compared without
case. A DOS end-of-file character (1Ah) ends the file.

### 2.2 Fields

A field is unquoted first (`"` pairs removed, `""` inside quotes is one
`"`), then substituted (2.3): the text a `[Strings]` entry brings in
stays as it is, commas and quotes included.

### 2.3 Substitution

`%name%` is the `[Strings]` entry `name` (unquoted); else, when `name`
is a number, the path of that logical disk id (when a `\` follows, the
path's own trailing one is dropped); `%%` is `%`. Anything else is left
as written. Substitution happens when a field is read, so disk ids set
with `CtlSetLddPath` after `IpOpen` count.

### 2.4 Logical disk ids

Predefined, from the Windows directory W (no trailing `\` but on a
root): 10, 25, 26, 28 = W; 11, 14, 15 = W\SYSTEM; 12 = W\SYSTEM\IOSUBSYS;
13 = W\COMMAND; 17 = W\INF; 18 = W\HELP; 20 = W\FONTS; 21 =
W\SYSTEM\VIEWERS; 22 = W\SYSTEM\VMM32; 23 = W\SYSTEM\COLOR; 2 = W\TEMP;
24, 30, 31 = the root of W's drive. 1 (the source path) has a value
only when the caller sets it. `CtlSetLddPath` sets any id (up to 64,
our choice).

`ADVPACK.DLL`, which programs bring for their INF files, sets ids of its own
from the section that `CustomDestination` names, for example
`49000,49001=ProgramFilesDir,5` with
`HKLM,"Software\Microsoft\Windows\CurrentVersion","ProgramFilesDir","","%24%\%PROGRAMFILES%"`.
It takes the registry's value only when that folder exists, else the last
field. So the system disk has `C:\Program Files\Common Files` from the start.
Without it DirectX Media, whose `mswmp.inf` does not define `PROGRAMFILES`,
put Windows Media Player into `C:\%PROGRAMFILES%`. With the folder, the same
INF (SE's `ADVPACK.DLL` on both systems, on QEMU) gives the paths of Windows
98 SE.

## 3. GenInstall

`GenInstall(hinf, section, flags)` carries out the install section's
directives; each names one or more sections, comma separated:

| flag | directives |
|---|---|
| 01h `GENINSTALL_DO_FILES` | `CopyFiles`, `RenFiles`, `DelFiles` |
| 02h `GENINSTALL_DO_INI` | `UpdateInis` |
| 04h `GENINSTALL_DO_REG` | `DelReg`, then `AddReg` |

`UpdateIniFields` (02h), `Ini2Reg` (08h), `UpdateCfgSys` and
`UpdateAutoBat` (10h) and `LogConfig` (20h) are logged as not handled.
A missing install section is `ERR_IP_SECT_NOT_FOUND`.

### 3.1 Files

The destination directory of a file section is `[DestinationDirs]`
`section = ldid[, subdirectory]`, else its `DefaultDestDir`, else LDID 10.
A source file is in the LDID 1 path when the caller set it, else next
to the INF; `[SourceDisksFiles]` `file = disk, subdirectory` adds a
subdirectory.

- `CopyFiles` lines: `destination name, source name, temporary name,
  flags` (the source defaults to the destination name); `@file` copies
  one file to `DefaultDestDir`. Flags (`COPYFLG_*`): 04h no version
  check; 10h never replace a file that is there; 20h, 40h only replace
  an older file (40h: not one of the same version either); 400h only
  replace a file that is there. Without 04h, a present file with a newer
  version than the source (`VS_FIXEDFILEINFO`) is kept (our choice:
  Windows 95 would ask). Missing directories are created. A file in use is
  replaced or deleted [at the next start](wininit.md#how-entries-get-there).
- `RenFiles` lines: `new name, old name`. `DelFiles` lines: `name`.

With the copy queue open (`VcpOpen`), this work waits for `VcpClose`;
otherwise it is done at once. `VcpClose(flags, ...)` does the queued
copies when flags has `VCPFL_COPY` (02h), deletions with
`VCPFL_DELETE` (08h), renames with `VCPFL_RENAME` (10h), and drops the
rest. Only one queue is open at a time (`ERR_VCP_BUSY`).

SETUPX reports an overlong file path to GenInstall before enqueuing
the operation. This includes paths assembled from a directory and a
name that each fit separately. A truncated path can name another file.

For `CopyFiles`, `DelFiles` and `RenFiles` we reject wildcards in any
source or destination path when the operation runs. Each queue entry
names a single file. For `RenFiles` we keep an existing destination aside until the replacement
has been flushed. On failure we restore it and report `ERR_VCP_IOFAIL`
through `GenInstall` or, for queued work, `VcpClose`. A full queue reports
`ERR_VCP_QUEUEFULL` to `GenInstall`. These are win98rw choices.

### 3.2 Registry

`AddReg` lines: `root, subkey, value name, flags, value...`. Roots:
`HKLM`, `HKCU`, `HKCR`, `HKU` (and the long names); `HKR` has no meaning
outside a device install and is logged. The key is created; a line
with no value name and no flags only creates it. Flags: 0 a string
(`REG_SZ`), 1 binary (each further field one hexadecimal byte), 2 keep a
value that is there, 4 delete the value, 10000h `REG_MULTI_SZ` (the
fields), 20000h `REG_EXPAND_SZ`, 10001h `REG_DWORD` (one number).

`DelReg` lines: `root, subkey[, value name]`: the value, or the key with
its subkeys.

### 3.3 INI files

`UpdateInis` lines: `file, section, old line, new line`. The file is in
the Windows directory unless it has a path. Lines are `key=value`: the
old one is removed when its value matches (`*` matches any), the new
one is written. A line with no key is logged as not handled.

## 4. What W95INF16 does with it (observed)

For each `ADVPACK` step: `IpOpen` of the INF, `IpGetProfileString`
`[Version] Signature` (compared with `lstrcmpi`),
`GenFormStrWithoutPlaceHolders`, `IpClose`. For the install:
`CtlSetLddPath` for the INF's custom destinations, `CtlGetLddPath(1)`,
`CtlSetLddPath(1, the unpack directory)`, `VcpOpen`, `GenInstall` with
`DO_FILES | DO_REGSRCPATH` (41h; 40h is not used, our choice), `VcpClose(1Ah)`, then `GenInstall`
with the INI and registry flags (3Eh), `IpClose`.

## 5. Device installation

### 5.1 Device information

`DEVICE_INFO`, 698 bytes, byte-packed (all fields fall on even offsets,
so 1- and 2-byte packing agree); `LPSTR` and list pointers are 16:16,
`HKEY` and `HWND`-sized fields as in Win16 (`HKEY` a DWORD, `HWND` a
WORD):

| offset | field |
|-------:|-------|
| 0 | `WORD cbSize` (698) |
| 2 | `lpNextDi` |
| 6 | `char szDescription[256]` (`LINE_LEN`) |
| 262 | `DWORD dnDevnode` |
| 266 | `HKEY hRegKey` (`HKEY_LOCAL_MACHINE`, 80000002h) |
| 270 | `char szRegSubkey[256]` (`MAX_DEVNODE_ID_LEN`): `Enum\<enumerator>\<device>\<instance>` |
| 526 | `char szClassName[32]` |
| 558 | `DWORD Flags` |
| 562 | `HWND hwndParent` |
| 564 | `lpCompatDrvList`, 568 `lpClassDrvList`, 572 `lpSelectedDriver` |
| 576 | `ATOM atDriverPath`, 578 `atTempInfFile` |
| 580 | four `HINSTANCE`s, 588 four `FARPROC`s (class installer, property page providers) |
| 604 | `dwSetupReserved`, `dwClassInstallReserved`, `gicpGenInstallCallBack`, `gicplParam` |
| 620 | `WORD InfType`, 622 `hinstPrivateProblemHandler`, 624 `fpPrivateProblemHandler` |
| 628 | `lpClassInstallParams`, 632 `lpdiChildList`, 636 `DWORD dwFlagsEx` |
| 640 | `lpCompatDrvInfoList`, 644 `lpClassDrvInfoList`, 648 `char szClassGUID[50]` |

`DiGetClassDevs` walks `HKLM\Enum\*\*\*` and gives every instance
whose `Class` value is the class (any class with no class name), with
its `DeviceDesc`; `DiGetClassDevsEx` the same below one enumerator.
`DIGCF_PRESENT` and `DIGCF_PROFILE` are not told apart: every installed
device is given (our choice; win98rw keeps no list of present devnodes
that SETUPX could ask). `dnDevnode` is 0. Each `DEVICE_INFO` is a block
of its own with a selector of its own.

### 5.2 Driver lists

`DRIVER_NODE`, 44 bytes: `lpNextDN` (0), `WORD Rank` (4), `WORD
InfType` (6, 0 = text), `WORD InfDate` (8), `lpszDescription` (10),
`lpszSectionName` (14), `ATOM atInfFileName` (18, the INF's full path),
`atMfgName` (20), `atProviderName` (22), `DWORD Flags` (24),
`dwPrivateData` (28), `lpszDrvDescription` (32), `lpszHardwareID` (36,
the model's hardware id), `lpszCompatIDs` (40, its compatible ids,
comma-separated).

Which INFs: with `atDriverPath` naming a file, that INF; naming a
directory, its `*.INF`; otherwise (and without `DI_ENUMSINGLEINF`) the
INF directory (LDID 17) and its `OTHER` subdirectory. Each model line of
each `[Manufacturer]` section becomes a node.

- Class list: the models of INFs whose `[Version] Class` is the device's
  class; rank 0.
- Compatible list: the models that share an id with the device. The
  device's ids are its Enum key's `HardwareID` then `CompatibleIDs`
  (comma-separated); without them the id in the key's name. Rank, as
  Windows 98 ranks (the same order DRVINST's matcher uses): a model's
  hardware id is `0 + n`, a model's compatible id `1000h + n`, where n is
  the position of the matching id in the device's list.

A list is one block (up to 200 nodes and 32 KiB of strings, our
choice), so `DiDestroyDriverNodeList` frees the whole list. The builders
set `DI_DIDCOMPAT` (10h) / `DI_DIDCLASS` (20h); with no models the list
is null and the result `OK`.

### 5.3 The class installer

Class installer DLLs are not loaded. `DiCallClassInstaller` does the
default action of the function itself:

| function | value | action |
|----------|------:|--------|
| `DIF_SELECTDEVICE` | 1 | no dialog: as `DIF_SELECTBESTCOMPATDRV` |
| `DIF_INSTALLDEVICE` | 2 | `DiInstallDevice` |
| `DIF_REMOVE` | 5 | `DiRemoveDevice` |
| `DIF_SELECTBESTCOMPATDRV` | 17h | builds the compatible list if not built, `lpSelectedDriver` = the node with the lowest rank (`ERR_DI_NO_INF` with none) |
| others | | `OK`, nothing done |

`DiInstallDevice` installs the selected driver (the best compatible one
when none is selected) with `DRVINST.EXE` from the Windows directory:
`DRVINST /Q /I <key below HKLM\Enum> /M <install section> <INF>`, the
Win16 lock dropped while it runs. Its exit code 0 is `OK` (and sets
`DI_NEEDRESTART`), 1 `ERR_DI_BAD_INF`, 2 (source files missing)
`ERR_DI_NOFILECOPY` unless `DI_NOFILECOPY` is set; a missing DRVINST
`ERR_DI_API_ERROR`. `DiRemoveDevice` is `DRVINST /Q /R <key>`.

### 5.4 Where the values come from

The DDK pages give the names of the `DI_*`, `DIF_*` and `DIGCF_*`
constants in the same order as the Windows NT `setupapi.h`, which
carried the Windows 95 device installer's interface over; we take the
`setupapi.h` values for the ones we use (`DI_DIDCOMPAT` 10h,
`DI_DIDCLASS` 20h, `DI_NEEDRESTART` 80h, `DI_ENUMSINGLEINF` 10000h,
`DI_NOFILECOPY` 1000000h, the `DIF_*` above). `DIGCF_*` are not looked
at (section 5.1).

## 6. InstallHinfSection

`InstallHinfSection(hwnd, hinst, "section flags file.inf", show)`: the
INF (a bare name from the INF directory), LDID 1 = its directory unless
set, then `GenInstall` of the section with every flag. The reboot flags
(`HOW_*`, 128 for an INF of one's own) are not acted on. What `RUNDLL
setupx.dll,InstallHinfSection` runs.

## 7. Registry functions (SUReg*)

The Win32 registry functions with 16:16 pointers: a DWORD `HKEY`
(`HKEY_LOCAL_MACHINE` 80000002h) and a `LONG` result in `DX:AX`. Wine's
spec gives `SURegOpenKey` a WORD key, which callers do not push: the
layouts below are what third-party 16-bit callers in the driver pack push
before each call (`HKEY` as two words, pointers as segment and offset,
the reserved pointer as two zero words) and test after it (`DX:AX`);
`tools/w16spec.py` carries them as corrections to Wine's table.

| ordinal | function | argument bytes |
|--------:|----------|---:|
| 39 | `SURegCloseKey(hkey)` | 4 |
| 40 | `SURegCreateKey(hkey, LPCSTR sub, HKEY FAR *)` | 12 |
| 41 | `SURegDeleteKey(hkey, LPCSTR sub)` | 8 |
| 42 | `SURegDeleteValue(hkey, LPCSTR name)` | 8 |
| 43 | `SURegEnumKey(hkey, DWORD index, LPSTR, DWORD size)` | 16 |
| 44 | `SURegEnumValue(hkey, DWORD index, LPSTR name, LPDWORD cbName, LPDWORD reserved, LPDWORD type, LPBYTE data, LPDWORD cbData)` | 32 |
| 45 | `SURegFlush()` | 0 (nothing to do: our registry writes through) |
| 46 | `SURegInit()` | 0 |
| 47 | `SURegOpenKey(hkey, LPCSTR sub, HKEY FAR *)` | 12 |
| 48 | `SURegQueryValue(hkey, LPCSTR sub, LPSTR, LONG FAR *)` | 16 |
| 50 | `SURegQueryValueEx(hkey, LPCSTR name, LPDWORD reserved, LPDWORD type, LPBYTE data, LPDWORD cbData)` | 24 |
| 51 | `SURegSetValue(hkey, LPCSTR sub, DWORD type, LPCSTR data, DWORD cb)` | 20 |
| 53 | `SURegSetValueEx(hkey, LPCSTR name, DWORD reserved, DWORD type, const BYTE *data, DWORD cb)` | 24 |

`SURegQueryValue16`, `SURegSetValue16` (49, 52) and the hive functions
(54-56) stay stubs: no caller in the pack.
