# Tests

- Locate the check in the [test catalogue](../docs/structure/tests.md).
  Keep guest test binaries compatible with i486 across CPU builds.
- `guitest.c` dispatches the GUI tests. Put changes in `guitest/` by topic.
  `guitest.h` is the shared interface. Keep local helpers static.
- `dxtest.c` drives DXTEST and, with `DXTEST_HAL`, HALTEST. Put shared
  checks in `dxtest/` and HAL-only checks in `hal*.inc` there. Keep
  failure numbers and PASS markers stable when moving existing checks.
- `make check-NAME` runs host tests. `make test-NAME` runs a guest suite.
  For a new guest program update its rule in `mk/tests.mk`, disk contents and
  AUTOEXEC in `scripts/mkimages.sh`, and the expected output in
  `scripts/test-qemu.sh`. See [focused runs](../docs/BUILD.md#focused-builds-and-tests).
