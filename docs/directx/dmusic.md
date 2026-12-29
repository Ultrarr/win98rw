# DirectMusic in win98rw

DirectMusic (DirectX 6.1 to 8 interfaces), part of stage DX-9 of
[plan.md](plan.md). It is built from `w32/dm/` into private DLLs, a copy
in each process:

| DLL | Base | What it holds | Sources |
|---|---|---|---|
| `DMUSIC.DLL` | 71000000h | `IDirectMusic8`, ports, music buffers, the master clock, DLS collections and their instruments | `dmusic.c`, `port.c`, `dls.c` |
| `DMSYNTH.DLL` | 71200000h | the software synthesizer (`IDirectMusicSynth8`) and its sink into DirectSound (`IDirectMusicSynthSink`) | `synth.c`, `syneng.c`, `syndl.c`, `syngm.c`, `syntab.c` |
| `DMIME.DLL` | 71400000h | the performance, audiopaths, segments and segment states, tool graphs, the sequence, tempo, time signature, system exclusive, band, chord, command, style, pattern, motif, mute, wave, sign post and chord map tracks, styles, bands, waves, chord maps, the composer, standard MIDI files | `perf.c`, `perfif.c`, `apath.c`, `seg.c`, `track.c`, `trackld.c`, `style.c`, `pattern.c`, `player.c`, `pitch.c`, `band.c`, `wave.c`, `chordmap.c`, `compose.c`, `harmony.c`, `smf.c`, `graph.c` |
| `DMLOADER.DLL` | 71600000h | the loader with its file and memory streams | `loader.c`, `stream.c` |

Every DLL links `w32/lib/com.c` (class factory, `DllGetClassObject`) and
`dmcom.c` (RIFF chunks in memory, wide strings, object descriptors, the
`IDirectMusicObject` and `IPersistStream` of every object). Windows has
styles, bands, waves and the composer in DLLs of their own (DMSTYLE,
DMBAND, DSWAVE, DMCOMPOS). Here DMIME holds them too, our choice: they
share the tracks' code. The bases 71800000h to 71E00000h stay free.

Sources of the behaviour: the DirectX SDK documentation (the DirectMusic
reference, "DirectMusic File Format", the DirectMusic DDK pages on
synthesizers and sinks), the SDK headers as mingw-w64 ships them
(`dmusici.h`, `dmusicc.h`, `dmusicf.h`, `dmusics.h`, `dmdls.h`,
`dmplugin.h`), the MMA's DLS Level 1 and Level 2 specifications and the
Standard MIDI File specification. No Microsoft code was looked at.
Undocumented choices are marked "our choice" here and in the code.

## Layers

```
 game ── IDirectMusicPerformance8 ── segment states ── tracks (seq, tempo, ...)   DMIME
              │  performance messages, stamped through
              │  segment graph → performance graph → output tool
              │  queued by reference time, delivered at latency + bumper
              ▼
         IDirectMusicPort ─┬─ software synthesizer ── synth sink ── DSOUND       DMUSIC, DMSYNTH
                           └─ WINMM midiOut: OPL3 FM, MPU-401                    DMUSIC → WINMM
 IDirectMusicLoader8 ── streams ── objects by class (IPersistStream::Load)       DMLOADER
```

COM: `DIRECTX.INF` registers the classes we have. One DLL of ours creates
another's objects through `dm_create`: first `CoCreateInstance`, then,
without the registry entries, the DLL that serves the class (`LoadLibrary`
+ `DllGetClassObject`), found in a table in `dmcom.c`. Not there yet:
scripts, containers, and the lyrics, marker, parameter and segment trigger
tracks.

## Ports

`EnumPort` lists the software synthesizer first, then every WINMM MIDI
output (on our WINMM: "OPL3 FM Synth" and "MPU-401"). A MIDI port gets a
GUID of ours, `GUID_W98RW_MidiPortBase` with the last byte the device
number plus one. Its events wait in a queue sorted by time; a thread of
the port hands them to `midiOutShortMsg`/`midiOutLongMsg` when due (to
0.5 ms, waking every 1–20 ms).

The default port (`GUID_NULL`, `GUID_Synth_Default`, `AddPort(NULL)`),
our choice:

1. the registry's `HKLM\Software\Microsoft\DirectMusic\Defaults\DefaultOutputPort`, as on Windows;
2. else `SET W98RW_DMPORT=synth` (or `fm`, `mpu`);
3. with `auto` or no setting, the software synthesizer on a CPU with MMX,
   otherwise the FM port if present, falling back to the first MIDI port.
   Without a MIDI port the software synthesizer remains the default.

## The software synthesizer

DLS Level 1 and the DLS Level 2 articulation the DirectMusic download
format carries (`DMUS_ARTICULATION2` connection lists): volume and pitch
envelopes, one LFO for vibrato and tremolo, modulation wheel depth,
velocity to attack, key to decay, key groups, the sample loop and the
release loop. Integer arithmetic, in blocks of 32 samples: the envelopes,
LFO, volume and pan are worked out once a block and ramped across it.
Linear interpolation between samples (nearest sample on a 486). The loops
over the samples are in `synk.c`, and in `synmmx.c` with MMX for stereo:
two samples per step, the interpolation and the gains by `pmaddwd`. Both
give the same to the bit (`tests/host/syntest.c`, `make check-sound`).
`sysextest` fails each allocation in turn while cloning system exclusive
events. A failed clone releases only its own copies and leaves the
source track usable. Loading a `syex` track also reports out of memory
instead of accepting a partial list.

The same target runs `dlbuildtest` with allocation failures while
building a DLS download, including the first block (index zero) and
growth for sample data. A failed block cancels the download.
The port loads each distinct wave needed by the selected regions once.
DMTEST checks 129 waves across 127 keys and verifies that including
a key whose wave has no sample data fails the whole download.
`voice_block` works out a voice's pitch and gains, and `synk_voice` leads
it round its loop. [What a note costs against Windows 98
SE](../testing/sound.md#the-cost-of-directsound-calls-against-windows-98-se). The
output goes through the sink into a looping DirectSound buffer of 0.5 s,
written 80 ms ahead (`SET W98RW_DMLATENCY=` 20 to 400 ms) by a thread
every 10 ms.

The synth enables `DMUS_EFFECT_REVERB` by default. Use
`DMUS_PORTPARAMS_EFFECTS` with zero flags for dry output or set
`GUID_DMUS_PROP_Effects` on the open port. Disabling reverb discards
the delay lines. A reset also clears their contents. The
[reverb](../../w32/dm/synverb.h) takes the mix before clipping and
feeds four delays back through a Hadamard matrix. It uses integer
arithmetic and about 9 KiB at 22050 Hz. The allocation occurs when
enabling the effect, outside the render loop. The algorithm and delay
times are ours. There is one effect for the whole port. Per-instrument
DLS sends, chorus and filters remain unsupported.

The port has up to 64 voices (32 by default), 64 channel groups and a
default rate of 22050 Hz (up to 48000 Hz). It takes 8-bit and 16-bit
PCM waves and uses the first channel of a stereo wave.

GM.DLS cannot be shipped. A patch nothing was downloaded for plays from a
built-in GM set of ours: 16 families of generated single-cycle waves with
envelopes of their own, drums made of noise and swept sines (`syngm.c`).
The loader's default collection (`GUID_DefaultGMCollection`) is the
registry's `GMFilePath` (normally `%SystemRoot%\SYSTEM32\DRIVERS\GM.DLS`)
if that file is there, else an empty built-in collection whose
instruments download as nothing, so the built-in set plays them.

`GetRunningStats` gives `dwTotalCPU` in hundredths of a per cent, as
Windows 98 SE does, measured
with `QueryPerformanceCounter` around `Render`.

## The loader

Search directories per class (`SetSearchDirectory`, `GUID_DirectMusicAllTypes`
for all), `ScanDirectory`, objects found by GUID, then file name, then
name and category, the cache (`CacheObject`, `ReleaseObject`,
`ClearCache`, `EnableCache`), `LoadObjectFromFile`. Objects are loaded
from a file or from memory (`DMUS_OBJ_MEMORY`) through `IPersistStream`;
the stream also gives the loader (`IDirectMusicGetLoader`) to objects
that refer to others. Windows 98 has no wide file calls, so file names go
through the ANSI code page. `CollectGarbage` does nothing.

## The performance

A thread of the performance wakes every 10 ms (our choice). It

1. plays each segment state up to the prepare time ahead (1000 ms by
   default, `SetPrepareTime`): its tracks' `Play` for the next stretch of
   the segment, with loops and repeats; the tempo track of a segment is
   played first. Virtual track IDs follow the order of the segment's
   tracks, band tracks first, and go on from one segment to the next, as
   on SE;
2. hands the queued messages to their tools: immediate tools at once,
   queue tools once the message is inside the ports' latency plus the
   bumper (50 ms by default), at-time tools on time;
3. ramps audiopath volumes and drops the states that are over.

Each message goes through the segment's graph, then the performance's
graph (`SetGraph`, or the tools inserted through the performance's
`IDirectMusicGraph`), then the output tool, which is the performance
itself. The output tool turns notes into note on and, after the
duration, note off; MIDI messages, patch changes (bank select and program
change), curves (sent in steps of a 32nd note: linear, exponential,
logarithmic, sine, instant), system exclusive messages, and
notifications, which wait for `GetNotificationPMsg` (at most 64, each
kept `rtMinimum` of `SetNotificationHandle`, 2 s by default).

Music time follows a tempo map: points of music time, reference time and
tempo. A tempo message adds a point when it is sent, so the messages the
other tracks send after it are timed with the new tempo.
`GUID_PerfMasterTempo` adds a point now and moves the later ones.

`PlaySegment(Ex)`: the start is the queue time at the earliest, moved to
the next grid, beat or measure of the primary segment playing
(`DMUS_SEGF_GRID`/`BEAT`/`MEASURE`, `DMUS_SEGF_DEFAULT` takes the
segment's resolution), or to its end (`DMUS_SEGF_QUEUE`,
`DMUS_SEGF_SEGMENTEND`). A primary segment stops the primary segment
playing at that time; secondary segments (`DMUS_SEGF_SECONDARY`) play
alongside. `Stop` and `StopEx` take back the messages of the state from
the stop time on; notes already sounding end then.

Notifications: `GUID_NOTIFICATION_SEGMENT` (start, almost end, end,
loop, abort), `GUID_NOTIFICATION_PERFORMANCE` (music started, almost
ended, stopped) and `GUID_NOTIFICATION_MEASUREANDBEAT` (each beat of the
primary segment: `dwField1` the beat in the measure, `dwField2` the
measure), for the types the performance or the segment asked for.

`GUID_PerfMasterVolume` and the default audiopath's volume (with its
fade, `SetVolume`) reach the ports as `GUID_DMUS_PROP_Volume`; the FM and
MPU-401 ports do not take it. `GUID_PerfAutoDownload` makes
`PlaySegment` download the segment's instruments.

DirectX 8: `InitAudio` makes the DirectSound object if asked for one and
the default audiopath; `CreateStandardAudioPath` gives each audiopath a
block of performance channels of its own on the default port (more
channel groups as needed), and a segment played on an audiopath sends on
its channels. Our choice, for now: all audiopaths share the default
port and its output, an audiopath has no DirectSound buffer of its own
(`GetObjectInPath` finds the performance, the port, the graph and the
audiopath itself), and `CreateAudioPath` from a configuration makes a
standard stereo path.

`Invalidate` takes back the messages from the given time on and plays the
segments again from there, not further back than the start of the pass
they are in. The tracks see `DMUS_TRACKF_FLUSH`.

### Notes under a chord

`MusicToMIDI` and `MIDIToMusic`, and the notes of styles, turn music
values into MIDI notes by the play mode and the chord in force
(`pitch.c`). A music value is an octave, a position in the chord, scale
steps above it and an accidental, four bits each. These rules were
found by asking SE for about a million values under 17 chords:

- Octaves E and F are −2 and −1, accidentals 9 to F are −7 to −1. The
  scale position has three bits. An octave of the value is an octave of
  MIDI, one less when the chord's root counts.
- The root is the chord's (`DMUS_PLAYMODE_CHORD_ROOT`), else the key's
  (`KEY_ROOT`), else C. A root that is not in the scale moves up to it.
- With `CHORD_INTERVALS` the position picks a note of the subchord. The
  steps go up its scale from there, with the scale's root. A note off the
  scale takes one step to reach it. Above the 32nd half step SE counts
  whole tones.
- With the key as the root of chord notes (a pedal point) it is the
  inversion whose first note is nearest the key, the upper of two
  equally near.
- A position the chord does not have continues up the scale in thirds
  when `SCALE_INTERVALS` is set too. Otherwise the result is
  `DMUS_S_OVER_CHORD`, and a style sends the note as MIDI 0.
- A result outside 0 to 127 moves by octaves and gives
  `DMUS_S_UP_OCTAVE` or `DMUS_S_DOWN_OCTAVE`. Modes of 16 and more give
  `E_INVALIDARG`.
- The subchord is the first one with the level's bit, else the first.

`MusicToMIDI` gave SE's note for every value under the 16 chords that have
a subchord, but for negative octaves with both roots and no intervals. `MIDIToMusic` finds the highest octave, chord
note and scale step not above the note. Where several values name the
same note SE sometimes prefers another one, mostly with chords wider than
an octave or with both roots in the mode. `tests/host/pitchtest.c` keeps a
sample of SE's answers (`make check-sound`).

## Segments

A segment loads from a segment file (`RIFF DMSG`: the header with
length, repeats, start and loop points and resolution, and the tracks,
each made from its class and loaded from its own chunk; tracks of
classes we do not have yet are
left out and the segment plays without them) or from a standard MIDI
file (format 0 or 1).

If DMSG track loading runs out of memory or exceeds the current
32-track capacity, DMIME releases the tracks already inserted and
returns `E_OUTOFMEMORY`. DMTEST checks the limit and reloads the same
segment after an unsuccessful load.

### Bands

A band (`DMBD`, `band.c`) is an object of its own, and a band track (`DMBT`)
holds bands with times. For each instrument, from the last to the first, it
sends what the instrument's flags name: the patch (with the bank in
`dwPatch` when `DMUS_IO_INST_BANKSELECT` is set, or the assigned patch),
the transposition, volume and pan as controllers 7 and 10, the channel
priority and the pitch bend range. References to DLS collections are
resolved by the loader. `Download` takes the instruments from them, from a
connected collection or from the General MIDI set. Note ranges are read
but do not limit the download, our choice.

A band is sent at `bdih`'s time or at `bd2h`'s physical time. When play
starts, the bands that belong to a beat before the start point go out one
tick before it. `GUID_BandParam` goes by the logical time.
`CreateSegment` makes a segment that plays the band at once.

### Chords, commands and mutes

A chord track (`cord`) provides `GUID_ChordParam`. Each `crdb` holds a
chord with its name, time and subchords. The high byte of `crdh` is
the key and the low 24 bits are the scale. A style track (`sttr`)
resolves `DMRF` references through its stream's loader. The track
returns the active style or its time signature. A chord track also
answers `GUID_RhythmParam`: the beats of a measure on which chords start.
A command track (`cmnd`) answers `GUID_CommandParam`, `CommandParam2` and
`CommandParamNext`. Every command has a level of its own. One of level 0,
a groove too, keeps the last level before it that is not 0, and before
the first command there is a groove of level 62. `CommandParamNext` gives the next command, as the documentation says.
SE returned `DMUS_E_NOT_FOUND` for it in every case we tried. A mute track
(`mute`) silences performance channels or sends their notes to others.
`SetParam` adds chords, commands, mutes and bands to a track.

### Styles

A style (`DMST`, `style.c` and `pattern.c`) holds the time signature and
tempo (`styh`), bands, parts (`part`) with their
[notes](https://documentation.help/DirectMusic/dmusiostylenote.htm), curves
and markers, and patterns (`pttn`) that refer to the parts (`pref`). Part
GUIDs are resolved after all the parts have loaded. A bad stride or
incomplete record fails the load before the previous score is replaced. A
pattern track (`DMPT`) holds a pattern of its own. `EnumBand` counts from
the last band of the file. The default band is the first.

`player.c` plays styles by these rules, which come from the documentation
and from what SE sent:

- **Which pattern.** At the end of a pattern, or when a command starts,
  the player takes the patterns of the kind the command asks for whose
  groove range meets the groove level, plus or minus half of the range.
  The level includes `GUID_PerfMasterGrooveLevel` and stays within 1 to
  100. Patterns whose destination range fits the level that will be in
  force after them go first. When there are chords, the longest pattern
  whose rhythm allows them is taken, then the one with the fewest beats
  allowed for nothing.
- **Order.** The command's repeat mode decides among the patterns left:
  random, repeated, in file order from the first or from a random one,
  never the same twice, or a whole row without repeats. A new row does
  not start with the last pattern of the one before.
- **Fills, intros, breaks and ends** are played once and the groove goes on.
  A command cuts the pattern before it. A groove of level 0 repeats the
  last pattern.
- **Variations.** Each time a part starts over, it takes one of its
  variations by the part reference's mode. Parts with the same lock ID
  take the same. `dwVariationChoices` limits them by the chord: its degree
  in the key and its third (of the lower octave), whether its root is in
  the scale, how many notes all its subchords have, and where the next
  chord goes. When no variation fits, all are taken in turn from the
  second. With `DMUS_PARTF_USE_MARKERS` a variation can also change at a
  marker, or at a chord.
- **Notes.** The chord is that of the note's place on the grid, without
  its offset. Notes move by octaves to stay within the part's
  `bInvertLower` and `bInvertUpper`. Those with one inversion ID move
  together. Time, duration and velocity vary within their ranges.
- **Random choices** follow the sequence of the C library's `rand()`, as on
  SE. The same music with the same `Play` windows varies in the same way.

A motif is a pattern with the motif kind. `GetMotif` makes a segment of its
band and a motif track, with the repeats, loop and resolution of `mtfs`
(a beat without it).

Known differences: notifications do not pass the segment's tools (SE sends
them as messages). On SE an inversion ID is shared by all the parts that
play at once, so parts that use the same ID can move each other's notes;
we keep each part on its own. With several styles in one track SE sends
the first time signature at the time of the last style, we at the start of
each. `GUID_Variations` of a pattern track is not supported.
Chord choices in the format before DirectMusic (without
`DMUS_VARIATIONF_DMUS_MODE`) are not interpreted: a variation that has them
is taken only when all of its 16 bits are set.

### Chord maps

A chord map (`chordmap.c`) is loaded from a file (`DMPR`) or through the
references of a style (`prrf`), a chord map track (`pftr`) or the loader.
It holds a scale, a palette of 24 chords (one for each root of two
octaves), a graph of chords and signposts. Each chord of the graph lists
the chords that can follow it, with a weight and how many beats may pass
before them. In a graph's `cheh`, bit 1 (2) marks the chords a phrase can
start with and bit 2 (4) those it can end with. The documentation does not
give these values; they come from the SDK's files. A signpost has the
letters it stands for, a chord and up to two cadence chords.

A style's `GetChordMap`, `EnumChordMap` and `GetDefaultChordMap` give the
maps of its file. A chord map track answers `GUID_IDirectMusicChordMap`.
A sign post track (`sgnp`) only holds its marks for the composer.

The chord maps of the first DirectMusic, such as the DirectX 8 SDK's
`DIANOBLE.CDM`, have another format that is not described anywhere. It
starts with `REPs` in place of `RIFF`. SE loads them, so we do as well. What
the fields mean was found by comparing the SDK's files with what SE
composes from them; `chordmap.c` lists the ones we use.

### The composer

`IDirectMusicComposer` (`compose.c`) makes segments. What it decides about
chords and shapes is in `harmony.c`, without COM. The rules come from the
documentation and from about 200 compositions, templates and transitions
on SE:

- **Signposts.** Each mark of the template takes a signpost of the chord
  map with one of its letters. Marks with the same letters take the same
  signpost. Marks with none, or with letters the map does not have, are
  skipped. The first chord holds from time 0, wherever its mark is.
- **Between signposts** the composer walks the graph from the chord of one
  to the chord of the other. Chords are the same when the first subchords
  have the same pattern and the same root in any octave. Heavier links
  are taken more often. When there is no way, the first signpost's
  chord holds until the next.
- **Activity** says how long the chords last, within the limits of each
  link: about half a measure (0), up to a measure (1), one or two measures
  (2), two or more (3).
- **Cadences** are used when both the mark (`DMUS_SIGNPOSTF_CADENCE`) and
  the signpost have them. The graph then leads to the first cadence chord.
  One chord takes the last measure before the mark, two take the last one
  or two measures. When the marks are a measure apart or less, it is half
  of the gap.
- **`ComposeSegmentFromTemplate`** keeps the tracks of the template, but
  for the chords, and the style and chord map given to it. It adds the
  tempo and the default band of the style when the template has none.
  Without a usable signpost the segment has no chords and the result is
  `S_FALSE`. Without a style or a chord map, given or in the template, it
  is `E_INVALIDARG`.
- **`ComposeTemplateFromShape`** uses the levels 12, 37, 62 and 87. Up to
  four measures have one level, up to eight two, up to 24 three. A fill
  or a break may stand in the last measure before the level changes. A
  loopable shape ends with its first signpost. The measures are 4/4. An
  ending of length 0, or longer than the room left, is `E_INVALIDARG`.
- **`ComposeTransition`** gives one measure with the command, at the level
  and with the chord the first segment has at that time. An end is as long
  as the style's ending, `ENDANDINTRO` adds a measure of the intro.
  The intro has the style, tempo and first chord of the second segment.
  `DMUS_COMPOSEF_LONG` puts a measure of groove in front. When no segment
  has a style there is nothing to play it with: the result is `S_OK` and
  no segment.
- **`AutoTransition`** plays the transition at the boundary the flags name
  (a measure by default) and the second segment right after it.
- **`ChangeChordMap`** replaces each chord by the chord of the new palette on
  the same root. With `fTrackScale` the root first moves by the difference
  between the roots of the two scales. A segment without a chord
  map, chord or style track gives `DMUS_E_NOT_FOUND`.

Known differences: the random choices are of the same kind but not the
same ones. With `DMUS_COMPOSEF_ALIGN` SE adds a marker track to a
transition, which we do not have. SE adds a chord map track even without a
chord map. SE returns `E_POINTER` for a style without a band. We compose
without one. SE tries every way through a graph and did not come back
from a small one with a loop. Our search gives up after 20,000 steps.

### Waves

Wave parts use the five [variation modes](https://documentation.help/DirectMusic/dmusvariationttypes.htm).
The random choices use the playback seed, part group and pass. This
keeps a choice stable across adjacent Play calls. A nonzero lock ID
shares the draw among parts with matching masks and modes. The precise
random sequence is ours. The host test covers sparse masks, wraparound,
random starts, no immediate repeats and drawing a whole row without
replacement. With three choices in random-row mode the SE graph probe
reported velocities 100, 90, 80 and then 90, 80, 100.

On a music-time wave track (`wavt`) in sequential mode, playback starts
with the lowest enabled variation bit of each part. Each segment loop advances
one enabled bit, wrapping at the end. The part and item masks must
both contain the selected bit. A loop at the end of a scheduling
interval still advances the variation in the next interval.

A `DirectSoundWave` provides 8- or 16-bit mono or stereo PCM. The
[wave item](https://documentation.help/DirectMusic/dmusiowaveitemheader.htm)
gives start and duration in ticks, but the start offset in 100 ns units.
On SE the offset also shortens the time left to play. Loop points are
inclusive sample frames. A streaming [wave header](https://documentation.help/DirectMusic/dmusiowaveheader.htm)
makes the source play to its tail even if the item specifies a loop.
The item's streaming flag alone did not suppress loops on SE.

Each voice owns a DirectSound buffer at the combined track, part and
item volume. DMIME refills the played portion every 20 ms and releases
the buffer on stop or flush. The default ring holds 250 ms. We accept
read-ahead requests from 100 ms to one second and cap larger ones.
For seekable, cloneable files and streams, DMIME skips the sample data
at load time if marked streaming or over 256 KiB. Each playback reads
through its own clone. Memory descriptors, streams tied to a loader,
non-cloneable sources and waves with more than 64 KiB of recognised
metadata use the memory reader. These limits are our choices.

Clock-time segments, pitch changes and retaining waves across segment
invalidation remain open.

DMIME reports an allocation failure while reading or attaching MIDI
tracks without publishing a partially loaded segment. `smftest` in
`make check-sound` fails each parser allocation and checks cleanup.

A MIDI file becomes up to four tracks (our choices where the
documentation leaves it open):

- **sequence:** notes (a note on with its note off; a note left on ends
  at the end of its track), controllers, pitch bend and aftertouch as
  MIDI messages, and program changes with the bank selected before them
  on the channel. A channel that plays a note before any program change
  gets program 0 at the start, as a GM band would set it. Channel n is
  performance channel n.
- **tempo** from the tempo meta events, **time signature** from the time
  signature meta events (4 grids a beat), **system exclusive** from the
  F0/F7 events.

Events from different tracks are merged in time order. Equal-time
tempo, time signature and system exclusive events keep file order.
Ticks become music time (768 a quarter note). A file in SMPTE time plays
its ticks as quarter notes at 120 beats a minute. The segment's length is
the end of its longest track.

Such a sequence track does what the band track does for MIDI segments
on Windows: `GUID_Download` (to a performance or an audiopath) sends the
instruments its programs need to the ports their channels play on, from
the collection given with `GUID_ConnectToDLSCollection` or else the
default GM collection; `GUID_Unload` takes them back.

## Testing

On Windows 98 SE with DirectX 8.1 a performance graph tool saw both
patches on PChannel 2, program 73 (bank 3, 5) and then 80 (bank 0, 0)
384 ticks later. The second event plays at its physical time (384),
while a `GUID_BandParam` query switches at its logical time (400).

For comparison the test collection names both the instrument and wave
and supplies a constant 0 dB articulation. Without these fields SE
returned `DMUS_E_INVALIDOFFSET` on explicit download, then
`DMUS_E_NOARTICULATION` with just the names. In a separate run with
the named instrument and articulation, the SE probe used the same
band segment and collection, connected and downloaded via the segment,
activated the synth port and played the segment without a separate
instrument download. `GUID_Download` returned `S_FALSE`. On QEMU,
Pentium MMX, 32 MiB, Cirrus and SB16, `wavcheck.py` detected 1837 Hz
for 900 ms in the SE recording (band only) and 1200 ms in win98rw
(MIDI and band together). The check establishes tone selection, not
equal release times.

On SE the chord track returned the first chord at ticks 0 and 767
with 768 and 1 ticks to the next event. Ticks 768 and 900 returned
the second chord with no next event. The style reference returned
the loaded style itself, 3/4, six grids per beat and tempo 120.
On SE a clone starting at 384 kept the first chord at its local time
zero, with 384 ticks until the second. Editing the chord at zero
succeeded and the new name came back. We also test insertion, appending
and rejected changes. For SetParam with DMUS_SEG_ALLTRACKS,
SE called each matching track in order and returned the last one's
result, including S_FALSE or success after a failure. Without a matching
track SetParam returned DMUS_E_TRACK_NOT_FOUND. Download and Unload
translate that result to S_OK, even when a track returned it.

Segment.Clone on SE tried all three test tracks. If a track failed to
clone or its copy failed to initialise, the segment still contained the
other copies in their original groups and the result was S_FALSE. Even
with all tracks missing the caller received a segment. A successful
copy returning S_FALSE from its own Clone or Init was kept.
`DMTEST` checks these results through the segment.

The wave segment plays twice on channel 2. DMTEST checks that each
pass sends one message at tick 192 plus the track offset. It also
checks the wrap and a second playback state. The part mask is 0xA.
On SE a five-pass probe selected bits 1, 3, 1, 3, 1 (numbered from 0).

The first source is an 8 kHz streaming wave. The test replaces silence
in its IStream after loading and releases the caller's reference.
The second is a memory wave. Both items specify frames 800 through
804 as the loop. The second starts 100 ms into the sample and plays
for the remainder of 1152 ticks at 120 BPM. Extending the loop by one
frame changed 1600 Hz to 1333 Hz on SE, confirming the inclusive end.

On 29 December 2026 the same synthetic segment and samples ran on
QEMU with Cirrus, Pentium MMX, 32 MiB and SB16 on both systems.
The SE probe used DirectX 8.1 and the Windows SB16 driver. The win98rw
build targeted 486. Durations are dominant 20 ms windows in QEMU audio.

| System | Stream at 1333 Hz | Loop at 1600 Hz |
|---|---:|---:|
| Windows 98 SE 4.10.2222 | 400 ms | 680 ms |
| win98rw, SB16 | 400 ms | 640 ms |
| win98rw, 486 with 20 MiB and AC'97 | 380 ms | 660 ms |

The sound checks require at least 270 ms and 500 ms respectively.

### Styles against Windows 98 SE

On 29 December 2026 one probe played 40 segments through a tool of the
performance's graph on SE (DirectX 8.1) and on win98rw, both in QEMU, and
wrote down every message. The segments were made for the test: groove
levels and ranges, commands, destinations, pattern orders, rhythms,
variation modes and locks, choices by 68 chords, markers, inversions,
random ranges, curves, mutes, bands, motifs in the four alignments,
pattern tracks and `Invalidate`. Two came from the DirectX 8 SDK. The
probe and the files are in the helpers' `templates/qemu/dmstyle`.

| Segments | Messages on SE | Ours |
|---|---:|---|
| BOIDS of the SDK, 14 s | 357 | the same notes, bands and tempos |
| SAMPLE of the SDK, 14 s | 720 | the same notes, bands and curves |
| Groove levels, commands, orders, rhythms, variations, chords, markers, mutes, motifs, bands | about 2100 | the same, but for time signatures with several styles |
| Inversions | 422 | 410 the same, the rest from the ID shared between parts |

A second probe called the composer with four chord maps, 16 templates,
all the shapes, commands and flags, and ran `ChangeChordMap` and
`AutoTransition`. The segments had the same tracks, lengths, commands,
signposts, cadences and results as on SE, but for the known differences
above. The chords between signposts differ as they do between two compositions on
SE. The same probe read the command levels.

Random times and velocities agree while the `Play` windows do: SE and
win98rw drew the same numbers for the first 2200 ticks of BOIDS. Later
they differ within the same ranges.

`DMTEST` builds a `DMSG` with two bands and captures the patch
messages before synthesis. It checks the virtual track, channel, bank,
instrument and time across adjacent `Play` intervals, with the second
band exactly on the boundary. The sequence track of the same segment
has one test tone after the change and no program change of its own.

The style uses 3/4 at 120 BPM and six grids per beat. Grid 13 plus
17 ticks puts the first pattern note at tick 1681. In the SE graph
probe the next three followed at intervals of 2304 ticks. Velocities
alternated between 80 and 90, with duration 384 ticks. A fixed value
of 69 and a chord-relative 65 over root 4 both gave MIDI 69. DMTEST
checks those fields across split Play intervals and plays two measures.
It then plays a fill that a command asks for, enumerates and plays a motif
and sets a command. With a chord map and a template made in memory it
checks the chords and the cadence the composer writes, a transition,
`ChangeChordMap` and a shape. `tests/host/harmonytest.c` checks every
shape up to 64 measures and the ways through a graph (`make check-sound`).

On 29 December 2026, QEMU with Pentium MMX, Cirrus, 32 MiB and SB16
recorded the two 3090 Hz test pulses on the same DLS instrument.
On Windows 98 SE with DirectX 8.1 they occupied 300 and 360 ms of
dominant 20 ms windows after explicit instrument download. The 486
build of win98rw gave 260 and 260 ms on both SB16 and AC'97 before
the synth applied the reverb it advertised.

The repeat kept the same notes and varied the port settings. On SE
both the port flags and the effects property initially returned 1.
Setting the property to zero after activation succeeded and read back
zero. Count the dominant 20 ms windows in each pulse, including the
tail. These counts vary with level and the capture window boundaries.

| 29 December, QEMU | First pulse | Second pulse |
|---|---:|---:|
| SE, SB16, default | 340 ms | 340 ms |
| SE, SB16, explicit reverb | 340 ms | 400 ms |
| SE, SB16, effects off at creation | 260 ms | 240 ms |
| SE, SB16, effects off after activation | 240 ms | 240 ms |
| win98rw, SB16, default | 300 ms | 320 ms |
| win98rw, SB16, effects off at creation | 240 ms | 240 ms |
| win98rw, AC'97, default | 260 ms | 260 ms |

The scheduled length stays at 250 ms. The sound check requires
350 ms in total. DMTEST also renders straight into memory, cuts the
voice with All Sound Off and checks the tail separately from the dry
signal, including disabling and re-enabling the effect. The host
`syntest` checks impulse decay at 8000, 22050 and 48000 Hz.

`W32RUN DMTEST` (on `sound.img`, which QEMU runs with the WSS codec and
with AC'97, each with an AdLib) checks the ports, loads a MIDI file and a
DLS collection from memory through the loader, and plays: a D5 on the
flute (587 Hz, the built-in GM set) on the software synthesizer, with a
tempo change in the segment that the measured length of the segment
shows; a C4 of the DLS collection's sine instrument (1837 Hz), downloaded
through the MIDI segment, on the synthesizer. It unloads the instrument,
downloads it through the band track and plays the same test tone via
the `DMSG` on another channel. The D5 plays again on the FM port.
`scripts/test-qemu.sh` checks 587 Hz, 1333 Hz, 1600 Hz, 1837 Hz and 3090 Hz in the
codec's recording with at least 900 ms of the two 1837 Hz tones together, and 587 Hz in
the AdLib's. DMTEST prints the synthesizer's CPU load.

On the laptops: see "DirectMusic" in [../TESTING.md](../TESTING.md).
