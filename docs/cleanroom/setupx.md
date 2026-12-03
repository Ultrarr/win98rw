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
| 61 | `DWORD suErrorToIds(WORD value, WORD class)` | the string resource of an error message: 0, we have none |
| 101 | `RETERR GenInstall(HINF, LPCSTR section, WORD flags)` | section 3 |
| 103 | `void GenFormStrWithoutPlaceHolders(LPSTR dst, LPCSTR src, HINF)` | `src` with `%...%` substituted (section 2.3) |
| 200 | `RETERR VcpOpen(VIFPROC, LPARAM)` | open the copy queue |
| 201 | `RETERR VcpClose(WORD flags, LPCSTR backupDir)` | do the queued work, close the queue |
| 210 | `RETERR IpGetProfileString(HINF, LPCSTR section, LPCSTR key, LPSTR buf, int size)` | the line's fields (unquoted, substituted) joined by commas |
| 213 | `LRESULT vcpUICallbackProc(LPVOID, UINT msg, WPARAM, LPARAM, LPARAM ref)` | the queue's default user interface: we show none and answer `VCPN_OK` (0) |
| 508 | `RETERR CtlSetLddPath(LOGDISKID, LPSTR path)` | set (or add) a logical disk id's path |

Error codes used: `ERR_IP_INVALID_FILENAME` 101, `ERR_IP_ALLOC_ERR` 102,
`ERR_IP_OUT_OF_HANDLES` 104, `ERR_IP_INF_NOT_FOUND` 105,
`ERR_IP_INVALID_HINF` 107, `ERR_IP_SECT_NOT_FOUND` 109,
`ERR_IP_LINE_NOT_FOUND` 112, `ERR_VCP_IOFAIL` 301, `ERR_VCP_QUEUEFULL`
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
  Windows 95 would ask). Missing directories are created.
- `RenFiles` lines: `new name, old name`. `DelFiles` lines: `name`.

With the copy queue open (`VcpOpen`), this work waits for `VcpClose`;
otherwise it is done at once. `VcpClose(flags, ...)` does the queued
copies when flags has `VCPFL_COPY` (02h), deletions with
`VCPFL_DELETE` (08h), renames with `VCPFL_RENAME` (10h), and drops the
rest. Only one queue is open at a time (`ERR_VCP_BUSY`).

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
