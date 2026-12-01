# Video: Video for Windows, then DirectShow

Stage DX-9 of [plan.md](plan.md), the video part: what games need to play
their intro and cutscene videos. Sources: `w32/msvfw32/` (MSVFW32.DLL),
`w32/avifil32/` (AVIFIL32.DLL), the test `tests/avitest.c` with its videos
in `tests/video/`. Written from the Video for Windows SDK and DDK
documentation (ICM messages, DrawDib, AVIFile), Microsoft's AVI RIFF
reference, and public descriptions of the codecs (MultimediaWiki; FFmpeg,
LGPL-2.1-or-later, as a reference for details). No Microsoft code was
looked at ([CLEANROOM.md](../CLEANROOM.md)).

## How games play video

| Way | Used by | Where in win98rw |
|---|---|---|
| `AVIFileOpen` / `AVIStreamGetFrame` + DrawDib or DirectDraw, `waveOut` or DirectSound for the sound | many DirectX 3-6 games with their own player loop | AVIFIL32 + MSVFW32 (done) |
| `mciSendString("play intro.avi fullscreen")`, `MCIWndCreate` | simple intros, many 1995-1998 games | MCI `avivideo` driver (next) |
| DirectShow: `IGraphBuilder::RenderFile` | DirectX 6+ games, MPEG-1 videos | QUARTZ.DLL (after COM activation) |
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
 our decompressors (codec.c + cvid.c, msvc.c, rle.c) or a codec DLL from
    SYSTEM.INI [drivers32] ("vidc.iv41=ir41_32.dll")
 DrawDib (drawdib.c): DrawDibBegin picks a decompressor and an output
    format for the screen, DrawDibDraw decompresses into its buffer and
    draws with SetDIBitsToDevice / StretchDIBits
```

Both DLLs are private (a copy per process): MSVFW32 at 70000000h,
AVIFIL32 at 70200000h. They export by name, like Windows 98's.

## The compression manager

A decompressor is a driver: a `DriverProc` answering `DRV_LOAD`,
`DRV_ENABLE`, `DRV_OPEN` (with an `ICOPEN`, returns the instance),
`ICM_DECOMPRESS_QUERY`, `_GET_FORMAT`, `_GET_PALETTE`, `_BEGIN`,
`ICM_DECOMPRESS`, `_END`, `ICM_GETINFO` and so on. `ICOpen(type,
handler, mode)` looks for one in this order:

1. functions and drivers the program installed with `ICInstall`;
2. our built-in decompressors (handlers `cvid`; `msvc`, `cram`, `wham`;
   `mrle`, `rle `, BI_RLE8, BI_RLE4);
3. `SYSTEM.INI [drivers32]`, key `vidc.xxxx`: the DLL is loaded and its
   exported `DriverProc` is called just like ours. So a user who installs
   a codec of their own (Indeo from their own copy of Windows 98, for
   example) gets it used by every program.

Handlers compare without case. `ICLocate` tries the handler it is given,
then the format's `biCompression`, then every decompressor in `ICInfo`
order, each with `ICM_DECOMPRESS_QUERY`.

Our choices: the built-in decompressors stand in for Windows' own
ICCVID.DLL, MSVIDC32.DLL and MSRLE32.DLL, so `[drivers32]` entries for
them are not loaded; `VideoForWindowsVersion` returns 040003B6h;
compressing is not built in (`ICCompress` passes the message on, our
decompressors refuse it), `ICCompressorChoose` reports a cancel.

## Our decompressors

All three decompress into 8, 16 (5-5-5, or 5-6-5 with BI_BITFIELDS), 24
and 32 bits per pixel, bottom-up or top-down. Inter frames draw over the
previous picture in the caller's buffer, as Video for Windows expects.

| Codec | Format | Native output |
|---|---|---|
| Cinepak (`cvid.c`) | strips, each with two 256-entry codebooks (V4: 2x2 blocks, V1: one entry stretched over 4x4), luma + one chroma pair per entry, key and inter frames; also the 8-bit palettized variant | 24 bits |
| Microsoft Video 1 (`msvc.c`) | 4x4 blocks bottom-up: skip runs, 1, 2 or 8 colours per block; 8-bit (palette) and 16-bit (RGB 5-5-5) | as stored |
| Microsoft RLE (`rle.c`) | the DIB run-length codes of BI_RLE8 and BI_RLE4, deltas keep the old pixels | 8 bits |

Cinepak keeps each codebook entry already converted to the output format,
so a block is a copy of ready pixels; YUV to RGB is the format's own
(R = Y + 2V, G = Y - U/2 - V, B = Y + 2U).

**8 bits per pixel from true-colour video** (the desktop is 8 bpp today):
the decompressor dithers with a 2x2 ordered dither to a fixed palette, a
6x6x6 colour cube at entries 10-225 and a grey ramp, with the 20 Windows
static colours left in place; `ICM_DECOMPRESS_GET_PALETTE` returns it and
DrawDib realizes it. For Cinepak the dither is done once per codebook
entry, not per pixel. Our choice: a palette set with
`ICM_DECOMPRESS_SET_PALETTE` is refused.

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
stored, other output formats for it are refused; `CLSID_AVIFile` has a
class factory for COM, but objects made through it cannot open a file
(no `IPersistFile`).

## Tests

`AVITEST /T` (on `test.img`, after D3DTEST) opens the three files of
`tests/video/`, made by `scripts/mkvideo.sh` with FFmpeg's encoders and
committed (CI has no FFmpeg):

| File | Video | Audio |
|---|---|---|
| `CVID.AVI` | Cinepak 160x120, 10 frames | IMA ADPCM 22050 Hz, 660 Hz tone |
| `MSVC.AVI` | Video 1, RGB 5-5-5, 128x96, 8 frames | MS ADPCM 22050 Hz, 880 Hz |
| `RLE.AVI` | RLE8 128x96, 8 frames | 8-bit PCM 11025 Hz, 550 Hz |

It checks file and stream information, formats, key frames, every frame
in the native format by CRC-32 against FFmpeg's decoders
(`tests/video/frames.h`: bit-exact), frames again after seeking
backwards, the other output formats (32, 24, 16 as 5-5-5 and 5-6-5, 8
dithered) against the native one within what they can hold, audio read in
pieces across chunks against the stored bytes, the compression manager
(`ICInfo`, `ICOpen`, `ICGetInfo`, `ICLocate`, `ICGetDisplayFormat`,
`ICImageDecompress`) and DrawDib into a 32-bit DIB section and stretched
onto the screen. It prints a speed line (Cinepak 160x120 decoded and
drawn on the 8-bit desktop, frames per second; QEMU's numbers do not mean
much). It runs on Windows 98 too and writes `AVITEST.LOG` there.

## Not yet

- MSACM32.DLL (IMA ADPCM, MS ADPCM, PCM conversion) and the MCI
  `avivideo` driver with `MCIWnd`: `play intro.avi` in a window and full
  screen, sound through WINMM.
- QUARTZ.DLL (filter graph for AVI and MPEG-1, DirectSound and DirectDraw
  renderers) and AMSTREAM.DLL, once COM activation is in.
- MPEG-1 video and MPEG audio layer 2 decoders. Indeo is out (no free
  decoder); a user's own Indeo codec works through `[drivers32]`.
- Speed: MMX paths, a direct 8-bit path for Microsoft Video 1 at 16 bits,
  measurements on the laptops against Windows 98.
