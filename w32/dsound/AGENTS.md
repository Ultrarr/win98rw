# DirectSound

`ds.c` owns devices and buffers, `capture.c` recording, `mix.c` the mixer,
`mixk.c` and `mixmmx.c` its inner loops. Compare the integer and MMX
results with `make check-sound`. Follow the output into `w32/winmm/`
for device or timing issues.

Use `make build-sound` and `make test-sound` for the Sound Blaster path.
Use `make test-sound-native` for Win16 drivers and `make test-sound-ac97`
for AC'97 playback. For WDM, other chips and recording from a host
audio source use `make test TEST_GROUPS=sound`.
See [DirectSound](../../docs/directx/dsound.md).
