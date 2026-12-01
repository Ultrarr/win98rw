# Our DSOUND.DLL (stage DX-3)

`DSOUND.DLL` (`w32/dsound/`) is DirectSound 1 to 8 with a software mixer,
the HEL. It is a private DLL at 6B000000h (each process has its own copy),
with the export ordinals of Windows 98's. It does not drive a chip
itself: it asks `WINMM.DLL` for the card (`W98RW_Snd*` in
`w32/winmm/sndapi.c`), opens it at the primary buffer's format and mixes
into the card's DMA ring ahead of its play position. WINMM's chip
drivers (Sound Blaster and ESS, WSS codecs and OPL3-SA, AC'97, DS-XG in
its SB mode) therefore serve both `waveOut` and DirectSound.

| File | What it holds |
|---|---|
| `ds.c` | the COM objects: device, primary and secondary buffers, 3D buffer and listener, notifications, the class factory |
| `mix.c` | the mixer around the kernels: gains, positions, the lead ahead of the card, 3D gains, notifications; kernel choice; `W98RW_DsMixBench` |
| `mixk.h`, `mixk.c` | the integer kernels: one buffer into the accumulator, the accumulator into the ring |
| `mixmmx.c` | the MMX kernels, the same results |

## The mixer

Every playing secondary buffer is mixed into a 32-bit stereo accumulator
of 256 frames: its samples (8 or 16 bits, mono or stereo) are resampled
to the card's rate, scaled by the buffer's volume and pan (hundredths of
dB turned into Q15 gains from a table) and by its 3D gains, and added.
The sum is clipped to 16 bits and written into the ring as the card's
format (8 or 16 bits, mono or stereo). All of it is integer fixed point:

    sample   8 bit: (b - 128) * 256, 16 bit: as is
    resample s + ((s' - s) * (frac >> 2) >> 14)   frac: 1/65536 of a frame
    gain     s * g >> 15                          g: Q15, 0..32768
    clip     to -32768..32767; 8-bit output (v >> 8) + 128

On a 486 the mixer takes the nearest frame instead of interpolating; the
Pentium and later CPUs interpolate linearly.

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
  Pentium II/III, Crusoe, also in the 486 build). Two output frames per
  step; the interpolation of both channels is one `pmaddwd` of
  (s, s', s, s') with (1 - f, f, 1 - f, f), the gains one `pmaddwd` of
  (s, s) with (g / 2, g - g / 2), because a gain of 32768 does not fit
  a signed word; the two frames' fractions run in two words that wrap at
  1.0 by themselves (`paddw`); clipping is `packssdw`.

The MMX kernels compute exactly the same numbers as the integer ones,
bit for bit. `tests/host/mixtest.c` (`make hosttest`) checks this for
250,000 random cases (formats, positions, rates from 100 Hz to 100 kHz,
gains, loops and one-shots, full-scale samples) against a plain mixer
that does one frame at a time, and the clipping loops for 50,000. On the
target, `DSTEST` mixes the same scene with both kernels and compares
checksums.

`SET W98RW_DSCPU=pentium` uses the integer kernels with interpolation,
`SET W98RW_DSCPU=486` the integer kernels without it (for tests and
comparisons). `test.img` runs DSTEST once as chosen and once with
`W98RW_DSCPU=pentium`. The log shows `dsound: mixer MMX` (or
`integer`, `integer, nearest frame`).

### CPU load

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

## Tests

`DSTEST` (`tests/dstest.c`) in CI on QEMU's Sound Blaster 16, WSS codec
and AC'97 plays looping, mixed, re-pitched, streamed and one-shot
buffers that `scripts/wavcheck.py` finds in QEMU's recording, checks
positions, notifications, 3D buffers and the listener, DirectSound 8,
then the mixer measure and the MMX/integer comparison.
