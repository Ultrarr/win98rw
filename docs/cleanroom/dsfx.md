# DirectSound 8 effects: SetFX, GetObjectInPath and the standard DMOs

DirectX 8 lets a program put effects on a DirectSound secondary buffer:
it creates the buffer with `DSBCAPS_CTRLFX`, calls
`IDirectSoundBuffer8::SetFX` with a list of effect classes, and then
reaches each effect's parameter interface through
`IDirectSoundBuffer8::GetObjectInPath`. Each effect is a DirectX Media
Object (DMO), a COM object that processes sound in place. DirectX 8 ships
nine of them (chorus, compressor, distortion, echo, flanger, gargle,
I3DL2 reverb, parametric equalizer, Waves reverb). Code:
`w32/dsound/fx.c` (the buffer side), `w32/dsdmo/` (DSDMO.DLL, the nine
effects: `dmo.c` the COM objects, `fx.c` the sound processing). Tests:
DSTEST 72-97, Wine's `dsound:dsound8` (`test_effects` and the rest) and
`dsdmo:dsdmo`.

Sources, all public: the DirectX 8 SDK documentation of
`IDirectSoundBuffer8::SetFX`, `GetObjectInPath`, `AcquireResources`,
`DSEFFECTDESC`, the `DSFXR_*` result codes, the `IDirectSoundFX*`
interfaces and their `DSFX*` parameter structures with their ranges and
defaults, and of the DMO interfaces (`IMediaObject`,
`IMediaObjectInPlace`, `IMediaParams`, `IMediaParamInfo`, `DMO_MEDIA_TYPE`,
`MP_PARAMINFO`, the envelope curves); the declarations in the public
headers `dsound.h`, `mediaobj.h` and `medparam.h` (as in mingw-w64),
including the 30 `I3DL2_ENVIRONMENT_PRESET_*` values; the I3DL2 (IA-SIG
Interactive 3D Audio Rendering Guidelines Level 2.0) description of the
reverb parameters; Robert Bristow-Johnson's "Audio EQ Cookbook" for the
filter sections; general DSP literature on feedback delay networks
(Jot, Stautner and Puckette); and the behaviour that Wine's conformance
tests `dsound:dsound8` and `dsdmo:dsdmo` record from Windows. Points
marked "our choice" are not specified there.

## The buffer side (DSOUND.DLL)

- `DSBCAPS_CTRLFX` is for secondary buffers only: a primary buffer with
  it is `DSERR_INVALIDPARAM`. The format must be PCM 8 or 16 bits or IEEE
  float 32 bits, one or two channels, else `DSERR_INVALIDPARAM` (our
  choice: the formats the standard effects take). A buffer shorter than
  `DSBSIZE_FX_MIN` milliseconds is `DSERR_BUFFERTOOSMALL`.
- `DuplicateSoundBuffer` of a `CTRLFX` buffer is `DSERR_INVALIDCALL`.
- `SetFX(n, desc, results)`, checked in this order:
  1. the buffer has no `CTRLFX`: `DSERR_CONTROLUNAVAIL`;
  2. `n > 0` with no `desc`, `n == 0` with a `desc` or `results`, or a
     `dwSize` that is not `sizeof(DSEFFECTDESC)`: `DSERR_INVALIDPARAM`;
  3. the buffer is playing or locked: `DSERR_INVALIDCALL`;
  4. the effects set before are released (`n == 0` stops here, `DS_OK`);
  5. each effect: `DSFX_LOCHARDWARE` gives `DSERR_FXUNAVAILABLE` with
     `DSFXR_FAILED` (no hardware effects); otherwise the class is created,
     given the buffer's format as input and output type, and asked for
     `IMediaObjectInPlace`. Every effect is in software:
     `DSFXR_LOCSOFTWARE`.
  6. If one fails, all are released; `results` says `DSFXR_PRESENT` for
     those that worked and `DSFXR_UNKNOWN` for the one that failed, and
     the return is that effect's error (`REGDB_E_CLASSNOTREG` for an
     unknown class).
- The class is made with OLE32's `CoCreateInstance` (in-process). If OLE32
  is not loaded or the class is not registered, the nine standard classes
  are made straight from DSDMO.DLL's `DllGetClassObject` (our choice:
  effects work without COM initialised).
- The DMO media type: major type Audio, subtype PCM or IEEE_FLOAT,
  `FORMAT_WaveFormatEx`, fixed-size samples, `lSampleSize` the block
  alignment, the `WAVEFORMATEX` as format block.
- `GetObjectInPath(guid, index, iid, out)`: `guid` is an effect's class or
  `GUID_All_Objects`; `index` counts the matching effects from 0. The
  effect is asked for `iid`. Nothing found: `DSERR_OBJECTNOTFOUND`, `*out`
  left as it was. No `CTRLFX`: `DSERR_CONTROLUNAVAIL`.
- `AcquireResources` is for `DSBCAPS_LOCDEFER` buffers that are not
  playing; it places the buffer and its effects in software. After it (or
  after `Play`) `GetStatus` reports `DSBSTATUS_LOCSOFTWARE`.

### Processing in the mixer

The mixer reads an effects buffer from a second copy of its sound, the
processed copy, kept a little ahead of the play position (our choice):
before mixing a piece it runs the effects over the frames it is about to
read that are not processed yet, one effect after the other, each with
`IMediaObjectInPlace::Process(bytes, data, 0, DMO_INPLACE_NORMAL)` (time
stamp 0: our choice). A DMO without in-place processing would go through
`ProcessInput`/`ProcessOutput`. `Play` and `SetCurrentPosition` restart
the processed copy at the new position, and `Play` sends each effect
`Discontinuity`. At the end of a non-looping buffer the effects' tails
(echoes, reverb) are cut off with the buffer (our choice).

## The effect objects (DSDMO.DLL)

DSDMO.DLL (base 6B400000h) imports only KERNEL32; `CoTaskMemAlloc` and
`CoTaskMemFree` are looked up in OLE32 when a media type is handed out.
Each class supports aggregation (a non-delegating `IUnknown`; an outer
object asking for anything but `IUnknown` gets `E_NOINTERFACE`, as
Wine's test records), and gives
`IMediaObject`, `IMediaObjectInPlace`, `IMediaParams`, `IMediaParamInfo`
and its `IDirectSoundFX*` interface (the I3DL2 reverb also its preset and
quality calls).

- **Types.** One input and one output stream. Accepted: Audio,
  PCM 8/16 bits or IEEE float 32 bits, 1 or 2 channels, `WAVEFORMATEX`;
  the Waves reverb takes no 8-bit. Input and output type must match.
  `GetInputType`/`GetOutputType` offer none (`DMO_E_NO_MORE_ITEMS`).
  Processing without both types is `DMO_E_TYPE_NOT_SET`.
- **Streaming.** `ProcessInput` holds one buffer until `ProcessOutput`
  takes it (`DMO_E_NOTACCEPTING` meanwhile); `Flush` drops it.
  `Discontinuity` clears the effect's state (delay lines, envelopes):
  our choice.
- **Parameters.** `GetAllParameters`/`SetAllParameters` use the `DSFX*`
  structure; a value out of its documented range is `E_INVALIDARG` and
  changes nothing. `IMediaParams` sees the same values as parameters
  numbered in the structure's order; `GetParamInfo`/`GetParamText` give
  their type, range, default and unit. Envelopes (`AddEnvelope`) with the
  jump, linear, square, inverse-square and sine curves are applied at the
  time stamps `Process` is called with; `FlushEnvelope` drops them.
  Defaults are the documented ones.
- **I3DL2.** `SetPreset` takes the 30 environment presets (the header
  values); `GetPreset` returns the last one set (our choice; default
  `DSFX_I3DL2_ENVIRONMENT_PRESET_DEFAULT`). `SetQuality` 0–2: 0 and 1
  use 4 delay lines, 2 uses 8 (our choice).

### How the sound is processed

All processing is integer (16-bit samples, Q15 gains, Q26 filter
coefficients with 64-bit sums) so it runs on a 486 or a Pentium MMX
without the FPU in the sample loop; the FPU only works out coefficients
when parameters change. Every design below is our choice; the documents
only name the parameters.

- **Gargle:** amplitude modulation from 0 to 1 by a triangle or square
  wave at the rate.
- **Chorus, flanger:** a delay line read at a delay that a triangle or
  sine LFO swings by depth % around the delay, linear interpolation
  between samples, feedback from the delayed signal, the right channel's
  LFO shifted by the phase parameter; wet/dry mix.
- **Echo:** one delay line per channel with feedback; pan delay sends each
  echo to the other side; wet/dry mix.
- **Distortion:** one-pole low-pass at the pre-low-pass cut-off, a soft
  clipper `y = x(1+k)/(1+k|x|)` whose knee hardens with the edge, then a
  band-pass section at the post-EQ centre and bandwidth, then the gain.
- **Compressor:** level followed per sample on the louder channel with
  the attack and release times; the gain is worked out every 16 frames
  from threshold and ratio and moves there linearly; the sound is delayed
  by the pre-delay; output gain.
- **Parametric EQ:** one peaking biquad (RBJ cookbook) at the centre,
  bandwidth in semitones, gain; the centre is kept below a third of the
  rate.
- **I3DL2 reverb, Waves reverb:** a feedback delay network of 4 or 8
  delay lines mixed back through a Householder matrix, each line's gain
  set so the sound falls 60 dB in the decay time, a high-frequency shelf
  in each loop for the high-frequency decay ratio, all-pass diffusers
  before it. The I3DL2 reverb adds early reflections (taps of a delay
  line of the input, at the reflections delay and level), the room and
  room-HF levels at the input, and the density and diffusion parameters;
  `RoomRolloffFactor` is ignored (no distance here). The Waves reverb mixes
  the reverb at its reverb mix level with the input at its input gain.

## CPU cost

DSTEST 72-74 (`W98RW_FxBench`) report milliseconds of CPU per second of
22 kHz stereo sound for each effect; see `docs/directx/dsound.md`.
