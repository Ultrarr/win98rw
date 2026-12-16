# GDI32

- `obj.c` owns DCs and objects. `draw.c` owns pixel and brush helpers.
  Its `draw/` directory separates `blit.inc`, `shapes.inc` and `text.inc`.
  Check `dib.c` for DIB conversion and `curve.c` for paths and rounded shapes.
- Trace mode changes through `disp.c`, `ddi.c` and `drv.c`. `accel.c` uses
  the separate [chip modules](../../docs/BUILD.md#optional-device-modules).
- For pixel changes check clipping, overlapping copies, pitch, palette
  indices and RGB555 vs RGB565. Put exact comparisons in
  `tests/guitest/pixels.c` or `drawing.c`.
- `make build-gdi32`, `make check-gdi32` and `make test-gdi32`.
  For acceleration run `make test TEST_GROUPS=video`. Check the software path too.
