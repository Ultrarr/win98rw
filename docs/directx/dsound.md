# Our DSOUND.DLL (stage DX-3)

`DSOUND.DLL` (`w32/dsound/`) is DirectSound 1 to 8 with a software mixer,
the HEL. It is a private DLL at 6B000000h (each process has its own copy),
with the export ordinals of Windows 98's. It does not drive a chip
itself: it asks `WINMM.DLL` for the card (`W98RW_Snd*` in
`w32/winmm/sndapi.c`), opens it at the primary buffer's format and mixes
into the card's DMA ring ahead of its play position. WINMM's chip
drivers (Sound Blaster and ESS, WSS codecs and OPL3-SA, AC'97, DS-XG in
its SB mode) therefore serve both `waveOut` and DirectSound.

With a native driver, WINMM first asks the [registered DirectSound
VxD](../cleanroom/vxd-services.md#20-the-directsound-devices-services-for-sound-vxds) for the primary on
the wave device's node. On success `W98RW_SndRing` gives the mixer
the VxD's mapped buffer, `W98RW_SndDriver` reports `dsound`, and
`GetCaps` reports `DSBCAPS_LOCHARDWARE` on the primary. A driver that
mixes itself also gets the [secondary buffers](#hardware-buffers); the
mixer handles the rest. Without a suitable primary the native
driver gets wave headers and `GetCaps` on the device reports
`DSCAPS_EMULDRIVER`. A format change reopens the card and tries the
new format on the VxD again.

| File | What it holds |
|---|---|
| `ds.c` | the device object, the card that all objects share, enumeration, the table of classes (the class factory is `w32/lib/com.c`) |
| `buf.c` | primary and secondary buffers, their notifications and `IKsPropertySet` |
| `ds3d.c` | the 3D buffer and the listener, and the gains that a place in space gives |
| `dsfmt.c` | the formats of buffers, the nearest one the card has |
| `capture.c` | capture: `IDirectSoundCapture`/`8`, capture buffers with notifications, `IDirectSoundFullDuplex`, on WINMM's `waveIn` |
| `hw.c` | secondary buffers that the card's driver plays |
| `mix.c` | the mixer around the kernels: gains, positions, the lead ahead of the card, the foreground, notifications, its thread; kernel choice; `W98RW_DsMixBench` |
| `mixk.h`, `mixk.c` | the integer kernels: one buffer into the accumulator, the sum at half the rate into it, the accumulator into the ring |
| `mixmmx.c` | the MMX kernels, the same results |
| `fx.c` | DirectSound 8 effects: `SetFX`, `GetObjectInPath`, `AcquireResources`, the processed copy the mixer reads ([cleanroom/dsfx.md](../cleanroom/dsfx.md)) |

The nine standard effects are DMOs in `DSDMO.DLL` (`w32/dsdmo/`, base
6B400000h), registered by `w32/directx/DIRECTX.INF`.

### Several DirectSound objects

A process may create any number of DirectSound objects on the same
device; they share one card (one `struct dscard` per process): the first
object to need it opens WINMM's card, the others join, the last one to
close it closes it. The mixer mixes the buffers of every object into the
one ring. `SetFormat` on any primary buffer reopens the card at that
format for all objects; while the window of one at `DSSCL_WRITEPRIMARY`
is in front, the buffers of all are lost.

### Several programs

As on [Windows 98 SE](../testing/sound.md#two-programs-with-directsound-against-windows-98-se),
any number of programs (up to 32) may have DirectSound open and all are
heard. `waveOutOpen` gives `MMSYSERR_ALLOCATED` as long as one of them
has a DirectSound object, and `DirectSoundCreate` gives `DSERR_ALLOCATED`
while a wave device is open.

WINMM opens the card once for all of them. What they know of each other
is `struct sndshare` (`w32/lib/sndshare.h`) in WINMM's shared memory: the
processes, the ring's state and a table of the DirectSound objects that
have a level, with the thread of their window. Each program's DSOUND
mixes its own buffers on its own thread:

- One program writes into the ring directly, as before.
- With two or more, each hands its mixed blocks to `W98RW_SndAdd`, which
  adds them (clipped) to what another one wrote at the same place and
  copies the rest. A program with nothing to be heard writes nothing.
  WINMM's functions are not interrupted, so each addition is one step.
- The sticky buffers of every program look at the whole table: they are
  silent while the window in front belongs to any DirectSound object with
  a level.

The card has the primary format of the program that was in front last
(`leader`). `SetFormat` in another one returns `DS_OK`, its `GetFormat`
gives that format, and the card changes to it when the program comes to
the front (`mix_sync`). The other programs go on in the new ring from
where they are and resample to its rate. A WDM driver's handles and a
VxD's ring belong to the process that opened the card, so that process
closes it first (`W98RW_SndGive`, within 10 ms) and the new leader opens
it. If the owner ends, a program that is left goes on with the card.

The primary buffer's volume and play status are one for all programs.

## Hardware buffers

Some drivers mix in the chip: SBPCI128 has 32 voices, DS-XG 22, Vortex 2
96. Such a driver gets a secondary buffer of its own for each of ours, so a
sound starts at `Play` and not behind what the mixer wrote ahead. The rules
are [those measured on Windows 98 SE](../testing/sound.md#hardware-buffers-against-windows-98-se):

| Buffer made with | Where it plays |
|---|---|
| nothing about the place | hardware while there is a voice, else software |
| `DSBCAPS_LOCHARDWARE` | hardware, or `DSERR_ALLOCATED` when no voice is free |
| `DSBCAPS_LOCSOFTWARE` | software |
| both | `DSERR_INVALIDPARAM` |
| `DSBCAPS_LOCDEFER` | no place until `Play` or `AcquireResources` |
| `DSBCAPS_CTRLPOSITIONNOTIFY` | software; with `LOCHARDWARE` `DSERR_CONTROLUNAVAIL` |
| `DSBCAPS_CTRLFX` | software |
| a rate the driver does not play | software |

`hw.c` holds what the driver's buffer needs from DirectSound. It calls
`W98RW_SndBuf` of WINMM, which calls the
[kernel](../cleanroom/vxd-services.md#secondary-buffers), which calls the
driver.

- **Memory.** The program writes straight into the memory that the driver
  plays: its own (SBPCI128) or some the kernel gave it (DS-XG).
- **Volume and pan** are the buffer's own, the primary's, the focus and the
  3D gains added up, in hundredths of a decibel. We do 3D for these buffers,
  as left and right volume, at [levels](../testing/sound.md#3d-levels) near
  those of SBPCI128's driver on SE; a driver's own 3D is not used.
- **Focus.** A buffer that must not be heard goes on at the lowest volume.
- **Primary format.** With a new format the primary buffer is released and
  made again while the driver stays open, so the secondary buffers keep
  playing.
- **`LOCDEFER`** buffers live in our memory until they are placed; then the
  data is copied. They stay where they were put.
- **Several programs.** The table of driver buffers is the kernel's, each
  entry with its program. When a program ends, its buffers are released
  first, then the card.

Three choices differ from SE:

- `GetCaps` leaves out `DSCAPS_CERTIFIED`, which SE sets for these drivers:
  it says that Microsoft tested the driver on that system.
- `GetCurrentPosition` of a stopped sound gives 0 for the write cursor too.
  SE leaves the last value of the driver there on SBPCI128.
- On DS-XG `Play` without `DSBPLAY_LOOPING` works on a buffer that loops:
  it plays to its end. On SE this driver answers `DSERR_GENERIC`.

## The mixer

Every playing secondary buffer that the driver does not play is mixed into a 32-bit stereo accumulator
of up to 256 frames, 16 at a time: its samples (8, 16, 24 or 32 bits or 32-bit float, 1 to 8
channels; see "Buffer formats") are resampled
to the card's rate, scaled by the buffer's volume and pan (hundredths of
dB turned into Q15 gains from a table) and by its 3D gains, and added.
The sum is clipped to 16 bits and written into the ring as the card's
format (8 or 16 bits, mono or stereo). All of it is integer fixed point:

    sample   8 bit: (b - 128) * 256, 16 bit: as is
    resample s + ((s' - s) * (frac >> 2) >> 14)   frac: 1/65536 of a frame
    gain     s * g >> 15                          g: Q15, 0..32768
    clip     to -32768..32767; 8-bit output (v >> 8) + 128

A buffer at exactly half the card's rate (11 kHz sound on a 22 kHz card,
as most games have it) is added frame by frame, without interpolation, to
a second accumulator at half the rate. That one is interpolated once for
all such buffers together (`twice_*`). A buffer whose gains are both zero
only moves on.

On a 486 the mixer takes the nearest frame instead of interpolating; the
Pentium and later CPUs interpolate linearly.

### Buffer formats

A buffer's format is checked as DirectSound 8 checks it (`fmt_check` in
`dsfmt.c`): PCM of 8, 16, 24 or 32 bits, 1 to 8 channels, `nBlockAlign`
exact and `nAvgBytesPerSec` not 0. A plain `WAVEFORMATEX` has one or two
channels; more need `WAVEFORMATEXTENSIBLE` (PCM or IEEE float subformat,
valid bits not above the bits). 32-bit float also comes as
`WAVE_FORMAT_IEEE_FLOAT`. 8- and 16-bit mono and stereo buffers go
through the fast kernels below; any other format goes through one
generic C loop (`run_wide`): 24- and 32-bit samples keep their top 16
bits, float samples are scaled and clipped, and of more than two
channels the first two (front left and right) are heard.
`GetFormat` gives the program's format back as it was set, the whole
`WAVEFORMATEXTENSIBLE` included. The primary buffer's `SetFormat` takes
any format tag of that shape; the card plays the nearest PCM format it
has, at most 16-bit stereo. `GetFormat` of the primary gives the
program's format back when the card plays it or when the card has none
like it (wider, float, extensible); a plain PCM format the card lacks
reads back as the card's own, and so does any format in
`DSSCL_WRITEPRIMARY`, where the program writes the card's own format.
Buffer sizes are rounded up to whole frames.

DirectSound 8 objects refuse 3D buffers that are stereo or have
`DSBCAPS_CTRLPAN`; the older interfaces take both. `IKsPropertySet`
comes from secondary buffers and from a 3D primary buffer (and its
listener), as on Windows 98.

### 3D levels

`gains_3d` (`ds3d.c`) follows [what is heard from SE](../testing/sound.md#3d-levels):

    distance  1 / (1 + rolloff * (d / min - 1)), d up to the maximum distance
    s         how far the sound is to one side, 0 to 1
    far side  (1 - s) ^ 1.5 in the mixer, 1 - s in a driver's buffer
    both      0.57 in the mixer

`DS3DMODE_DISABLE` plays at the level of a plain buffer. An object without a
primary buffer has the default listener. There are no cones, no Doppler effect
and no filtering behind the listener yet.

### Deferred 3D settings and focus

Both follow [what Windows 98 SE does](../testing/sound.md#deferred-3d-settings-and-focus-against-windows-98-se).

A 3D setting made with `DS3D_IMMEDIATE` is heard at once. With
`DS3D_DEFERRED` it waits in a second copy (`d3d` of a buffer, `dlis` of
the listener) with one bit per setting, and neither the getters nor the
mixer see it. `CommitDeferredSettings` takes what waits on the listener
and on all buffers of its DirectSound object in one step under the
mixer's lock. A waiting value stays for the commit when the same setting
is made at once in between, and the commit then replaces the newer one.
Setting something else, `Stop` and `Play` do not publish it either, and a
duplicate gets only the values in force. Any other apply value is
`DSERR_INVALIDPARAM`.

`SetCooperativeLevel` remembers the thread of the window it is given
(`tid`), also for a child window and after the window is destroyed.
Every `mix_update` compares it with the foreground window's thread:

| Buffer made with | Heard while |
|---|---|
| neither flag | a window of that thread is in front |
| `DSBCAPS_STICKYFOCUS` | the same, or the window in front is not of a thread that another DirectSound object named |
| `DSBCAPS_GLOBALFOCUS` | always |

A buffer that is not heard plays on: its status, cursor, notifications
and the end of a one-shot are the same (`skip` in `mix.c` moves it
without mixing; one with effects is mixed at gain 0, so that the effects
go on). The desktop window belongs to no thread here, so a
program that names it hears only global and sticky buffers. A NULL window
is `DSERR_INVALIDPARAM`, and a secondary buffer does not play before the
first `SetCooperativeLevel` (`DSERR_PRIOLEVELNEEDED`).

A program at `DSSCL_WRITEPRIMARY` loses the primary buffer with the
foreground: the mixers have the ring again, `GetStatus` gives
`DSBSTATUS_BUFFERLOST`, and `Lock`, `Play`, `GetCurrentPosition` and
`Restore` give `DSERR_BUFFERLOST`. Once its window is back in front,
`Restore` and `Play` start it again. Asking for that level without the
foreground is `DSERR_OTHERAPPHASPRIO`.

While such a program is in front, nothing is mixed. The sound buffers of
every program, its own too, and the primary buffers of the other objects
are lost: the status is `DSBSTATUS_BUFFERLOST`, and `Lock`, `Play`,
`Stop`, `GetCurrentPosition` and `SetCurrentPosition` give
`DSERR_BUFFERLOST`. They keep their position and data. `Restore` works as
soon as no such program is in front. When it comes to the front again,
they are lost again, also before it has restored its own primary.

Two differences from SE are left. The primary's `GetStatus` says playing
while a sound buffer plays, where SE says so only after `Play` on a
primary buffer. The default primary format is 22050 Hz, 16-bit stereo,
SE's is 8-bit.

### Locks and reference counts

`Lock` keeps the pieces it gave out (up to 32 per buffer, `lock_*` in
`buf.c`): a piece already locked cannot be locked again, a refused lock
returns NULL pointers, and `Unlock` takes each pointer only if it starts
a locked piece (its size is not looked at). The first pointer that does
not ends the call with `DSERR_INVALIDPARAM`, as on Windows. Each
interface of a buffer (`IDirectSoundBuffer`, the 3D buffer or listener,
`IDirectSoundNotify`, `IKsPropertySet`) counts its own references; the
buffer goes when all of them are at 0. The primary buffer is playing
(`GetStatus`) while the program called `Play` on it (which needs
`DSBPLAY_LOOPING`) or a sound buffer plays.

### The ring, the lead and late mixing

The VxD chooses its ring size (32 KiB on ES1688, 24 KiB on CM8338) and may
have fewer formats than asked: DirectSound then converts
(`W98RW_SndFormat`). `W98RW_SndLock` and `W98RW_SndUnlock` go round each write
for drivers that want their primary locked. WINMM's own ring is 64 KiB (`w32/winmm/card.c`; 32 KiB where DOS memory has
no 64 KiB-aligned room for it): about 0.37 s of 44.1 kHz 16-bit stereo.
`waveOut` and MCI waveaudio fill all of it ahead of the card, up to a
guard behind its position, so a program or a system held up for that
long is still heard without a gap. `waveOutReset` drops what was written
after the guard; `waveOutPause` pauses the chip, and what was written
plays on after `waveOutRestart`.

The mixer stays only its lead ahead of the card (40 ms, growing in 20 ms
steps each time it was late, up to 16 KiB), so `Stop`, volume and pan
are heard soon. Behind the mixed part the ring is silence up to the
guard (`silence_ahead` in `mix.c`): when the mixer runs late anyway, the
card plays silence there and not the sound of one ring ago, and the
buffers skip what the card played meanwhile. DSTEST check 29 looks at
the ring for it.

### Playback start latency

This is about buffers of the mixer; [a driver's buffer](#hardware-buffers)
starts at once. `Play` schedules a secondary buffer after the audio already mixed into
the primary ring. This includes any silence queued while the mixer was
idle. We keep the same adaptive lead for the first sound and for ongoing
playback. This gives the mixer time to recover from scheduling delays,
reduces the risk of gaps and keeps a single mixing path.

DSTEST check 42 measures the time from calling `Play` until the test
observes that playback has stopped. This includes the wait to start
and the time until the next status check. The [SB16 recordings](../testing/sound.md#native-windows-98-sound-drivers)
measure the duration of the tone separately.

### The mixer's thread

When a process opens the card, `mix_run` in `mix.c` starts a DirectSound
thread at `THREAD_PRIORITY_TIME_CRITICAL`. It sleeps 10 ms between
mixing attempts, 20 ms while no buffer plays. The program's DirectSound
calls take the same lock. They read where the card is (`mix_look`), end
the buffers that were played out and set the events that are due. They
mix only when less than 25 ms of the lead is left, that is, when the
thread did not come by. A game makes such calls many times per frame, and
each of them used to mix what little had become free. `mix_look` does
the whole `mix_update` when another program has DirectSound open, when an
object is at `DSSCL_WRITEPRIMARY` or when the ring is not ours. If thread
creation fails, only the calls drive the mixer.
Nothing else does. In particular WINMM's pump does not mix for
DirectSound on whichever thread of the program enters WINMM
(`timeGetTime`, the idle hook). A program may suspend its main thread
from a timer callback and then call DirectSound from the callback. The
Miles Sound System of MechWarrior 2 does this every 5 ms. If the main
thread is suspended in the middle of mixing, it holds DirectSound's
lock, so the callback waits for ever and the main thread stays
suspended: that stopped the game's menu with a Sound Blaster 16. The mixer's
thread only tries the lock and comes back 10 ms later when a program's
thread holds it. While the card is open DSOUND asks for a 10 ms timer
period (`timeBeginPeriod`), so that the thread wakes on time. DSTEST
check 98 is that timer callback.

On a WDM driver WINMM hands the ring to the driver in 20 ms pieces, up
to three ahead of the hardware. The mixer writes after what was handed
over (`W98RW_SndPlayed`), but the play cursor and the end of a one-shot
buffer follow what the hardware played (`W98RW_SndHeard`). With the
mixer running every 10 ms the pieces are always handed over early, and
a one-shot buffer ended about 50 ms before the hardware reached its end
until the two were told apart (DSTEST check 42 on `wdmsnd`).

### Kernels

The loops over the samples are separate functions, the kernels
(`mixk.h`). A buffer is mixed in runs: `mixk_safe()` computes how many
output frames can be mixed before the buffer's end needs a look (the
frame after the current one for the interpolation, a wrap, the end of a
one-shot buffer); such a run goes through a loop specialised for the
buffer's format, interpolation and unity gain, with nothing checked
inside. The frames near the end go one at a time through `mixk_one()`.

There are two sets of kernels, picked once when the mixer starts:

- **integer** (`mixk.c`): every CPU; 16 loops (4 formats, nearest or
  interpolating, unity gain or not).
- **MMX** (`mixmmx.c`): chosen when CPUID reports MMX (Pentium MMX,
  Pentium II/III, Crusoe, also in the 486 build). Four ways through a
  buffer: at the card's rate (eight samples per step), at half of it, at
  any rate with interpolation and without (two frames per step). The
  interpolation is a `pmaddwd` of (s, s') with (1 - f, f), whose words
  wrap at 1.0 by themselves (`paddw`). The gains are a `pmaddwd` of
  (s, x) with (g, 0). A gain of 32768 does not fit a signed word, so the
  mixer uses it only for both sides at once, where 16384 and a shift by
  one bit less do the same. Clipping is `packssdw`.

The MMX kernels compute exactly the same numbers as the integer ones,
bit for bit. `tests/host/mixtest.c` (`make hosttest`) checks this for
200,000 random cases (formats, positions, rates from 100 Hz to 100 kHz,
gains, loops and one-shots, full-scale samples) against a plain mixer
that does one frame at a time, the clipping loops for 50,000 and `twice_*` for 20,000. On the
target, `DSTEST` mixes the same scene with both kernels and compares
checksums.

`SET W98RW_DSCPU=pentium` uses the integer kernels with interpolation,
`SET W98RW_DSCPU=486` the integer kernels without it (for tests and
comparisons). `test.img` runs DSTEST once as chosen and once with
`W98RW_DSCPU=pentium`. The log shows `dsound: mixer MMX` (or
`integer`, `integer, nearest frame`).

### CPU load

What the mixer and each call cost against Windows 98 SE is in
[the cost of DirectSound calls](../testing/sound.md#the-cost-of-directsound-calls-against-windows-98-se).
The table below is older and measures the kernels alone.

`W98RW_DsMixBench(voices, rate, ms, mode, &sum)` (exported for DSTEST)
mixes a fixed scene: looping buffers of all four formats, every third at
the card's rate and the others resampled, with different volumes and
pans, into a 16-bit stereo ring. Measured under `-icount` (the same
profiles as `make bench`: 486 at 2^5 ns, Pentium MMX at 2^3 ns, Pentium
III at 2^1 ns per instruction), so the numbers are instructions, the same
on every machine. Share of the CPU taken by one second of sound:

| Profile | Mixer | 16 voices 22 kHz | 16 voices 44 kHz | 32 voices 22 kHz | 32 voices 44 kHz |
|---|---|---|---|---|---|
| 486 (31 MIPS) | before, nearest | 44.1 % | 88.3 % | 85.6 % | 171 % |
| 486 | integer kernels, nearest | **27.5 %** | **55.0 %** | **52.4 %** | **105 %** |
| Pentium MMX (125 MIPS) | before, interpolating | 17.3 % | 34.6 % | 34.5 % | 69.0 % |
| Pentium MMX | integer kernels | 9.7 % | 19.4 % | 18.9 % | 37.8 % |
| Pentium MMX | MMX kernels | **6.0 %** | **12.0 %** | **12.1 %** | **24.0 %** |
| Pentium III (500 MIPS) | before, interpolating | 4.3 % | 8.7 % | 8.6 % | 17.2 % |
| Pentium III | integer kernels | 2.4 % | 4.9 % | 4.7 % | 9.5 % |
| Pentium III | MMX kernels | **1.5 %** | **3.0 %** | **3.0 %** | **6.0 %** |

"Before" is the mixer as it was until the kernels came: one generic loop
that fetched each sample through the format's branches and checked the
buffer's end after every frame.

`-icount` counts instructions, not cycles. On a real Pentium MMX the MMX
kernels gain more than the table shows: an integer multiply there takes
about 10 cycles and does not pair, while `pmaddwd` does four multiplies
and starts every cycle. On a real 486 a multiply takes 13 to 42 cycles,
so the 486 numbers are optimistic; a table of gains per 8-bit buffer
would remove the multiplies there (not done yet). DSTEST prints the same
measure on real hardware (see [TESTING.md](../TESTING.md)).

## Effects

A secondary buffer made with `DSBCAPS_CTRLFX` takes effects with
`IDirectSoundBuffer8::SetFX`: chorus, compressor, distortion, echo,
flanger, gargle, I3DL2 reverb, parametric equalizer and Waves reverb,
all in software, any number and in any order. The mixer runs them over a
processed copy of the buffer a little ahead of the play position, so a
buffer with effects costs its effects plus the usual mix. The rules and
the designs are in [cleanroom/dsfx.md](../cleanroom/dsfx.md). The
effects work in integer arithmetic for the weak CPUs.

Their cost (DSTEST 73, `W98RW_FxBench` in DSDMO.DLL: one effect on 22 kHz
16-bit stereo sound), as a share of the CPU, measured under `-icount`
(as the mixer table above; with `-rtc clock=vm`, see below) on the 486
and Pentium MMX profiles. The effects have no MMX code, so the Pentium
III profile runs the same instructions 4 times faster than the Pentium
MMX:

| Effect | 486 (31 MIPS) | Pentium MMX (125 MIPS) | Pentium III (500 MIPS) |
|---|---|---|---|
| gargle | 5.3 % | 1.3 % | 0.3 % |
| chorus | 15.2 % | 3.7 % | 0.9 % |
| flanger | 15.1 % | 3.7 % | 0.9 % |
| echo | 8.7 % | 2.1 % | 0.5 % |
| distortion | 15.4 % | 3.8 % | 1.0 % |
| compressor | 13.3 % | 3.3 % | 0.8 % |
| parametric EQ | 10.1 % | 2.5 % | 0.6 % |
| I3DL2 reverb (quality 2: 8 lines) | 57.3 % | 14.3 % | 3.6 % |
| Waves reverb | 31.9 % | 7.9 % | 2.0 % |

The I3DL2 reverb at quality 0 or 1 uses 4 delay lines instead of 8,
for less. The cost grows with the rate: at 44 kHz it is twice as much.

Measure with the PC speaker as the card (`sound.img` without a sound
chip) under `-icount` only with `-rtc clock=vm`: the speaker's clock
follows the RTC (kernel/pcspk.c), and QEMU's RTC runs in host time by
default, so when the guest's virtual time runs slower than the host the
clock jumps ahead and DSTEST's timings fail.

## Capture

Windows 98 records through DirectSound on a card without a DirectSound
capture driver by emulating it on `waveIn`, and so do we
(`DSCCAPS_EMULDRIVER`). `DirectSoundCaptureEnumerate` lists the primary
capture driver (NULL GUID) and the card's wave input, `GetDeviceID` maps
`DSDEVID_DefaultCapture` and `DSDEVID_DefaultVoiceCapture` to it (as on
Windows 98 SE with DirectX 8.1, a NULL pointer is `DSERR_INVALIDPARAM`;
`GUID_NULL`, an unknown GUID and a default without a card are
`DSERR_NODRIVER`), and
the class factory makes `CLSID_DirectSoundCapture`/`8` and
`CLSID_DirectSoundFullDuplex` objects for `CoCreateInstance`.

A capture buffer is cut into slices of about 10 ms (at most 64); each is
a wave header pointing into the buffer's own memory, so WINMM records
straight into it, and each slice that comes back full is queued again
while the buffer loops. The read cursor is the end of the data in the
memory (the slice being filled counts up to its `dwBytesRecorded`), the
capture cursor is WINMM's position, ahead of it by what the card has
recorded and the pump has not copied yet. Notifications are checked as
each slice comes back; `DSBPN_OFFSETSTOP` fires on `Stop` and when a
buffer without `DSCBSTART_LOOPING` is full. One capture buffer at a time
(one `waveIn` stream). `IDirectSoundFullDuplex` opens a DirectSound
device and a capture device together and fails with `DSERR_ALLOCATED`
on a card that cannot play and record at once.

WINMM's `waveIn` (`w32/winmm/wavein.c`) records into a ring of 16 KB in
DOS memory, with the same pump as `waveOut`, and converts to the
program's format (8 to 16 bits, stereo to mono, the rate by linear
interpolation) when the card records another one. The chips:

| Chip | Input | Duplex |
|---|---|---|
| Sound Blaster 16 | DSP 4 commands `BEh`/`CEh`, the input mixer set to the microphone, line and CD | half: playing or recording |
| Sound Blaster Pro, 2.0 | the time constant and high speed input; Pro: the microphone | half |
| ESS AudioDrive | its extended mode with DMA towards memory | half |
| WSS (AD1848, CS4231, OPL3-SA) | the codec's capture, the microphone with +20 dB | half |
| AC'97 | the PCM-in box of the ICH (and the SiS, nVidia and AMD controllers like it), the ADC rate with VRA, the microphone | full |
| DS-XG | in its SB Pro mode | half |

On a half-duplex card `waveInOpen` gets `MMSYSERR_ALLOCATED` while
something plays, and `waveOutOpen` (or DirectSound) while something
records.

## Property sets

`IKsPropertySet` is on every secondary buffer: a program asks it for EAX
or I3DL2 and gets `E_PROP_ID_UNSUPPORTED` from `QuerySupport`, `Get` and
`Set`, as on a card whose driver has no property sets, and goes on
without them. A primary buffer has it only with `DSBCAPS_CTRL3D`, and so
does its listener.

## Tests

`DSTEST` (`tests/dstest.c`) in CI on QEMU's Sound Blaster 16, WSS codec
and AC'97 plays looping, mixed, re-pitched, streamed and one-shot
buffers that `scripts/wavcheck.py` finds in QEMU's recording, checks
positions, notifications, 3D buffers and the listener, DirectSound 8,
`IKsPropertySet`, then the mixer measure and the MMX/integer comparison,
the effects' cost (72-74) and the effects themselves (75-97: `SetFX` with
all nine, their parameter interfaces, refusals, a tone through them).
Check 99 moves the foreground to a window of another thread and looks into
the card's ring for buffers of each focus kind, and check 100 does so for
[deferred 3D settings](#deferred-3d-settings-and-focus).
Check 101 starts DSTEST a second time (`/C`): its sound must be in the
ring, its window in front silences a sticky buffer, its
`DSSCL_WRITEPRIMARY` takes the buffers away, and after it is terminated
they play again ([several programs](#several-programs)).
Check 103 compares [3D levels](#3d-levels) with a plain buffer's in the ring.
At 2 m and 45 degrees it tests the left and right gains separately on
stereo devices. The PC speaker has one channel. Its expected level is
the average of the two gains (about 16.5% of the plain buffer).
Check 98 suspends the main thread from a 5 ms timer callback and calls
`GetCurrentPosition` there while the main thread keeps calling WINMM
([the mixer's thread](#the-mixers-thread)).

DSTEST check 58 plays a 100 ms mono 3D buffer once. It checks that the
play cursor moves from zero by whole samples while the buffer is playing,
then stops it and checks the status. A one-second deadline catches a
stalled cursor. Check 42 separately measures the end of a one-shot.

`DSHWTEST` (`tests/dsdrv/`) checks [hardware buffers](#hardware-buffers) in
CI, where QEMU has no card that mixes: `DSDRV.VXD` registers a DirectSound
driver that plays by the clock and keeps what it was told, once with memory
of its own and once with ours. DSTEST makes its buffers with
`DSBCAPS_LOCSOFTWARE`, so it tests the mixer on every card. `DSHWPROB`
(`tools/dshwprob/`) shows the rules, times and costs of a card's driver and
runs on Windows 98 SE too.

`RECTEST` (`tests/rectest.c`) checks recording. On `test.img` and
`sound.img` it checks the devices and buffers without recording (SB16,
WSS, AC'97). On `rec.img`, `RECTEST /R` records QEMU's AC'97 input, a
1000 Hz tone that `scripts/test-qemu.sh` feeds in through ALSA's file
plugin: `waveIn` at 22 kHz 16-bit mono and 11 kHz 8-bit stereo, a
looping capture buffer with notifications, and a full duplex object
that plays while it records, each time with the codec's own rates and
then at 48 kHz only. Each recording must be at least half the tone's
energy (Goertzel); in CI it is 99 %. QEMU's other chips have no input,
so recording on the Sound Blaster, ESS and WSS is checked on the laptops
(`RECTEST /P`, [TESTING.md](../TESTING.md)).
