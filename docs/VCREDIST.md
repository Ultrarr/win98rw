# Visual C++ runtime installers (opt-in)

Many programs of the Windows 98 era were built with Microsoft Visual C++
and need its runtime DLLs: `MSVCP60.DLL` and `MFC42.DLL` (Visual C++ 6.0),
`MSVCR80.DLL`, `MSVCP80.DLL` and `MFC80.DLL` (Visual C++ 2005). win98rw
has its own `MSVCRT.DLL`; it does not reimplement the C++ and MFC
libraries. To test programs that need them, the build can put Microsoft's
own installers on the system disk:

    make system VCREDIST=1

`build/system.img` then has `C:\VCREDIST\` with one folder per installer
and a `README.TXT` that says which to run in which order. The installers
are not run by the build; you start the one a program needs, read
Microsoft's licence, and accept it or not.

## What is fetched

The list, with the URL and the SHA-256 of each file, is
[`scripts/vcredist.list`](../scripts/vcredist.list).

| Name | Installer | Version | Source |
|---|---|---|---|
| `VC2005` | Visual C++ 2005 SP1 Redistributable, MFC security update (KB2538242) | 8.0.50727.6195 | Microsoft Download Center |
| `VC2005S1` | Visual C++ 2005 SP1 Redistributable | 8.0.50727.762 | Internet Archive copy of the Download Center file |
| `VC2005R` | Visual C++ 2005 Redistributable, the release that lists Windows 98 and Me | 8.0.50727.42 | Internet Archive copy |
| `VC6` | Visual C++ 6.0 SP4 run-time components, `VC6RedistSetup_enu.exe` (KB259403) | 6.0.8797 (`MSVCRT.DLL`) | Internet Archive copy |
| `MSI20` | Windows Installer 2.0 for Windows 95, 98 and Me, `InstMsiA.exe` | 2.0 | Internet Archive copy |

Microsoft removed all but the first from its Download Center. The
Internet Archive keeps the files as they were served from
`download.microsoft.com`; the URLs ask for them unchanged (`id_`), and the
archived 2005 files match the SHA-1 sums Microsoft published for them.

Not in the list:

- Visual C++ .NET 2002 and 2003 never had a Microsoft installer for their
  runtime: programs built with them carry `MSVCR70.DLL`/`MSVCR71.DLL`
  (and `MFC70`/`MFC71`) in their own folder.
- Visual C++ 2008 and later do not support Windows 98.

## Options

- `VCREDIST=1` takes all of them; `VCREDIST=VC6,VC2005` (names from the
  list) only those.
- `VCREDIST_DIR` (default `build/vcredist`) keeps the downloads as
  `<name>/<file>`. A file you put there yourself is used if its SHA-256
  matches, so a machine that cannot reach the URLs can still build.
- A download that does not match its sum is refused, and the build goes
  on without it (`vcredist:` lines in the build output say what is
  missing).

## What the installers do

- `VC6RED.EXE` unpacks `VCREDIST.EXE`, which installs into the system
  folder the newer of its own and the present copies of `MSVCRT.DLL`,
  `MSVCP60.DLL`, `MSVCIRT.DLL`, `MFC42.DLL`, `ATL.DLL`, `OLEAUT32.DLL`,
  `OLEPRO32.DLL`, `ASYCFILT.DLL`, `COMCAT.DLL` and `STDOLE2.TLB`, then
  runs `50COMUPD.EXE` for `COMCTL32.DLL` 5.80, and registers `ATL.DLL`,
  `MFC42.DLL` and the OLE DLLs with `REGSVR32` at the next start
  (`RunOnce`). Its INF engine is `ADVPACK.DLL`, which on Windows 9x works
  through `W95INF32.DLL`, a flat thunk to the 16-bit `W95INF16.DLL` and
  `SETUPX.DLL`.
- The 2005 packages are self-extracting archives around a Windows
  Installer package (`vcredist.msi`) and need Windows Installer 2.0 or
  later: run `MSI20\INSTMSIA.EXE` first. On Windows 98 the 2005 package
  puts its assemblies into `C:\WINDOWS\WinSxS` (with their manifests and
  policies) and copies the DLLs into the system folder too, since
  Windows 98 has no side-by-side loader. Silent install of the SP1
  package, from Microsoft's notes:
  `VCREDIST.EXE /q:a /c:"VCREDI~3.EXE /q:a /c:""msiexec /i vcredist.msi /qn"" "`.

## Status on win98rw

Tried on a Pentium MMX with 64 MiB (QEMU), from a fresh system disk:

| Installer | Result |
|---|---|
| `MSI20\INSTMSIA.EXE` | Installs. Windows Installer 2.0 (`MSI.DLL`, `MSIEXEC.EXE`, `MSIHND.DLL`, `CABINET.DLL`, `RICHED20.DLL`, `USP10.DLL`, `SHFOLDER.DLL` and the rest) lands in `C:\WINDOWS\SYSTEM`; it creates the shell folders (`Application Data`, `Start Menu`, ...) in `C:\WINDOWS`. |
| `VC2005R\VCREDIST.EXE` | Installs. `MSVCR80.DLL`, `MSVCP80.DLL`, `MSVCM80.DLL`, `ATL80.DLL`, `MFC80*.DLL` in the system folder and in `WinSxS`. |
| `VC6\VC6RED.EXE` | Installs. The inner `VCREDIST.EXE` goes the Windows 98 way (`ADVPACK.DLL` -> `W95INF32.DLL` -> flat thunk -> `W95INF16.DLL` -> SETUPX): it copies its ten files to `C:\WINDOWS\SYSTEM`, registers `ATL.DLL` (its type library) and `MFC42.DLL`, writes its `RunOnce` entries and asks to restart. `50COMUPD.EXE` finds no `COMCTL32.DLL` in the system folder and changes nothing (ours in `C:\WINDOWS` stays). After the restart the shell runs the five `regsvr32 /s` entries, which all succeed ([REGSVR32.md](REGSVR32.md)). |

What the installers needed from win98rw: Windows Installer's own imports
(`RPCRT4.DLL`, `IMM32.DLL`, `NTDLL.DLL`, security and service calls of
`ADVAPI32.DLL` that answer as on Windows 98), structured storage
(compound files) in `OLE32.DLL`, the animation control of `COMCTL32.DLL`
(IExpress's progress dialog), 64 KiB aligned `VirtualAlloc`, `*` matching
names with an extension, the system folder in the program search, and
long file names on the kernel's drives (`WinSxS` and its manifests);
for the Visual C++ 6.0 package, thunk compiler flat thunks and the
16-bit SETUPX ([cleanroom/win16-thunks.md](cleanroom/win16-thunks.md),
[cleanroom/setupx.md](cleanroom/setupx.md)) and `FlushInstructionCache`.

win98rw's own `MSVCRT.DLL`, `OLEAUT32.DLL` and `COMCTL32.DLL` are in
`C:\WINDOWS`, which the loader searches before the system folder: copies
an installer puts into `C:\WINDOWS\SYSTEM` do not replace them for
programs elsewhere.

## Drivers that need it

Some drivers of the driver pack ([DRIVERPACK.md](DRIVERPACK.md)) bring
control panel pages or helpers built with Visual C++ 6.0 that import
`MFC42.DLL` and `OLEPRO32.DLL` (ten files: Rendition, SiS, XGI, Trident,
ATI). win98rw has no MFC of its own and will not get one; the DLLs come
from `VC6\VC6RED.EXE`. DRVINST looks at the imports of every PE file it
copies, and when one needs a Visual C++ runtime DLL that is not in the
system folder yet it says which and which installer has it:

```
  SISCPL.DLL needs MFC42.DLL (Microsoft Visual C++ runtime)
    install C:\VCREDIST\VC6\VC6RED.EXE from a system disk made with VCREDIST=1
```

The driver itself is installed either way; only those pages do not open
until the runtime is there. The checked names: `MFC42.DLL`,
`MSVCP60.DLL`, `MSVCIRT.DLL`, `ATL.DLL`, `OLEPRO32.DLL` (VC6) and
`MSVCR80.DLL`, `MSVCP80.DLL`, `MFC80.DLL`, `ATL80.DLL` (VC2005). The
compatibility survey ([DRIVERPACK-SURVEY.md](DRIVERPACK-SURVEY.md))
counts these as present and lists who needs them. Host test:
`tests/drivers/rttest.sh` (`make hosttest`).

## Licence

These are Microsoft's files under Microsoft's licence terms, which each
installer shows when it starts. They are not part of win98rw, are not
stored in this repository, and are not in the images CI publishes (CI
never sets `VCREDIST`). Microsoft allows the run-time packages to be
passed on only unchanged and together with a program that needs them, so
an image built with `VCREDIST=1` is for your own testing: do not publish
it. See [THIRD_PARTY.md](../THIRD_PARTY.md).
