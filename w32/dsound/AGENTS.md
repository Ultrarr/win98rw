# DirectSound

`ds.c` owns devices and the card, `buf.c` buffers, `ds3d.c` 3D sound,
`dsfmt.c` formats, `capture.c` recording, `mix.c` the mixer,
`mixk.c` and `mixmmx.c` its inner loops, `hw.c` the buffers that the card's
driver mixes (`DSHWTEST`; DSHWPROB in `tools/dshwprob/` compares a card with
Windows 98 SE). Compare the integer and MMX
results with `make check-sound`. Follow the output into `w32/winmm/`
for device or timing issues.

Use `make build-sound` and `make test-sound` for the Sound Blaster path.
Use `make test-sound-native` for Win16 drivers and `make test-sound-ac97`
for AC'97 playback. For WDM, other chips and recording from a host
audio source use `make test TEST_GROUPS=sound`.
DSCOST (`tools/dscost/`) measures the calls and the mixer against Windows
98 SE; run it after a change to either.
See [DirectSound](../../docs/directx/dsound.md).
