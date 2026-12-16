# DirectSound

`ds.c` owns devices and buffers, `capture.c` recording, `mix.c` the mixer,
`mixk.c` and `mixmmx.c` its inner loops. Compare the integer and MMX
results with `make check-sound`. Follow the output into `w32/winmm/`
for device or timing issues.

Use `make build-sound` and `make test-sound` for the Sound Blaster path.
For other chips and recordings use `make test TEST_GROUPS=sound`.
See [DirectSound](../../docs/directx/dsound.md).
