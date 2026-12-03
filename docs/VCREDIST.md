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
  `OLEPRO32.DLL`, `ASYCFILT.DLL`, `COMCAT.DLL`, `STDOLE2.TLB` and
  `COMCTL32.DLL` 5.80. On win98rw it would replace our `MSVCRT.DLL`,
  `OLEAUT32.DLL` and `COMCTL32.DLL` with Microsoft's. Keep a copy of the
  image before you run it.
- The 2005 packages are self-extracting archives around a Windows
  Installer package (`vcredist.msi`) and need Windows Installer 2.0 or
  later: run `MSI20\INSTMSIA.EXE` first. On Windows 98 the 2005 runtime
  goes into the system folder (there is no side-by-side store). Silent
  install of the SP1 package, from Microsoft's notes:
  `VCREDIST.EXE /q:a /c:"VCREDI~3.EXE /q:a /c:""msiexec /i vcredist.msi /qn"" "`.

## Licence

These are Microsoft's files under Microsoft's licence terms, which each
installer shows when it starts. They are not part of win98rw, are not
stored in this repository, and are not in the images CI publishes (CI
never sets `VCREDIST`). Microsoft allows the run-time packages to be
passed on only unchanged and together with a program that needs them, so
an image built with `VCREDIST=1` is for your own testing: do not publish
it. See [THIRD_PARTY.md](../THIRD_PARTY.md).
