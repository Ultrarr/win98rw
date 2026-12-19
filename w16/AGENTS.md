# Win16 host

Use the [module map](../docs/structure/w16.md). `ne.c` loads NE images,
`host.c` and `thunk.S` cross the 16/32-bit boundary, and `api16.h`
describes the built-in interfaces. Check selector lifetime, stack
width and argument cleanup against the [thunk specification](../docs/cleanroom/win16-thunks.md).
`spec16.c` comes from `tools/w16spec.py`.

Use `make build-w16` and `make test-w16`. For display changes also
check `make test-ddraw` and the [driver procedures](../docs/testing/display.md).
Use `make test-ddraw-hal` for the hosted HAL and `make test-sound-native`
for Win16 sound drivers.
