# DirectX components, versions 1.0 to 9.0c

This is a map of what a Windows 95/98 program can ask for. It lists the
public interfaces only (from the SDK documentation and headers); how the
runtime reaches the hardware is in [driver-model.md](driver-model.md).

## 1. Releases

| Release | Date | Main additions | Shipped with |
|---|---|---|---|
| 1.0 ("Game SDK") | Sep 1995 | DirectDraw, DirectSound, DirectPlay; joystick through the extended `joyGetPosEx` | separate redistributable |
| 2.0, 2.0a | 1996 | Direct3D (immediate mode with execute buffers, retained mode), `IDirectDraw2`, DirectSound capture-less mixing improvements | Windows 95 OSR2 (2.0a) |
| 3.0, 3.0a, 3.0b | Sep 1996 | DirectInput (keyboard, mouse), DirectSound3D, `IDirectDrawSurface2`, `IDirectDraw2` everywhere | Windows NT 4.0 SP3 (3.0) |
| 4 | never released | - | - |
| 5.0, 5.1, 5.2 | Aug 1997 to 1998 | Direct3D `DrawPrimitive` (`IDirect3D2`, `IDirect3DDevice2`), `IDirectDrawSurface3`, DirectInput joystick devices and force feedback (`IDirectInput2`), DirectSound capture, DirectPlay 3 | Windows 98 (5.2) |
| 6.0, 6.1, 6.1a | Aug 1998, Feb 1999 | `IDirectDraw4`, `IDirectDrawSurface4`, `IDirect3D3`, `IDirect3DDevice3`, multitexturing, vertex buffers, bump mapping, texture compression (DXTn), stencil, W-buffer; DirectMusic (6.1) | Windows 98 SE (6.1a) |
| 7.0, 7.0a, 7.1 | Sep 1999 | `IDirectDraw7`, `IDirectDrawSurface7`, `IDirect3D7`, `IDirect3DDevice7` (no viewport objects, hardware transform and lighting), `IDirectInput7`, DirectSound hardware 3D voice management, DirectMusic 7 | Windows 2000 (7.0), Windows Me (7.1) |
| 8.0, 8.0a, 8.1 | Nov 2000, Nov 2001 | Direct3D 8 (DirectDraw no longer extended; vertex shaders 1.1, pixel shaders 1.0 to 1.4 in 8.1), `IDirectInput8` with action mapping, `IDirectSound8` with effects (DMOs), DirectPlay 8 and DirectPlay Voice, DirectShow moved into DirectX | - (8.1 is our reference image's runtime) |
| 9.0, 9.0a, 9.0b, 9.0c | Dec 2002 to Aug 2004, redistributables until about 2006 | Direct3D 9 (shader models 2.0 and 3.0), D3DX as separate versioned DLLs (`d3dx9_NN.dll`), no other new APIs for Windows 98 | The last redistributables that install on Windows 98/Me are from about 2006 **(verify)** |

The Windows 98 user can install any of these. A game asks either for an
interface (`QueryInterface` for `IID_IDirectDraw4`) or for the installed
version (registry, `DirectXSetupGetVersion`, file versions). We implement
the interfaces of 9.0c that Windows 98 has and report a version from
section 10.

## 2. COM rules that matter for DirectX

- Objects are created by **exported functions** (`DirectDrawCreate`,
  `DirectDrawCreateEx`, `DirectSoundCreate`, `DirectSoundCreate8`,
  `DirectInputCreateA`, `DirectInput8Create`, `Direct3DCreate8`,
  `Direct3DCreate9`, `DirectPlayCreate`, `DirectPlayLobbyCreateA`), or by
  `CoCreateInstance` with the CLSIDs registered under
  `HKCR\CLSID\{...}\InprocServer32` (`CLSID_DirectDraw`,
  `CLSID_DirectDraw7`, `CLSID_DirectSound`, `CLSID_DirectInput`,
  `CLSID_DirectMusic*`, `CLSID_FilterGraph`, ...). DirectMusic and
  DirectShow are created only through COM, so they need OLE32's
  `CoInitialize`/`CoCreateInstance` and `DllGetClassObject` in the DLL.
- Older interfaces are reached from newer ones and back through
  `QueryInterface`. On Windows 98, `IDirectDraw`, `IDirectDraw2` and
  `IDirectDraw4` are views of one object, `IDirectDraw7` is a separate
  object (created by `DirectDrawCreateEx`) with its own surfaces. Surfaces
  created from `IDirectDraw7` are `IDirectDrawSurface7` and do not give out
  the older surface interfaces in the same way **(verify with Wine's
  ddraw tests: ddraw1.c to ddraw7.c)**.
- Direct3D 1 to 7 is not a separate object: `IDirect3D`..`IDirect3D7` are
  obtained from the DirectDraw object with `QueryInterface`, and devices
  are created on a DirectDraw surface (`DDSCAPS_3DDEVICE`).
- `AddRef`/`Release` counts are observable and some games depend on the
  exact numbers returned. Wine's tests check these and are our reference.
- Most methods return `HRESULT`s from a fixed set (`DDERR_*`, `DSERR_*`,
  `DIERR_*`, `D3DERR_*`); games test for specific ones
  (`DDERR_SURFACELOST`, `DDERR_WASSTILLDRAWING`, `DSERR_BUFFERLOST`,
  `DIERR_INPUTLOST`, `D3DERR_DEVICELOST`) and react to them.
- Calls arrive from any thread the program creates. DirectDraw and
  DirectSound objects must be usable from a second thread (sound mixing
  threads, loading threads). `DDSCL_MULTITHREADED` and
  `D3DCREATE_MULTITHREADED` ask the runtime to serialise.

## 3. DirectDraw (1.0 to 7.0)

The 2D API and the surface manager under Direct3D 1 to 7.

**Entry points:** `DirectDrawCreate`, `DirectDrawCreateEx` (7),
`DirectDrawEnumerateA/W`, `DirectDrawEnumerateExA/W` (5+), and
`DirectDrawCreateClipper`.

**Interfaces:**

| Interface | Version | Notes |
|---|---|---|
| `IDirectDraw` | 1 | `SetCooperativeLevel`, `SetDisplayMode(w,h,bpp)`, `CreateSurface` (`DDSURFACEDESC`), `CreatePalette`, `CreateClipper`, `EnumDisplayModes`, `EnumSurfaces`, `GetCaps` (HAL and HEL caps), `WaitForVerticalBlank`, `FlipToGDISurface`, `RestoreDisplayMode` |
| `IDirectDraw2` | 2 | `SetDisplayMode` with refresh rate, `GetAvailableVidMem` |
| `IDirectDraw4` | 6 | `DDSURFACEDESC2`, `GetSurfaceFromDC`, `RestoreAllSurfaces`, `TestCooperativeLevel`, `GetDeviceIdentifier` |
| `IDirectDraw7` | 7 | `StartModeTest`, `EvaluateMode`, `DDSCAPS2` everywhere |
| `IDirectDrawSurface` to `IDirectDrawSurface7` | 1, 2, 3 (5), 4 (6), 7 | `Lock`/`Unlock`, `Blt`, `BltFast`, `Flip`, `GetDC`/`ReleaseDC`, `SetColorKey`, `SetPalette`, `SetClipper`, `GetAttachedSurface`, `AddAttachedSurface`, overlay calls (`UpdateOverlay`, `SetOverlayPosition`), `IsLost`/`Restore`; 2 adds `PageLock`; 3 adds `SetSurfaceDesc` (a surface on the program's memory); 4 adds private data and uniqueness values; 7 adds priority and LOD for managed textures |
| `IDirectDrawPalette` | 1 | 2, 4, 16, 256 entries, `DDPCAPS_ALLOW256`, attached to the primary in 8-bit modes |
| `IDirectDrawClipper` | 1 | a clip list or an `HWND` (follows the window's visible region) |
| `IDirectDrawColorControl` | 5 | brightness/contrast for overlays and the primary |
| `IDirectDrawGammaControl` | 6 **(verify)** | gamma ramps on the primary |
| `IDirectDrawVideoPort` | 5 | video capture ports; out of scope |

**Behaviour games rely on:**

- *Cooperative levels.* `DDSCL_NORMAL` (windowed: the primary is the whole
  desktop, the program clips to its window with a clipper) and
  `DDSCL_EXCLUSIVE | DDSCL_FULLSCREEN` (the program owns the display, may
  change the mode and flip). `DDSCL_ALLOWMODEX` allows the VGA Mode X
  modes (320x200, 320x240 planar, also 320x400 and 360x...) that many DX1
  to DX3 games use. `DDSCL_ALLOWREBOOT`, `DDSCL_NOWINDOWCHANGES`,
  `DDSCL_SETFOCUSWINDOW`/`SETDEVICEWINDOW` (multi-monitor, 6+;
  [rules](ddraw.md#focus-and-device-windows)),
  `DDSCL_FPUSETUP`/`FPUPRESERVE` (7: whether Direct3D may switch the FPU
  to single precision).
- *Display modes.* 320x200, 320x240, 640x400, 640x480, 800x600 and
  1024x768 at 8 bpp (palettized) and 16 bpp (RGB 565 or 555) are by far
  the most used; 24/32 bpp appear around DX6. `EnumDisplayModes` must list
  what the card can really do.
- *Primary and flipping chain.* A primary with `DDSCAPS_FLIP |
  DDSCAPS_COMPLEX` and `dwBackBufferCount` back buffers; `Flip` swaps the
  front and back (in video memory: a change of the display start address,
  usually at vertical blank), `DDFLIP_WAIT` waits while the previous flip is
  pending, otherwise `DDERR_WASSTILLDRAWING` comes back.
- *Lock.* Returns a pointer and pitch to the surface memory. For the
  primary in video memory this is the frame buffer itself. Programs write
  pixels directly and expect speed. On Windows 9x a lock of a video memory
  surface took the Win16 lock (no other GDI drawing while locked) unless
  the driver supported "aliased" locks **(verify)**; we have no Win16 lock
  and this is one of our speed gains.
- *Blt/BltFast.* Copies with source and destination colour keys, colour
  fills, stretching, mirroring, ROPs (only `SRCCOPY` is common), `DDBLT_WAIT`
  and the asynchronous variant.
- *Palettes.* In 8-bit full-screen modes the program owns all 256 entries;
  palette animation (`SetEntries` every frame) is common in DX1 to DX5
  games and must be fast and tear-free.
- *Lost surfaces.* When the program loses the display (Alt+Tab, a switch
  to a DOS box, a mode change by someone else) its video memory surfaces
  become lost; calls return `DDERR_SURFACELOST` until `Restore`.
- *GetDC.* GDI drawing onto a surface (text, dialog boxes in games). Our
  GDI32 must draw into any DirectDraw surface format.
- *System memory surfaces.* `DDSCAPS_SYSTEMMEMORY`; blits between system
  and video memory; the HEL does all operations the card does not.
- *Video memory size.* `GetAvailableVidMem` and the 1 MB cards: on the
  Libretto 20CT a 640x480x8 primary and one back buffer (600 KiB) fit,
  640x480x16 with a back buffer does not, so the back buffer falls back to
  system memory (an explicit `DDSCAPS_VIDEOMEMORY` request fails with
  `DDERR_OUTOFVIDEOMEMORY`).

## 4. Direct3D immediate mode 2 to 7

Reached from DirectDraw. All versions coexist in the DirectX 7 runtime.

| Interfaces | Version | Model |
|---|---|---|
| `IDirect3D`, `IDirect3DDevice`, `IDirect3DExecuteBuffer`, `IDirect3DViewport`, `IDirect3DMaterial`, `IDirect3DTexture`, `IDirect3DLight` | 2, 3 | **Execute buffers**: the program fills a buffer with vertices and a list of instructions (`D3DOP_MATRIXLOAD`, `D3DOP_STATELIGHT`, `D3DOP_PROCESSVERTICES`, `D3DOP_TRIANGLE`, ...) and executes it. Lighting and transforms by the runtime. Device types: Ramp (8-bit, colour ramps), RGB, MMX, HAL |
| `IDirect3D2`, `IDirect3DDevice2`, `IDirect3DViewport2`, `IDirect3DMaterial2`, `IDirect3DTexture2` | 5 | **DrawPrimitive**: `Begin/Vertex/End`, `DrawPrimitive`, `DrawIndexedPrimitive` with `D3DVERTEX`, `D3DLVERTEX`, `D3DTLVERTEX`; render states set directly |
| `IDirect3D3`, `IDirect3DDevice3`, `IDirect3DViewport3`, `IDirect3DVertexBuffer` | 6 | Flexible vertex formats (FVF), vertex buffers, `DrawPrimitiveStrided`, texture stages (`SetTextureStageState`, up to 8), textures are surfaces (`IDirect3DTexture2` from a surface), `ValidateDevice`, stencil buffers, bump mapping, DXT1 to DXT5 |
| `IDirect3D7`, `IDirect3DDevice7`, `IDirect3DVertexBuffer7` | 7 | No viewport/material/light objects (states on the device), hardware T&L devices (`IID_IDirect3DTnLHalDevice`), state blocks, `Load` for texture managing, cube maps, user clip planes, vertex blending |

**Device GUIDs** a game may ask for by name: `IID_IDirect3DRampDevice`
(removed in 6), `IID_IDirect3DRGBDevice`, `IID_IDirect3DMMXDevice`
(removed in 7 **(verify)**), `IID_IDirect3DHALDevice`,
`IID_IDirect3DTnLHalDevice` (7), `IID_IDirect3DRefDevice` (only with the
SDK installed).

**What games use:** DirectX 5 `DrawPrimitive` with pre-transformed
`D3DTLVERTEX` (the game transforms on the CPU) is the most common pattern
of 1997 to 1999. DirectX 6 multitexturing (lightmaps) and DirectX 7
T&L come next. Execute buffers are rarer, but appear in the first
Direct3D games (1996 to 1997).

## 5. Direct3D 8 and 9

A new API that no longer goes through DirectDraw objects (the runtime
still uses the DirectDraw driver interface underneath on Windows 9x).

- **Entry points:** `Direct3DCreate8(SDK_VERSION)`,
  `Direct3DCreate9(SDK_VERSION)`. The SDK version number is checked.
- **Interfaces (8):** `IDirect3D8`, `IDirect3DDevice8`,
  `IDirect3DSwapChain8`, `IDirect3DResource8`, `IDirect3DBaseTexture8`,
  `IDirect3DTexture8`, `IDirect3DCubeTexture8`, `IDirect3DVolumeTexture8`,
  `IDirect3DSurface8`, `IDirect3DVolume8`, `IDirect3DVertexBuffer8`,
  `IDirect3DIndexBuffer8`.
- **Interfaces (9):** the same set in 9 plus `IDirect3DVertexDeclaration9`,
  `IDirect3DVertexShader9`, `IDirect3DPixelShader9`,
  `IDirect3DStateBlock9`, `IDirect3DQuery9`.
- **Model:** adapters and modes (`GetAdapterCount`, `EnumAdapterModes`,
  `CheckDeviceType`, `CheckDeviceFormat`, `GetDeviceCaps` -> `D3DCAPS8/9`),
  devices with presentation parameters (windowed or full screen, back
  buffers, swap effects, auto depth stencil), resources in pools
  (`DEFAULT`, `MANAGED`, `SYSTEMMEM`, `SCRATCH`), lost devices and `Reset`.
- **Vertex processing:** hardware, software or mixed
  (`D3DCREATE_SOFTWARE_VERTEXPROCESSING`). Software vertex processing runs
  the fixed-function pipeline and vertex shaders 1.1 (2.0/3.0 in 9) on the
  CPU. On Windows 98 the runtime had processor-specific paths for x87,
  3DNow! and SSE.
- **Pixel shaders:** 1.0 to 1.4 (8.1), 2.0 and 3.0 (9). No hardware of our
  core laptops runs them (see [hardware.md](hardware.md)).
- **Shader bytecode:** documented token format (version token, instruction
  tokens with register types), produced by the game or by D3DX.
- **D3DX:** a helper library. In DX8 it is linked statically into the
  game (`d3dx8.lib`); in DX9 it is a separate `d3dx9_NN.dll` shipped with
  the game or the redistributable, which calls `d3d9.dll` like any program.
  We do not provide D3DX: it is the game's code. It must load and run on
  our `d3d9.dll`.

## 6. DirectSound and DirectSound3D (1.0 to 8)

**Entry points:** `DirectSoundCreate`, `DirectSoundCreate8`,
`DirectSoundEnumerateA/W`, `DirectSoundCaptureCreate(8)`,
`DirectSoundCaptureEnumerateA/W`, `DirectSoundFullDuplexCreate` (8),
`GetDeviceID` (8).

| Interface | Version | Notes |
|---|---|---|
| `IDirectSound` | 1 | `SetCooperativeLevel` (`DSSCL_NORMAL`, `PRIORITY` (may set the primary format), `EXCLUSIVE`, `WRITEPRIMARY`), `CreateSoundBuffer`, `DuplicateSoundBuffer`, `GetCaps`, `SetSpeakerConfig` |
| `IDirectSoundBuffer` | 1 | Primary or secondary; `Lock` returns two pointers (ring buffer wrap), `Play` (looping), `Stop`, `GetCurrentPosition` (play and write cursors), `SetVolume` (hundredths of dB), `SetPan`, `SetFrequency`, `Restore` |
| `IDirectSound3DBuffer`, `IDirectSound3DListener` | 3 | Position, velocity, cones, min/max distance, Doppler, rolloff; deferred settings with `CommitDeferredSettings` |
| `IDirectSoundNotify` | 5 **(verify)** | Events at buffer positions; used by streaming code |
| `IDirectSoundCapture`, `IDirectSoundCaptureBuffer` | 5 | Recording; low priority |
| `IKsPropertySet` | 5 | Vendor properties (EAX, A3D); returning "not supported" is correct |
| `IDirectSound8`, `IDirectSoundBuffer8` | 8 | `SetFX` with DMO effects (chorus, echo, reverb, ...), `AcquireResources` |

**Behaviour games rely on:** many secondary buffers (16 to 64) mixed
together with per-buffer volume, pan and frequency; the primary buffer's
format (22050 or 44100 Hz, 8 or 16 bit, mono or stereo) set in
`DSSCL_PRIORITY`; `GetCurrentPosition` accurate to a few milliseconds
(streaming music and video audio poll it); buffers that keep playing when
the window loses focus only with `DSBCAPS_GLOBALFOCUS`; `DSBCAPS_STATIC`
(hint for hardware buffers); `DSBCAPS_LOCHARDWARE`/`LOCSOFTWARE`;
`DSBCAPS_CTRL*` flags limit what may be changed later.

For the current implementation of deferred settings and window focus,
see [our DirectSound](dsound.md#deferred-3d-settings-and-focus).

Hardware mixing (several streams mixed by the sound chip) existed on PCI
chips of our period: the Yamaha DS-XG family (YMF724/740/744/754) of three
of the laptops can mix many voices in hardware **(verify the voice
count)**.

## 7. DirectInput (3 to 8)

**Entry points:** `DirectInputCreateA/W` (3 to 7, version number argument),
`DirectInputCreateEx` (7), `DirectInput8Create` (8).

| Interface | Version | Notes |
|---|---|---|
| `IDirectInput`, `IDirectInputDevice` | 3 | Keyboard and mouse: `SetDataFormat` (`c_dfDIKeyboard`, `c_dfDIMouse`), `SetCooperativeLevel` (exclusive/non-exclusive, foreground/background), `Acquire`, `GetDeviceState`, `GetDeviceData` (buffered events with sequence numbers), `SetEventNotification` |
| `IDirectInput2`, `IDirectInputDevice2` | 5 | Joysticks (`c_dfDIJoystick`, `c_dfDIJoystick2`), `Poll`, force feedback effects (`IDirectInputEffect`) |
| `IDirectInput7`, `IDirectInputDevice7` | 7 | `EnumEffectsInFile`, `CreateDeviceEx` |
| `IDirectInput8`, `IDirectInputDevice8` | 8 | Action mapping (`BuildActionMap`, `SetActionMap`, `ConfigureDevices` with its own UI) |

Data formats are tables of offsets and object types the program passes
in; the runtime must translate device objects into them exactly
(documented in the SDK; Wine implements the translation). Keyboard state
uses the DirectInput scan code numbering (`DIK_*`, the set 1 scan codes
with E0 keys at +80h). The mouse gives relative motion (mickeys) and
buttons; in exclusive mode the system cursor is hidden and the mouse is
not clipped by the screen.

Joysticks on Windows 98 come from VJoyD and its mini-drivers (the analog
game port is built in, digital joysticks need their mini-driver), or from
HID (USB). WINMM's `joyGetPos`/`joyGetPosEx` reads the same devices and is
used by many games instead of DirectInput.

## 8. DirectPlay (1 to 8)

Network and modem multiplayer: `IDirectPlay`..`IDirectPlay4`,
`IDirectPlayLobby`..`3` (DX5+), DirectPlay 8 (`IDirectPlay8Peer`,
`Client`, `Server`, address objects) and DirectPlay Voice.

Network is out of scope for win98rw (Egor's decision). But games call
`DirectPlayCreate` or `DirectPlayLobbyCreate` at start-up (to see whether
they were launched by a lobby) and enumerate service providers when the
multiplayer menu opens. **We provide stubs:** the DLLs exist, lobby
creation succeeds and reports that the program was not lobbied, the
service provider list is empty, sessions cannot be created. This keeps
single-player working.

## 9. DirectMusic (6.1 to 8)

COM-only (`CoCreateInstance`): `IDirectMusic`, `IDirectMusicPerformance`
(8: `IDirectMusicPerformance8`), `IDirectMusicLoader`, segments, styles,
bands, chord maps, DLS collections, a software synthesizer
(`IDirectMusicSynth`, wave table synthesis with DLS instruments, mixed into
DirectSound), ports (the software synth or a MIDI port through WINMM), and
scripting (8). Files: `dmusic.dll`, `dmime.dll`, `dmloader.dll`,
`dmsynth.dll`, `dmstyle.dll`, `dmband.dll`, `dmcompos.dll`, `dswave.dll`,
`dmscript.dll`, the General MIDI DLS set `gm.dls`.

Few games of our period need it (mostly 1999 to 2002 titles); the software
synth is too heavy for a 486. MIDI music in most games goes through WINMM
`midiOut*` or the game's own driver.

## 10. DirectShow, DirectX Media and other parts

- **DirectShow** (ActiveMovie 1.0 in 1996, DirectX Media 5/6, part of
  DirectX from 8): filter graphs (`IGraphBuilder`, `IMediaControl`,
  `IMediaEvent`, `IVideoWindow`, `IBasicAudio`), used by games for intro
  and cut-scene videos (AVI with Cinepak/Indeo, MPEG-1). `quartz.dll`,
  `amstream.dll` (`IAMMultiMediaStream`, video into a DirectDraw surface).
  Many games use their own players (Smacker, Bink, their own MPEG code),
  which need only DirectDraw and DirectSound. Video for Windows (`msvfw32`,
  `avifil32`, `MCI AVI`) is the other common route.
- **Direct3D retained mode** (`d3drm.dll`, DX2 to DX7, then frozen): scene
  graph over immediate mode. A few games and screen savers. `d3dxof.dll`
  reads its `.x` files (also used by D3DX).
- **DirectX Media** (DirectAnimation, DirectX Transform): web and
  multimedia authoring, not games. Out of scope.
- **DirectSetup** (`dsetup.dll`, `dsetup16.dll`, `dsetup32.dll`):
  `DirectXSetup`, `DirectXSetupGetVersion`, used by game installers to
  install the bundled redistributable.
- **DirectX diagnostics** (`dxdiag.exe`), control panel applet
  (`directx.cpl`, SDK only), game controllers applet (`joy.cpl`). We need
  a game controllers page in our `CONTROL.EXE` for joystick calibration;
  the rest is out of scope.

## 11. Version identity

Programs and installers decide whether DirectX is present and which
version, in these ways (from the SDK documentation and observation):

1. `HKLM\Software\Microsoft\DirectX`, value `Version` (string, for
   example `4.08.01.0881` for 8.1) and `InstalledVersion` (binary). This
   is what `DirectXSetupGetVersion` and most installers read.
2. File versions (`VERSIONINFO`) of `ddraw.dll`, `dsound.dll`,
   `dinput.dll`, `d3d8.dll`, read with `GetFileVersionInfo`.
3. `QueryInterface` for a newer interface (the method recommended by the
   SDK samples for DX5 to DX7).
4. The existence of an entry point (`DirectDrawCreateEx`,
   `Direct3DCreate8`) found with `GetProcAddress`.

The installer of a game typically runs the bundled DirectX setup if the
installed version is lower than the one it carries. **Our approach:**
report `4.09.00.0904` (9.0c) in the registry and in
the file versions of our DLLs, so installers skip the setup; provide our
own `dsetup.dll` that reports success without copying anything, so an
installer that runs it anyway does not overwrite our DLLs with
Microsoft's.

## 12. Runtime files (overview)

The versions, files and registry entries of the reference runtime are in
[files.md](files.md), with what win98rw reports. Our set is smaller. Our files, by stage of [plan.md](plan.md):

| Our file | Provides | Stage |
|---|---|---|
| `DDRAW.DLL` | DirectDraw 1 to 7, Direct3D 2 to 7 front end | DX-2, DX-6 |
| `D3DIM.DLL` | Direct3D 2 to 7 behind `DDRAW.DLL`, loaded when a program asks for it | DX-6 |
| `DSOUND.DLL` | DirectSound 1 to 8, DirectSound3D | DX-3 |
| `DINPUT.DLL`, `DINPUT8.DLL` | DirectInput 3 to 7, 8 | DX-4 |
| `DPLAYX.DLL`, `DPLAY.DLL`, `DPNET.DLL` | Stubs | DX-2 |
| `DSETUP.DLL` | Stub | DX-2 |
| `D3D8.DLL`, `D3D9.DLL` | Direct3D 8 and 9 | DX-8 |
| `DMUSIC.DLL` and friends, `QUARTZ.DLL`, `D3DRM.DLL` | DirectMusic, DirectShow, Direct3D Retained Mode | DX-9 |
