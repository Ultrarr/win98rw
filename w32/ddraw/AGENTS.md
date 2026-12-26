# DirectDraw

- Start with [the affected layer](../../docs/directx/ddraw.md#layers).
  `ddraw.c` handles the device and mode. Surfaces share `surf.h`: `surface.c`
  has their memory, creation and loss, `desc.c` descriptions, `surflock.c` Lock
  and GetDC, `surfblt.c` Blt and BltFast, `surfflip.c` Flip, `surfinfo.c` keys
  and small methods, `gamma.c` the gamma control. `helblt.c` decides how the
  software Blt works, `blt.c` handles pixel transfers, `dxtblt.c` those of DXTn textures with the codec in `dxt.c`. `hel.c` provides software callbacks,
  `hal.c` uses GDI32 acceleration and `native.c` bridges to a hosted driver.
- Check COM reference counts, surface loss and restore, and the difference
  between system and video memory. Follow display changes into GDI32
  and `w16/ddhal16.c` when the hosted HAL is involved.
- `surfblt.c`, `surflock.c`, `desc.c`, `helblt.c` and `blt.c` are built with
  `-O2`, the rest for size. After a change on the way of a Blt or Lock compare
  [DDCOST](../../dev-scripts/ddcost/README.md) with the table in
  [ddraw-games.md](../../docs/directx/ddraw-games.md#cost-of-the-calls-games-make).
- `make build-ddraw` and `make test-ddraw` cover DXTEST and HALTEST.
  Use `make test-ddraw-hal` for hosted drivers, banking and mode changes.
  See `tests/dxtest/` for individual checks. Add `make test-d3d` for
  texture or surface changes and `make test TEST_GROUPS=video` for chip drivers.
