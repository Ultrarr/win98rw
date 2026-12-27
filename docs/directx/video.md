# Video: Video for Windows, then DirectShow

Stage DX-9 of [plan.md](plan.md), the video part: what games need to play
their intro and cutscene videos. Sources: `w32/msvfw32/` (MSVFW32.DLL),
`w32/avifil32/` (AVIFIL32.DLL), `w32/msacm32/` (MSACM32.DLL), `w32/mciavi32/` (MCIAVI32.DLL, the MCI
`avivideo` driver) with WINMM's MCI driver support, `w32/quartz/`
(QUARTZ.DLL, the DirectShow filter graph manager), `w32/amstream/`
(AMSTREAM.DLL, multimedia streams), `w32/mpgfile/` (MPGFILE.DLL, the
AVIFile file handler for MPEG-1 and MP3), the tests
`tests/avitest.c` and `tests/qztest.c` with their videos in `tests/video/`. Written from the Video for Windows SDK and DDK
documentation (ICM messages, DrawDib, AVIFile, the ACM, MCI commands and
MCI drivers), the DirectX Media and DirectShow documentation of the filter
graph interfaces, Microsoft's AVI RIFF
reference, ISO/IEC 11172-1, -2 and -3 (MPEG-1 systems, video, audio) and ISO/IEC 13818-3 (audio at the low sample rates), the IMA ADPCM and Microsoft ADPCM descriptions (IMA's
"Recommended Practices", Microsoft's multimedia data type documents), and public descriptions of the codecs (MultimediaWiki; FFmpeg,
LGPL-2.1-or-later, as a reference for details). No Microsoft code was
looked at ([CLEANROOM.md](../CLEANROOM.md)).

## How games play video

| Way | Used by | Where in win98rw |
|---|---|---|
| `AVIFileOpen` / `AVIStreamGetFrame` + DrawDib or DirectDraw, `waveOut` or DirectSound for the sound | many DirectX 3-6 games with their own player loop | AVIFIL32 + MSVFW32 (done) |
| `mciSendString("play intro.avi fullscreen")`, `MCIWndCreate` | simple intros, many 1995-1998 games | MCI `avivideo` driver MCIAVI32, `MCIWnd` in MSVFW32 (done) |
| DirectShow: `IGraphBuilder::RenderFile` | DirectX 6+ games, MPEG-1 videos | QUARTZ.DLL over the MCI devices (done for AVI, MPEG-1, MP3, WAV and MIDI) |
| `.MPG` files through any of the above | intros of 1997-2000 games, video CDs | MPGFILE.DLL, an AVIFile file handler: MPEG-1 reads like an AVI file everywhere (done) |
| MP3 or WAV files through DirectShow, MP3 sound through the ACM, sound samples from AMSTREAM | players, games with music in files | MPGFILE.DLL and AVIFIL32, MSACM32, AMSTREAM (done) |
| their own codec (Smacker, Bink, Duck TrueMotion) | many games | nothing to do: the game decodes and draws through DirectDraw/GDI itself |

## Layers

```
 game
  |  AVIFile API and COM: IAVIFile, IAVIStream, IGetFrame (avifile.c, getframe.c)
 AVIFIL32: RIFF parser, idx1 index (or a walk of the movi list), chunks
  |  per stream, palette changes, reading audio across chunks
  |  ICLocate / ICDecompress
 MSVFW32 compression manager (icm.c): HIC handles, built-in and
  |  installable decompressors, ICInfo/ICOpen/ICLocate/ICGetDisplayFormat
  |  DriverProc(DRV_*, ICM_*)
 our decompressors (codec.c + cvid.c, msvc.c, rle.c, iv32.c) or a codec
    DLL from SYSTEM.INI [drivers32] ("vidc.iv41=ir41_32.dll")
 DrawDib (drawdib.c): DrawDibBegin picks a decompressor and an output
    format for the screen (5-6-5 on a 5-6-5 screen), DrawDibDraw decompresses
    into its buffer and draws with SetDIBitsToDevice / StretchDIBits, or
    into video memory for the chip to copy (vidmem.c)
```

The DLLs are private (a copy per process): MSVFW32 at 70000000h,
AVIFIL32 at 70200000h, MSACM32 at 70400000h, MCIAVI32 at 70600000h,
QUARTZ at 70800000h, MPGFILE at 70A00000h, AMSTREAM at 70C00000h. They
export by name, like Windows 98's.

## The compression manager

A decompressor is a driver: a `DriverProc` answering `DRV_LOAD`,
`DRV_ENABLE`, `DRV_OPEN` (with an `ICOPEN`, returns the instance),
`ICM_DECOMPRESS_QUERY`, `_GET_FORMAT`, `_GET_PALETTE`, `_BEGIN`,
`ICM_DECOMPRESS`, `_END`, `ICM_GETINFO` and so on. `ICOpen(type,
handler, mode)` looks for one in this order:

1. functions and drivers the program installed with `ICInstall`;
2. our built-in decompressors (handlers `cvid`; `msvc`, `cram`, `wham`;
   `mrle`, `rle `, BI_RLE8, BI_RLE4; `iv32`, `iv31`);
3. `SYSTEM.INI [drivers32]`, key `vidc.xxxx`: the DLL is loaded and its
   exported `DriverProc` is called just like ours. So a user who installs
   a codec of their own (Indeo from their own copy of Windows 98, for
   example) gets it used by every program.

Handlers compare without case. `ICLocate` tries the handler it is given,
then the format's `biCompression`, then every decompressor in `ICInfo`
order, each with `ICM_DECOMPRESS_QUERY`.

Our choices: the built-in decompressors stand in for Windows' own
ICCVID.DLL, MSVIDC32.DLL, MSRLE32.DLL and IR32_32.DLL, so `[drivers32]`
entries for them are not loaded; `VideoForWindowsVersion` returns 040003B6h;
compressing is not built in (`ICCompress` passes the message on, our
decompressors refuse it), `ICCompressorChoose` reports a cancel.

## Our decompressors

All four decompress into 8, 16 (5-5-5, or 5-6-5 with BI_BITFIELDS), 24
and 32 bits per pixel, bottom-up or top-down. Inter frames draw over the
previous picture in the caller's buffer, as Video for Windows expects.

| Codec | Format | Native output |
|---|---|---|
| Cinepak (`cvid.c`) | strips, each with two 256-entry codebooks (V4: 2x2 blocks, V1: one entry stretched over 4x4), luma + one chroma pair per entry, key and inter frames; also the 8-bit palettized variant | 24 bits |
| Microsoft Video 1 (`msvc.c`) | 4x4 blocks bottom-up: skip runs, 1, 2 or 8 colours per block; 8-bit (palette) and 16-bit (RGB 5-5-5) | as stored |
| Microsoft RLE (`rle.c`) | the DIB run-length codes of BI_RLE8 and BI_RLE4, deltas keep the old pixels | 8 bits |
| Intel Indeo 3 (`iv32.c`, `IV31`, `IV32`) | YUV 4:1:0 with 7-bit samples in two buffers (the current picture and its reference); each plane cut by a binary tree into cells, moved by motion vectors or intra, coded as lines of 4x4, 4x8 or 8x8 blocks: the line above or the reference plus deltas from 24 tables, with run codes; null frames repeat the picture | 24 bits |

Indeo 3 is adapted from FFmpeg's decoder (LGPL-2.1-or-later, so
`iv32.c` and its tables `iv32tab.h` carry that licence): it gives the same
planes as FFmpeg for every frame of Age of Wonders' intro (2033 frames,
640x480). YUV to RGB is the BT.601 integer formula of MPGFILE, each product
rounded, each U, V sample covering 4x4 pixels. The two buffers live in the decompressor
instance, so a skipped block of an intra frame keeps what the buffer held
before, as in Intel's codec.

Cinepak keeps each codebook entry already converted to the output format,
so a block is a copy of ready dwords; YUV to RGB is the format's own
(R = Y + 2V, G = Y - U/2 - V, B = Y + 2U). Video 1 and RLE write whole
dwords as well. The loops are made once for each depth, and the P-MMX and
P2 builds use MMX in Cinepak's codebooks and blocks and in Indeo 3's YUV to
RGB (`w32/lib/yuvrgb.h`, shared with MPEG-1), with the same pixels as the
486 build's tables.

**8 bits per pixel from true-colour video** (the desktop is 8 bpp today):
the decompressor dithers with a 2x2 ordered dither to a fixed palette, a
6x6x6 colour cube at entries 10-225 and a grey ramp, with the 20 Windows
static colours left in place; `ICM_DECOMPRESS_GET_PALETTE` returns it and
DrawDib realizes it. For Cinepak the dither is done once per codebook
entry, not per pixel. Our choice: a palette set with
`ICM_DECOMPRESS_SET_PALETTE` is refused.

DrawDib's own palette for such a video marks its entries 10-245
`PC_NOCOLLAPSE`, as SE's does, so every colour is at the same place on the
screen and the pixels need no translation. A video with a palette of its
own gets no flags, also as on SE.

### A picture in video memory

A game's intro is mostly drawn in its own size. `DrawDibBegin` (or the
first `DrawDibDraw`) then asks DirectDraw for an off-screen surface in
video memory (`w32/msvfw32/vidmem.c`), the decompressor writes into it,
and the chip copies it to the window. It is used when all of this holds:

- one of our decompressors makes pixels like the screen's; on 8 bits the
  palette also has to be realized at the same places;
- the drawing is 1:1 onto a screen DC, the picture has at least 64x64 pixels;
- the driver copies inside video memory (`DDCAPS_BLT`) without banks, there
  is room for the picture, and no program has the screen to itself.

The copy goes through a clipper with the window's visible region and the
program's clip region. In all other cases, and from the first drawing that
does not fit any more (stretched, another palette, `DrawDibGetBuffer`), the
picture is in memory and drawn by GDI as before; it is copied back, so
nothing is decompressed twice.

A change of the display mode loses the surface. `DrawDibDraw` then returns
`FALSE` once for a frame that builds on the lost one, or for `DDF_UPDATE`,
and goes on from memory; the next key frame is right again. MCIAVI32
decompresses from the last key frame at that answer, so its window stays
right without waiting for one.

## AVIFIL32

`AVIFileOpen` reads the `hdrl` list (avih, one `strl` per stream: strh,
strf, strd, strn) and the index. `idx1` offsets count from the `movi`
list type or, in some files, from the start of the file: the first entry
decides. Without `idx1` the `movi` list is walked (`rec ` lists
included); then only the first video frame counts as a key frame.
Palette changes (`xxpc` chunks) are kept per stream: `ReadFormat` at a
position returns the palette as of that frame, `GetFrame` hands it to the
decompressor before the frame.

Streams hold a reference to their file, so `AVIStreamOpenFromFile`
(open, get the stream, release the file) works. Audio streams with a
fixed sample size read across chunk boundaries (`AVIStreamRead` with any
start and count); `AVISTREAMREAD_CONVENIENT` reads the rest of a chunk.
Sample/time conversion follows the documented rounding: streams with
fewer than 1000 samples a second round down, faster ones round up.

`AVIStreamGetFrameOpen(s, NULL)` gives the decompressor's own format,
`AVIGETFRAMEF_BESTDISPLAYFMT` the best one for the screen
(`ICGetDisplayFormat`), any other `BITMAPINFOHEADER` that format (zero
width/height/bit count mean the stream's / 24). A frame is decoded from
the key frame before it, or onward from the last frame decoded when that
is on the way; empty chunks (dropped frames) repeat the previous picture.

Our choices: files open for reading only (writing, saving, editing and
the clipboard return `AVIERR_READONLY` / `AVIERR_UNSUPPORTED`); OpenDML
(AVI 2.0, files over 1 GB) is not read; uncompressed video is returned as
stored, read from the file into the frame handed out, other output formats
for it are refused; `CLSID_AVIFile` has a
class factory for COM, but objects made through it cannot open a file
(no `IPersistFile`).

A RIFF `WAVE` file opens as well, as one audio stream in the file's own
format, a sample being a block (`nBlockAlign`), with the names and numbers of
Windows 98 SE ("Microsoft Waveform"). Our choice: when compressed sound does
not end with a whole block, a read right after the last sample gives the rest,
so that a player loses nothing. Files of other kinds go to a file handler, as the AVIFile
documentation of handlers describes: the class named by
`HKCR\AVIFile\Extensions\<extension>` (or the `pclsidHandler` the caller
passes) is loaded from its `InprocServer32` DLL, its `DllGetClassObject`
makes an `IAVIFile`, and `IPersistFile::Load` opens the file. The DLL
stays loaded. `AVIStreamGetFrameOpen` on a stream of another handler asks
the stream for its own `IGetFrame`.

## MPEG-1: MPGFILE.DLL

An AVIFile file handler (a COM server, `{D23571A7-C75B-409A-BDFE-AF85A5C0EE9A}`)
for MPEG-1 system streams (`.MPG`, `.MPEG`, `.MPE`), video elementary
streams (`.M1V`) and Layer II and III audio (`.MPA`, `.MP2`, `.MP3`); `DllRegisterServer`
puts it under those extensions, and `w32/directx/DIRECTX.INF` does so in a
new registry, so a game finds it without a setup. It hands out the video as
24-bit DIBs, or, where the caller asks for them (`IAVIStream::SetFormat`,
`IGetFrame::SetFormat`), as 16 bits (5-5-5, 5-6-5) or 32 bits: MCIAVI32 asks
for the screen's pixels, which are then drawn as they are. Every frame is a
key frame, and the sound is 16-bit PCM, so AVIFIL32's
callers, MCIAVI32 (WINMM gives the MPEG extensions the `mpegvideo` type,
which MCIAVI32 plays), QUARTZ and AMSTREAM play MPEG-1 with no change.
The video stream also answers `IGetFrame` (16, 24 or 32 bits).

- `demux.c`: packs and packets (ISO 11172-1); the first video and the
  first audio stream are kept as lists of runs of the file, nothing else
  is held in memory. MPEG-2 program streams are refused.
- `video.c` (ISO 11172-2): an index of the pictures and display order
  from one pass over the start codes; I, P and B pictures (D pictures
  repeat the last anchor), the VLC tables (`vlc.h`) turned into lookup
  tables, MPEG-1 mismatch control. Three picture buffers: the two
  anchors and the B picture. Reading in order decodes each picture once;
  a seek decodes the anchors from the I picture before it. B pictures
  right after the first I picture of an open GOP are dropped (they need a
  picture before the file's start). BT.601 to RGB (`w32/lib/yuvrgb.h`), the
  chroma part once for each two pixels and both rows it covers.
- `block.h`: the blocks: an integer separable IDCT within the IEEE 1180
  limits (with MMX, and Chen-Wang's without), rows and blocks that hold
  only a DC value on their own, half-pel motion compensation, eight pixels
  at a time with MMX, four without.
- `w32/lib/mpa.c` (ISO 11172-3 and 13818-3), shared with MSACM32: Layer II
  with all four allocation tables, and Layer III at the nine rates from 8 to
  48 kHz (those from 8 to 12 kHz are the "MPEG 2.5" extension), any bit rate
  but the free format; mono, stereo, both kinds of joint stereo, long, short and
  mixed blocks. Floating point throughout: a 32-point cosine transform for
  the synthesis filter, transforms of 36 and 12 for Layer III, Huffman codes
  through tables of 6 and 3 bits. A damaged frame gives silence.
- `audio.c`: the frames of the stream. In a file of nothing but sound they
  are looked for as they are read, so that a song of any length opens at once;
  its length is then the file's size at the bit rate of the first frame, as
  on SE (wrong for variable bit rates: the play goes on to the real end).
  An ID3v2 tag at the start is stepped over. A seek decodes the frame before
  as well, and for Layer III those that hold the start of its data (up to 511
  bytes back), so the samples are the same as in a play from the start.
- `handler.c`: IAVIFile, IPersistFile, IAVIStream, IGetFrame, the class
  factory and registration.

Against FFmpeg's decoding of the test files the pictures differ by at
most a few steps in a pixel (the IDCT rounds differently) and the sound
by 1 in a 16-bit sample, in Layer III too; so does SE's own Layer III decoder
from ours. Where intensity stereo has a position the standard calls illegal,
FFmpeg takes another value than the standard at the low rates. Not done:
Layer I audio, the free format (SE refuses it too), MPEG-2, the second and
later streams of a file.

## MSACM32: the audio compression manager

Games hand the sound of their videos (and of their own streamed sound
files) to the ACM to get PCM for `waveOut` or DirectSound:
`acmFormatSuggest`, `acmStreamOpen`, `acmStreamSize`,
`acmStreamPrepareHeader`, `acmStreamConvert` in a loop. Our MSACM32 has
five drivers built in, enumerated in this order:

| Driver | Converts |
|---|---|
| IMA ADPCM | `WAVE_FORMAT_IMA_ADPCM` to 8- or 16-bit PCM, same rate and channels |
| Microsoft ADPCM | `WAVE_FORMAT_ADPCM` to 8- or 16-bit PCM, same rate and channels; coefficients from the format |
| CCITT G.711 | `WAVE_FORMAT_ALAW` and `WAVE_FORMAT_MULAW` to 8- or 16-bit PCM, same rate and channels |
| MPEG Layer-3 | `WAVE_FORMAT_MPEGLAYER3` to 8- or 16-bit PCM, same rate and channels |
| PCM converter | PCM to PCM: 8/16 bits, mono/stereo, any rate (linear interpolation) |

Windows 98 SE has the first three and the PCM converter under the same names
and IDs, and decoders for GSM 6.10, TrueSpeech and Lernout & Hauspie's speech
codecs that we lack. It has **no** MP3 driver: `acmFormatSuggest` for MP3 says
`MMSYSERR_NODRIVER` there and `acmStreamOpen` `ACMERR_NOTPOSSIBLE`, only its
DirectShow decodes MP3. Programs of the time brought Fraunhofer's codec
along. Ours is an addition for those that count on it. It takes the
`MPEGLAYER3WAVEFORMAT` of `mmreg.h` (12 bytes more than `WAVEFORMATEX`,
`wID` `MPEGLAYER3_ID_MPEG`, an average rate that is not 0), and treats what it is
given as a stream of bytes that may be cut anywhere: it takes all of it and
keeps an incomplete frame for the next call.

A driver ID (`HACMDRIVERID`) is one of them; `acmDriverOpen` gives a
small object pointing at it. Format tags, standard formats (8000, 11025,
22050, 44100 Hz; ADPCM blocks of 256, 512, 1024 bytes per channel by
rate) and their names come from the drivers, so `acmFormatEnum`,
`acmFormatTagDetails` and `acmFormatDetails` work as programs expect; a
format reads "22,050 Hz, 4 Bit, Mono" as on SE.
ADPCM is converted in whole blocks; with `ACM_STREAMCONVERTF_END` a short
last block is converted too. The rate converter keeps its place between
calls, so a stream can be fed in pieces of any size.

The IMA decoder adds the step up from the code's bits, as IMA and
Microsoft describe it. FFmpeg's decoder multiplies instead
((2d+1)·step/8) and differs by a few steps, so the expected IMA samples
come from the described algorithm (`scripts/mkvideo.sh`). The MS ADPCM
samples match FFmpeg's bit for bit.

### The wave mapper

`waveOutOpen` with a format that is not PCM, on `WAVE_MAPPER` or with
`WAVE_MAPPED` (and without `WAVE_FORMAT_DIRECT`), goes to the wave mapper
in MSACM32 (`mapper.c`), as Windows' sound mapper converts through the ACM:
WINMM loads MSACM32.DLL and calls its `wodMessage`, the entry point of a
wave output driver in the DDK, with `WODM_OPEN` and a `WAVEOPENDESC`. The
mapper suggests a PCM format, opens an ACM stream and a PCM waveOut
stream of WINMM's, and its instance becomes the handle the program gets;
WINMM passes every call on that handle on as a `WODM_*` message. Each
header the program writes is converted whole into a PCM buffer (ADPCM
blocks are independent; a short last block is decoded too); when the PCM
buffer has played, the program's header gets `WHDR_DONE` and `WOM_DONE`
through `DriverCallback`, in order. Pause, restart, reset, loops and the
position (in samples, milliseconds, or bytes counted in whole blocks) act
on the PCM stream. So `PlaySound` of an ADPCM `.WAV` file plays (it now
passes the whole format, with its extra bytes). Volume, ID and the
capabilities of a mapper handle are the card's. WINMM keeps four mapper
streams, per process (MSACM32 is private).

Our choices: no encoding (the ADPCM drivers decode only); conversions run
at once inside `acmStreamConvert`, also on `ACM_STREAMOPENF_ASYNC`
streams, which then get `MM_ACM_DONE` straight away; no filters; the
format and filter choosers report a cancel; installable ACM drivers
(`SYSTEM.INI` `msacm.xxxx`) are not loaded; `acmGetVersion` returns
SE's 04030000h.

## MCI: the avivideo driver

`mciSendString("open intro.avi alias v")`, `"play v fullscreen wait"`,
`"close v"`: WINMM finds the device type from the extension (WIN.INI
`[mci extensions]`, else `avi` = `avivideo`), opens the driver named in
SYSTEM.INI `[mci32]` (else our MCIAVI32.DLL) with `OpenDriver`, and talks
to it as the MCI driver documentation describes: `DRV_OPEN` with an
`MCI_OPEN_DRIVER_PARMS` where the driver puts its device type,
`MCI_OPEN_DRIVER`, the commands with their Unicode parameter blocks,
`MCI_CLOSE_DRIVER`, `DRV_CLOSE`. Drivers notify with `mciDriverNotify`
and keep their data with `mciSetDriverData`. So an MCI driver from
elsewhere (one for MPEG or QuickTime, say) is used when SYSTEM.INI names
it. `OpenDriver`, `SendDriverMessage` and `CloseDriver` work for any
installable driver (`w32/winmm/driver.c`). WINMM splits a command
string into words and hands those for a driver's device to the driver in
a private message, `MCI_DRV_STRING` (`w32/winmm/mcistr.h`); it does
`close` itself. MCIAVI32 parses the digital video commands
(`w32/mciavi32/string.c`) and sends each through `mciSendCommandA`: `play` with
`from`, `to`, `fullscreen`, `window`, `repeat`; `seek`, `step`, `pause`,
`resume`, `stop`; `set` time format, audio, video; `setaudio volume`;
`status` (length, position, mode, window handle, frame rate...);
`capability`, `info`, `window` (handle, state, text), `put` and `where`
(source, destination, window), `update hdc`, `realize`. A driver from
elsewhere does not know the message, so its devices take
`mciSendCommand` only.

MCIAVI32 reads the file with AVIFIL32 and draws with DrawDib (MSVFW32).
It opens a window of its own, hidden until the first play (`window v
handle` puts the video into the program's window instead). A play runs
in a thread of its own, or in the caller with `wait`. The sound is the
clock: four quarter-second buffers stay queued on the wave mapper
(converted to PCM by MSACM32 when the file's sound is compressed), filled
one between two frames, and
the frame shown is the one at the position `waveOutGetPosition` reports;
frames it is late for are decompressed but not drawn, or left out up to a
key frame that is due already. Between frames
the thread sleeps until the next one's time, a message or a command.
Without sound the tick count is the clock. The position is that of the frame
shown; QUARTZ asks for the time between frames too (`w32/lib/mciclock.h`,
a status item of our own). The default time format is frames; after a play
to the end the position is the last frame, as in Wine.

With `set video off` a play decodes no frames: only the sound plays,
with the position moving on by the sound's clock (AMSTREAM uses this).

Our choices: full screen is a black topmost window over the whole screen
with the picture scaled to fit (whole times its size when it can be), in
the screen's own mode; a key or a mouse click there stops the play. No
reverse play, recording, saving, freezing or signals; `set speed` takes
only the normal speed.

Files with sound only (`.WAV`, `.MP3`) play as on SE's `avivideo`: a digital
video device without a window, whose frames are the samples. The play goes on
as long as the file gives sound, whatever length it had said. WINMM
gives `.mp3` the `mpegvideo` type; on a fresh SE nothing is registered for it.
The `waveaudio` device plays, besides PCM, what the wave mapper takes, with
its times counted at the format's average bytes a second as on SE (MP3 in a WAV
file is refused with error 326, as there).

### MCIWnd

`MCIWndCreate(parent, inst, style, "intro.avi")` (MSVFW32, `mciwnd.c`)
makes a window of the class `MCIWndClass` that opens the file through MCI
under an alias of its own, puts the device's video into itself (`window
handle`, `put destination`) and keeps a play bar below it: a play/stop
button and a position bar to click or drag. The `MCIWND*` macros of
`vfw.h` send the MCI command messages (`MCI_PLAY`, `MCI_SEEK`, ...) and
the `MCIWNDM_*` messages, A and W; `MCIWndSendString` sends a command with
the device name left out. The `MCIWNDF_*` flags sit in the low word of
the window style; the window sizes itself to the video unless told not
to, and tells its owner of mode, position, size, media and errors when the
`MCIWNDF_NOTIFY*` flags ask for it.

Our choices: no menu button and no error message boxes (MCIWndGetError
gives the error); `MCIWndOpenDialog`, `MCIWndNew`, recording, saving and
reverse play are refused.

## QUARTZ: DirectShow's filter graph manager

A game makes `CLSID_FilterGraph` with `CoCreateInstance` (OLE32 finds
QUARTZ.DLL under `HKCR\CLSID\{...}\InprocServer32`; `DllRegisterServer`
writes the keys for `CLSID_FilterGraph` and `CLSID_FilterGraphNoThread`),
calls `IGraphBuilder::RenderFile("intro.avi")`, places the video window
with `IVideoWindow`, `IMediaControl::Run`s the graph and waits for
`EC_COMPLETE` from `IMediaEventEx` (`GetEvent` in its message loop, the
event handle, `WaitForCompletion` or a notify window). That is what
QUARTZ.DLL (`w32/quartz/`) gives:

```
 game: IGraphBuilder IMediaControl IMediaEventEx IMediaSeeking IMediaPosition
       IVideoWindow IBasicVideo IBasicAudio IMediaFilter   (graph.c, window.c)
  |  mciSendCommand on one device, times in ms
 WINMM MCI: avivideo (MCIAVI32) for AVI, MPEG, MP3 and WAV files,
            sequencer for MIDI
```

The graph is one MCI device: RenderFile opens MIDI files by their extension
with the sequencer and everything else as `avivideo`, by what is in the file, so
a DirectShow video plays the same
way as `play intro.avi`: the sound card's clock, late frames skipped,
compressed sound through the ACM. Run plays from the current position to
the stop position with a notification; a thread of the graph's own takes
MCI's notifications and queues `EC_COMPLETE`, so the event handle is set
even when the program waits on it without taking messages. As documented,
the graph stays running after the end, Stop keeps the position, and a
seek while running carries on playing from the new place. While it runs the
position goes on every millisecond, as on SE, not from frame to frame.

A file with sound only has no window: `IVideoWindow` and `IBasicVideo` say
`E_NOINTERFACE`, as on SE. MP3 files of every rate, with a CRC or an ID3 tag, MP2
files, WAV files with PCM, ADPCM, G.711 or MP3 sound render on both systems. SE
refuses WAV files of 24 bits and of floating point; ours plays them.

The video window is what a video renderer would make: an overlapped
window "ActiveMovie Window" (class `VideoRenderer`) sized to the picture,
hidden until the graph pauses or runs (AutoShow). The MCI device draws
into it; `put_Owner` and `put_WindowStyle(WS_CHILD)` make it a child of
the game's window, `put_MessageDrain` forwards its mouse and keys, closing
it sends `EC_USERABORT`. `IBasicVideo` sets the source and destination
rectangles and gives the current picture (`GetCurrentImage`).

Our choices:

- There are no filters a program can see: `EnumFilters` lists none, and
  `AddFilter`, `Connect`, `Render` and `AddSourceFilter` say `E_NOTIMPL`.
  One file per graph; a second `RenderFile` gives `VFW_E_CANNOT_RENDER`.
  The sound and the picture go through waveOut and DrawDib (the MCI
  device's own way), not through DirectSound and DirectDraw renderers.
- Times are media time (100 ns) only; the rate is 1.0 only; the
  sound card is the clock whatever `SetSyncSource` is given.
- Full screen mode is a topmost popup over the whole screen with the
  picture scaled to fit, in the screen's own mode.
- `GetCurrentImage` gives a 32-bit DIB; `get_Caption` says `E_NOTIMPL`
  (a BSTR needs OLEAUT32's allocator); the balance is kept but not
  applied; no type library behind the `IDispatch` methods.

### The filter mapper

`CLSID_FilterMapper` (`IFilterMapper`, `mapper.c`) is there for
installers: a codec's `DllRegisterServer` registers its filter with it.
The Indeo codecs of DirectX Media do, and end the setup when the class is
missing. The mapper writes the documented registry layout
(`HKCR\Filter\{filter}`, `CLSID\{filter}\Merit` and
`CLSID\{filter}\Pins\<pin>\Types\{major}\{subtype}`) and removes it again.
Our graph loads no filters, so `EnumMatchingFilters` says `E_NOTIMPL`.
The class, the two graph classes and AMSTREAM's are in the registry from
the start (`w32/directx/DIRECTX.INF`), and both DLLs carry DirectShow's
version 6.05.01.0904: a game's setup with an older DirectX Media keeps
ours.

### AMSTREAM: multimedia streams into DirectDraw surfaces

DirectDraw games that show a video in their own surfaces use the
multimedia streaming interfaces (AMSTREAM.DLL, `w32/amstream/`):
`CoCreateInstance(CLSID_AMMultiMediaStream)`, `Initialize`,
`AddMediaStream(ddraw, MSPID_PrimaryVideo)` and
`AddMediaStream(NULL, MSPID_PrimaryAudio, AMMSF_ADDDEFAULTRENDERER)`,
`OpenFile("intro.avi")`, then from the video stream's
`IDirectDrawMediaStream` a sample on their surface (`CreateSample`),
`SetState(STREAMSTATE_RUN)` and `IDirectDrawStreamSample::Update` in their
loop, blitting the surface after each. Update waits for the next frame's
time, draws the frame into the sample's rectangle and returns S_OK, or
`MS_S_ENDOFSTREAM` after the last frame (and sets the end of stream
event). Frames whose time has gone by are left out.

The frames come from AVIFIL32's `IGetFrame` in the surface's own pixels,
where the decompressor makes them (16 bits 5-5-5 or 5-6-5, 24, 32), and
their rows are copied into the locked surface. A sample's rectangle of
another size than the video, a surface with a palette or one that cannot be
locked gets them through its DC with DrawDib. With `AMMSF_NOCLOCK` no frame
waits for its time or is left out. The sound plays on the
file's MCI `avivideo` device with its video off (the driver then decodes
no frames, and as on SE `play` does not show its window). The cooperative
level of a DirectDraw object that the program passes in stays as it is. `GetFormat` gives the video's size in the display's pixel
format unless `SetFormat` set another; a sample made without a surface
gets a system memory surface of that format.

#### Sound as samples

Without `AMMSF_ADDDEFAULTRENDERER` the audio stream gives its samples to the
program (`audio.c`), which plays them itself, mostly through DirectSound:
`IAudioMediaStream` with `GetFormat` and `SetFormat`, `CLSID_AMAudioData`
(`IAudioData`: a buffer and a PCM format) and `CreateSample`, then
`IAudioStreamSample::Update` for piece after piece. As observed on SE:

- `SetFormat` before `OpenFile` chooses what the samples are converted to;
  after it only the same format is taken. `GetFormat` before says
  `MS_E_NOSTREAM`.
- An `Update` does not wait for the time of its samples; it gives the next
  piece at once. At the end it says `MS_S_ENDOFSTREAM` with nothing in the
  buffer, the end of stream event is set and the time is the duration.
- After `SetState(STOP)` and `SetState(RUN)` the samples go on from the time of
  the stop, not after the last piece read.

Our choices: the clock is the tick count from `SetState(RUN)`, the sound
started with it; reading only (`STREAMTYPE_READ`); a sample's `Update` with
`SSUPDATE_CONTINUOUS` fills it once; no filter graph
behind the stream (`GetFilterGraph`, `GetFilter` and `OpenMoniker` say
`E_NOTIMPL`); `Update` is done when it returns, also with
`SSUPDATE_ASYNC` (it then sets the event too), and APC completion is not
supported.

## Speed against Windows 98 SE

Both systems on one machine: QEMU with `-icount shift=3` (8 ns an
instruction, a Pentium MMX with 64 MB, Cirrus Logic GD5446 at 640x480, each
system with its own driver for it) on 26 December 2026. That counts
instructions, not what a cache or a bus costs. The probe calls the same
functions as the games' players; videos of 320x240, 60 frames, MPEG-1 of
352x240. Times in microseconds a frame, "before" is win98rw the day before.
Win98rw's numbers were taken again on 27 December 2026, with the picture in
video memory and a faster Cinepak.

| Decompressing (`ICDecompress`) | Windows 98 SE | before | win98rw |
|---|---|---|---|
| Cinepak to 8 bits | 2486 | 19000 | 1918 |
| Cinepak to 16 bits | 1526 | 19000 | 1414 |
| Cinepak to 24 / 32 bits | 1859 / 1770 | 24000 | 2232 / 1697 |
| Video 1 of 8 bits to 8 bits | 1797 | 12416 | 1628 |
| Video 1 of 16 bits to 5-5-5 / 5-6-5 / 24 bits | 1712 / 2083 / 5212 | 10526 | 1586 / 2105 / 3508 |
| RLE8 to 8 bits | 2895 | 7996 | 2089 |

| `DrawDibDraw` | Windows 98 SE | before | win98rw |
|---|---|---|---|
| 16-bit screen, Cinepak | 1550 | 22552 | 1441 |
| the same again (`DDF_UPDATE`) | 13 | | 26 |
| twice the size | 8965 | | 5236 |
| 400x300 | 9328 | | 3012 |
| 16-bit screen, Video 1 of 8 bits | 4485 | | 1703 |
| 16-bit screen, Video 1 of 16 bits | 1734 | | 2138 |
| 8-bit screen, Video 1 of 8 bits | 4022 | 9200 | 3532 |
| the same again (`DDF_UPDATE`) | 2226 | 7656 | 1901 |
| twice the size | 11771 | | 6957 |
| 8-bit screen, Cinepak | 2394 | | 2009 |

| Playing, both with a Sound Blaster 16 | Windows 98 SE | win98rw |
|---|---|---|
| DirectShow, Cinepak: CPU, and twice the size | 5.3 %, 8.5 % | 4.8 %, 8.8 % |
| DirectShow, Video 1: CPU, and twice the size | 8.4 %, 22.5 % | 4.8 %, 8.7 % |
| DirectShow, MPEG-1: CPU, and twice the size | 61.0 %, 67.7 % | 57.3 %, 60.9 % |
| `RenderFile` of an AVI / an MPEG file | 61 / 65 ms | 3.5 / 35 ms |
| `Run` until the position moves, Cinepak / Video 1 / MPEG-1 | 35 / 86 / 173 ms | 20 / 29 / 118 ms |
| a seek of a stopped graph, AVI / MPEG-1 | 0.2 / 0.5 ms (done at the next `Run`) | 2.9 / 55 ms |
| MCI `avivideo`: CPU, opening | 93-97 %, 227 ms | 9 %, 3.3 ms |
| DirectShow, MP3 44.1 kHz stereo, 128 kbit/s: CPU, `RenderFile`, until it moves | 27.9 %, 208 ms, 83 ms | 17.1 %, 30 ms, 79 ms |
| DirectShow, MP3 22 kHz mono, 32 kbit/s: the same | 7.3 %, 20 ms, 76 ms | 4.6 %, 2.4 ms, 40 ms |
| DirectShow, WAV 44.1 kHz stereo: the same | 1.1 %, 24 ms, 67 ms | 1.2 %, 2.0 ms, 41 ms |
| MCI, MPEG-1 | does not open here | plays |
| AMSTREAM, Cinepak: CPU, a frame with `AMMSF_NOCLOCK` | 6.3 %, 4.0 ms | 3.7 %, 1.9 ms |

Before, a play of the Cinepak file through AMSTREAM took 47.7 % of the CPU,
and an MPEG file 87 %, more than its time: 8.8 s for 4 s of video.

The 486 build (`-icount shift=5`, 32 ns an instruction, no MMX), in
milliseconds a frame, 16-bit screen:

| | Windows 98 SE | win98rw |
|---|---|---|
| Cinepak to 8 / 16 / 24 / 32 bits | 10.5 / 6.5 / 7.5 / 7.1 | 8.3 / 6.3 / 11.9 / 8.9 |
| Video 1 of 8 bits | 7.2 | 6.4 |
| `DrawDibDraw`, Cinepak: 1:1, twice, 400x300 | 6.8 / 36.0 / 37.5 | 6.4 / 20.7 / 11.6 |
| the same on an 8-bit screen, 1:1 | 9.6 | 8.7 |
| `DrawDibDraw`, Video 1: 1:1, twice, 400x300 | 18.0 / 54.6 / 52.1 | 9.0 / 23.2 / 14.2 |

Where SE is still ahead:

- Video 1 of 16 bits on a 16-bit screen: the decompressor turns 5-5-5
  into 5-6-5.
- Cinepak to 24 bits, and without MMX to 32 bits.
- Cinepak on an 8-bit screen in twice its size, on the 486: 29.3 ms
  against 11.8.
- The first `DrawDibBegin` of a program loads DirectDraw: 7 to 8 ms, on the
  486 20 ms, where SE takes 3.5 and 18.5.
- `AVIStreamGetFrame` of uncompressed video: 5.8 ms against 3.6 for a frame
  of 230 KB, the file's reading.
- Seeks decode the frame at once, SE leaves that to the next `Run`.

Indeo 3 is not in the tables: the one file at hand is put together by
`scripts/mkiv32.py`, and SE's codec gives other pictures for it. Ours takes
2.8 ms for a frame of 160x120 to 16 bits, a quarter of the time before.

## Tests

`AVITEST /T` (in `C:\VIDEO` on `test.img`, after RMTEST) opens four AVI files
from `tests/video/`. `scripts/mkvideo.sh` uses FFmpeg for the first
three. The files are committed so CI can run without FFmpeg.

| File | Video | Audio |
|---|---|---|
| `CVID.AVI` | Cinepak 160x120, 10 frames | IMA ADPCM 22050 Hz, 660 Hz tone |
| `MSVC.AVI` | Video 1, RGB 5-5-5, 128x96, 8 frames | MS ADPCM 22050 Hz, 880 Hz |
| `RLE.AVI` | RLE8 128x96, 8 frames | 8-bit PCM 11025 Hz, 550 Hz |
| `IV32.AVI` | Indeo 3 160x120, 6 frames (intra, inter, null), put together by `scripts/mkiv32.py` (FFmpeg has no Indeo 3 encoder) | none |

It checks file and stream information, formats, key frames, every frame
in the native format by CRC-32 against FFmpeg's decoders
(`tests/video/frames.h`: bit-exact), frames again after seeking
backwards, the other output formats (32, 24, 16 as 5-5-5 and 5-6-5, 8
dithered) against the native one within what they can hold, the frames of
`IV32.AVI` (`tests/video/iv32.h`) the same way, audio read in
pieces across chunks against the stored bytes, the compression manager
(`ICInfo`, `ICOpen`, `ICGetInfo`, `ICLocate`, `ICGetDisplayFormat`,
`ICImageDecompress`) and DrawDib into a 32-bit DIB section and stretched
onto the screen. At 8, 16, 24 and 32 bits it draws `CVID.AVI` in its own
size onto the screen and into a bitmap and compares all pixels, then a part
of the picture, a frame under another window and with a clip region, and
one after a stretched drawing; an MCI video must show the same after a
change of the display mode as without one (`AVITEST /T /S` is this alone, it runs on
QEMU's Cirrus card too, where the picture is in video memory; it passes on SE,
which refuses to draw a part). Then the wave mapper: `CVID.AVI`'s IMA ADPCM and
`MSVC.AVI`'s MS ADPCM sound played with `waveOutOpen(WAVE_MAPPER)` in three
headers (queries, `WAVE_FORMAT_DIRECT` and device 0 refusing ADPCM, the
order of `WOM_DONE`, the time it takes, the position in samples and bytes,
a reset), and `MSVC.AVI`'s sound again as a WAVE file in memory through
`PlaySound`. With MSACM32 it converts each file's sound to 16-bit
PCM, fed in pieces of 1500 bytes as a player would, against the expected
samples (`frames.h`), and runs the PCM converter on the result (twice the
rate in stereo, then back as 8-bit mono, checked sample by sample). Through
MCI it opens `CVID.AVI`, checks status, capability and where, plays it into
its own window and compares the picture it ends on with frame 9 as
DrawDib draws it, seeks and plays a part in milliseconds with a
notification, stops a play (aborted notification), then plays `MSVC.AVI`
full screen and `RLE.AVI` through `mciSendCommand`, then `RLE.AVI` again
in an MCIWnd (length, device, size, a play to its end, home, ms, a
command string, a step). `test-qemu.sh` finds
their tones (660, 880 and 550 Hz) in QEMU's recording of the card. It prints a speed line (Cinepak 160x120 decoded and
drawn on the 8-bit desktop, frames per second; QEMU's numbers do not mean
much). Then MPEG-1: it registers MPGFILE.DLL, opens `MPEG1.MPG` with
`AVIFileOpen`, compares every frame and every 16th sample with FFmpeg's
decoding as `MPEG1.REF` holds it (8 x 8 block averages; within 3 and 4),
reads B pictures out of order, asks for 32-bit frames, prints a decoding
speed, and plays the file through MCI (its 1650 Hz tone is checked in
the recording too). In the same way it reads, compares (within 1) and plays
`JOINT.MP3` (44.1 kHz joint stereo with clicks that need short blocks, and an
ID3 tag) and `LOW.MP3` (11 kHz mono), then takes the MP3 sound of `MP3.WAV`
through `acmFormatSuggest` and an ACM stream in pieces of several sizes, once
more with damaged bytes, and checks G.711 by values of the standard. The host test `mpgtest` (in `make hosttest`) runs the
decoders on `MPEG1.MPG`, `STEREO.MPG` (200x90, three B pictures in a row,
stereo), `TONE.MP2` and the three MP3 files against their `.REF` files, with every frame read
out of order as well, in every output format, and with damaged data; it
checks the IDCT by IEEE 1180. `make check-mpeg` runs it twice, with MMX and
without.

On Windows 98, run `AVITEST /AVI` with the four AVI files to skip the
MPEG test and avoid registering MPGFILE.DLL. AVITEST writes `AVITEST.LOG`
there. See [the file list for a full run](../testing/graphics.md#video).

`QZTEST /T` (after AVITEST) registers QUARTZ.DLL as setup would, makes
the graph through `CoCreateInstance` and renders `CVID.AVI` into a child
window: sizes, duration, states, the window's position, volume; a run to
the end timed, with the event handle, `WaitForCompletion`, `GetEvent` and
the notify window message; the picture it ends on against frame 9 by CRC
(`GetCurrentImage`); a run to a stop position of 0.3 s; a seek while
paused and frame 5; destination rectangles; full screen mode for the rest
of the file and back; the window going away with the graph. Then
`MSVC.AVI` in the graph's own window, and `RLE.AVI` stopped part way (no
`EC_COMPLETE`). Then AMSTREAM: `CVID.AVI` as a multimedia stream with
its sound, into a 32-bit surface of the test's, `Update` frame by frame
to the end of the stream (timed, the end of stream event), the picture
against `IGetFrame`'s frame drawn by DrawDib, a seek to frame 5, and a
sample on a surface of the stream's own. `MP3.WAV` and `JOINT.MP3` run to
their end in a graph, and `IAudioMediaStream` gives all of their samples, once
as they are and once converted to 11 kHz with 8 bits. It runs on Windows 98 with
DirectX Media too (`QZTEST.LOG`).

## Not yet

- The wave mapper for waveIn (recording into ADPCM).
- In AMSTREAM, write streams; in QUARTZ, filters a program can see and
  connect, and the `IFilterGraph2` and `IVideoFrameStep` interfaces.
- The ACM: GSM 6.10, TrueSpeech and the speech codecs of Lernout & Hauspie,
  which SE has; encoding of any kind.
- MPEG audio Layer I, MPEG-2. Indeo is out (no free decoder); a
  user's own Indeo codec works through `[drivers32]`.
- Speed: measurements of videos on real machines and with files
  made by Intel's Indeo 3 encoder.
