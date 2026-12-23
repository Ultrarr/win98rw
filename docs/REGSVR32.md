# Registering COM servers: REGSVR32, Run and RunOnce

How installers finish their work on win98rw: they register COM servers
(DLLs and OCXs that write their own registry entries), often after a
restart through the `RunOnce` registry key, as the Visual C++ 6.0
run-time installer does ([VCREDIST.md](VCREDIST.md)).

## REGSVR32.EXE

`C:\WINDOWS\SYSTEM\REGSVR32.EXE` (`w32/regsvr32/regsvr32.c`), where
installers name it:

    regsvr32 [/u] [/s] [/n] [/i[:cmdline]] [/c] dllname...

| switch | |
|---|---|
| (none) | load the DLL and call its `DllRegisterServer` |
| `/u` | `DllUnregisterServer` instead |
| `/i[:cmdline]` | also call `DllInstall(TRUE, cmdline)` (with `/u`: `DllInstall(FALSE, ...)`) |
| `/n` | with `/i`: leave out `DllRegisterServer` |
| `/s` | no message boxes (the messages still go to the debug output) |
| `/c` | accepted, ignored |

OLE is initialised around the calls (`OleInitialize`). The exit code is 0
when every DLL succeeded, else that of the last failure: 3 the DLL did
not load, 4 it has no such entry point, 5 the entry point returned a
failure.

## Run and RunOnce

The shell (`shell/shell.c`) starts the programs listed under
`Software\Microsoft\Windows\CurrentVersion`:

| key | when |
|---|---|
| `HKLM\...\RunOnce` | before the desktop appears; one after the other, each waited for |
| `HKLM\...\Run` | once the desktop is up, without waiting |
| `HKCU\...\Run` | the same |
| `HKCU\...\RunOnce` | the desktop stays responsive while the shell tracks entries with `!` |

Ordinary `RunOnce` entries are deleted before launch. For names starting
with `!`, the shell keeps the entry if the program cannot start and
continues with the other entries. Once the process exits, regardless of
its exit code, the shell deletes the entry if its command is unchanged.
For HKCU this happens while the shell is running. `REG_EXPAND_SZ` values have
their environment variables expanded. A program is started in its own
directory. `SHELL /T` (the test run) runs none of them. The `[Startup]`
section of `SHELL.INI` runs after `Run`.

## Our DLLs and the system folder's copies

Installers copy Microsoft's versions of `MSVCRT.DLL`, `OLEAUT32.DLL`,
`COMCTL32.DLL` and others into `C:\WINDOWS\SYSTEM`. Ours are in
`C:\WINDOWS`, and KERNEL32 keeps using them:

- A DLL named without a path is looked for in the program's folder, the
  current one, `C:\WINDOWS`, `C:\WINDOWS\SYSTEM` and `PATH`. The names
  that Windows 98 always takes from the system (KERNEL32, OLE32, VERSION
  and others) skip the first two. A program that is itself in
  `C:\WINDOWS\SYSTEM` (`REGSVR32`, installers' helpers), or has it as its
  current folder, does not look there first.
- A DLL named with a path into `C:\WINDOWS\SYSTEM` (as in
  `regsvr32 C:\WINDOWS\SYSTEM\oleaut32.dll`) is ours when `C:\WINDOWS`
  has one by that name. Programs (`.EXE`) are not redirected.
- A DLL already loaded is found by its name when no path is given. With a
  path only that very file will do
  ([DLLs of the same name](testing/win32.md#dlls-of-the-same-name)).

Our `OLEAUT32.DLL` has `DllRegisterServer` and `DllUnregisterServer`
that succeed and write nothing.
