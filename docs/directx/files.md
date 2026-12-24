# DirectX identity: files, versions, registry

What a program sees of DirectX before it calls any of it: the version in
the registry, the files and their version resources, the COM classes.
Observed on the reference image (Windows 98 SE QuickInstall micro with
DirectX 8.1b, see [../BENCH.md](../BENCH.md#the-reference-image)) by reading its
registry hive as data and the version resources of its files from the
outside ([../CLEANROOM.md](../CLEANROOM.md)); the files themselves are
not kept anywhere. Then what win98rw reports.

## The reference image

`HKLM\Software\Microsoft\DirectX` holds:

| Value | Type | Data |
|---|---|---|
| `Version` | REG_SZ | `4.08.01.0901` (DirectX 8.1b) |
| `RC` | REG_SZ | `7` |
| `command` | REG_DWORD | 0 |

There is no `InstalledVersion` value on this image. The DirectX 9
installers write it as 8 bytes (major in byte 3, minor in byte 7), and
programs written for DirectX 9 read it, so win98rw has it too.

Other keys DirectX 8.1 creates (key names; values listed where programs
read them):

- `Software\Microsoft\DirectDraw` with `Compatibility\<game>` subkeys
  (`Name`, `ID`, `Flags`): per-game workarounds of the original runtime.
- `Software\Microsoft\Direct3D` (`LoadDebugRuntime`), `Drivers\Ramp
  Emulation`, `RGB Emulation`, `Direct3D HAL` (`Base`, `Description`,
  `GUID`), `DX6TextureEnumInclusionList`.
- `Software\Microsoft\DirectPlay`: `Service Providers` (serial, modem,
  TCP/IP, IPX: `Guid`, `Path`, `DescriptionA/W`), `Applications`,
  `Services`, `VOICE`, `Compatibility`.
- `Software\Microsoft\DirectPlay8\Service Providers` (IPX, TCP/IP, modem,
  serial: `Friendly Name`, `GUID`).
- `Software\Microsoft\DirectInput\Compatibility`, `Software\Microsoft\
  DirectMusic` (`GMFilePath`, `SoftwareSynths`).

COM classes with `InprocServer32` in the hive before the first boot
(file names without a path, `ThreadingModel` `Both`):

| Class | CLSID | Server |
|---|---|---|
| DirectDraw Object | `{D7B70EE0-4340-11CF-B063-0020AFC2CD35}` | `ddraw.dll` |
| DirectDraw7 Object | `{3C305196-50DB-11D3-9CFE-00C04FD930C5}` | `ddraw.dll` |
| DirectDraw Clipper Object | `{593817A0-7DB3-11CF-A2DE-00AA00B93356}` | `ddraw.dll` |
| DirectSound Object | `{47D4D946-62E8-11CF-93BC-444553540000}` | `dsound.dll` |
| DirectSound 8.0 Object | `{3901CC3F-84B5-4FA4-BA35-AA8172B8A09B}` | `dsound.dll` |
| DirectSoundCapture Object, 8.0 | `{B0210780-89CD-11D0-AF08-00A0C925CD16}`, `{E4BCAC13-7F99-4908-9A8E-74E3BF24B6E1}` | `dsound.dll` |
| DirectSoundFullDuplex Object | `{FEA4300C-7959-4147-B26A-2377B9E7A91D}` | `dsound.dll` |
| DirectSoundBufferConfig Object | `{B2F586D4-5558-49D1-A07B-3249DBBB33C2}` | `dsound.dll` |
| DirectPlay Object | `{D1EB6D20-8923-11D0-9D97-00A0C90A43CB}` | `dplayx.dll` |
| DirectPlayLobby Object | `{2FE8F810-B2A5-11D0-A787-0000F803ABFC}` | `dplayx.dll` |
| Direct3DRM | `{4516EC41-8F20-11D0-9B6D-0000C0781BC3}` | `d3drm.dll` |
| DirectXFile Object | `{4516EC43-8F20-11D0-9B6D-0000C0781BC3}` | `d3dxof.dll` |

The DirectShow classes (`QUARTZ.DLL`, `DEVENUM.DLL`, `AMSTREAM.DLL`)
are registered with full paths (`C:\WINDOWS\SYSTEM\QUARTZ.DLL`).
DirectInput, DirectMusic and DirectPlay 8 classes are not in that hive
(the image registers them later or not at all; to be checked after the
first boot).

Files in `C:\WINDOWS\SYSTEM` and their file versions:

| Version | Files |
|---|---|
| 4.08.01.0901 | `D3D8.DLL` |
| 4.08.01.0881 | `DDRAW.DLL`, `D3DIM700.DLL`, `DSOUND.DLL`, `DINPUT.DLL`, `DINPUT8.DLL`, `DPLAYX.DLL`, `DPMODEMX.DLL`, `DPWSOCKX.DLL`, `DPNET.DLL`, `DPNADDR.DLL`, `DPNLOBBY.DLL`, `DPNHPAST.DLL`, `DPNHUPNP.DLL`, `DPNMODEM.DLL`, `DPNWSOCK.DLL`, `DPVOICE.DLL`, `DPVACM.DLL`, `DPVVOX.DLL`, `DMUSIC.DLL`, `DMIME.DLL`, `DMLOADER.DLL`, `DMSYNTH.DLL`, `DMSTYLE.DLL`, `DMBAND.DLL`, `DMCOMPOS.DLL`, `DMSCRIPT.DLL`, `DSWAVE.DLL` |
| 4.08.00.0400 | `DSOUND3D.DLL`, `DMUSIC32.DLL` |
| 4.07.00.0700 | `D3DIM.DLL`, `D3DRAMP.DLL`, `DDRAW16.DLL` (DirectX 7 parts kept) |
| 4.06.02.0436 | `D3DRM.DLL`, `D3DXOF.DLL`, `D3DPMESH.DLL` |
| 6.03.01.0881 | `QUARTZ.DLL`, `DEVENUM.DLL`, `AMSTREAM.DLL` |

So the registry's `Version` and the files' versions differ (8.1b updated
only `D3D8.DLL`); programs that check compare with the registry value or
with `DDRAW.DLL`'s version. There is no `DSETUP.DLL` in the system
directory: installers bring their own.

## What win98rw reports

`w32/directx/DIRECTX.INF`, installed with `DRVINST /S DefaultInstall`
(`scripts/mkimages.sh` for the test disks, `scripts/mksystem.sh` for the
system disk):

- `Version` = `4.09.00.0904` and `InstalledVersion` = `00 00 00 09 00 00
  00 00`, DirectX 9.0c, because there is a Direct3D 9. DirectX
  8.1 would be `4.08.01.0810`, 8.1b `4.08.01.0901`.
- The keys `DirectDraw`, `Direct3D`, `DirectSound`, `DirectInput`,
  `DirectPlay\Service Providers`, `DirectPlay\Applications`,
  `DirectPlay8\Service Providers`, all empty: no compatibility entries,
  no network service providers.
- The classes our DLLs serve: the three DirectDraw classes, DirectSound
  and DirectSound 8, DirectSoundCapture and DirectSoundCapture 8, the
  nine DirectSound effects (`dsdmo.dll`, also listed under
  `DirectShow\MediaObjects` and the audio effects category), DirectInput and DirectInputDevice (`dinput.dll`),
  DirectInput8 and DirectInputDevice8 (`dinput8.dll`), DirectPlay and DirectPlayLobby (`dplayx.dll`),
  DirectPlay8 client, server and peer (`dpnet.dll`), the `.X` file
  object (`d3dxof.dll`), DirectShow's filter graphs and filter mapper
  (`quartz.dll`) and the multimedia stream (`amstream.dll`).
  Direct3DRM's class is not there: its DLL gives the object only through
  `Direct3DRMCreate`.

Every DirectX DLL of ours carries a version resource built from
`w32/lib/dxver.rc`: file and product version 4.09.00.0904, `QUARTZ.DLL`
and `AMSTREAM.DLL` 6.05.01.0904 as in DirectX 9. Setups that carry an
older DirectX or DirectX Media compare these numbers and keep ours.

`DSETUP.DLL` (6E000000h): `DirectXSetup` installs nothing and returns
success; `DirectXSetupGetVersion` gives 0x00040009 and 0x00000904.
`DPLAYX.DLL` (6E100000h), `DPLAY.DLL` (6E200000h, forwards to DPLAYX),
`DPNET.DLL` (6E300000h): objects can be made, enumerations list no
service providers, nothing can connect, nobody is lobbied. `COMTEST`
checks all of it in CI.
