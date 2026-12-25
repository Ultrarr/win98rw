# DirectDraw

- Start with [the affected layer](../../docs/directx/ddraw.md#layers).
  `ddraw.c` handles the device and mode, `surface.c` handles surfaces,
  `blt.c` handles pixel transfers, `dxtblt.c` those of DXTn textures with the codec in `dxt.c`. `hel.c` provides software callbacks,
  `hal.c` uses GDI32 acceleration and `native.c` bridges to a hosted driver.
- Check COM reference counts, surface loss and restore, and the difference
  between system and video memory. Follow display changes into GDI32
  and `w16/ddhal16.c` when the hosted HAL is involved.
- `make build-ddraw` and `make test-ddraw` cover DXTEST and HALTEST.
  Use `make test-ddraw-hal` for hosted drivers, banking and mode changes.
  See `tests/dxtest/` for individual checks. Add `make test-d3d` for
  texture or surface changes and `make test TEST_GROUPS=video` for chip drivers.
