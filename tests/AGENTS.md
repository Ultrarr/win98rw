# Tests

- Locate the check in the [test catalogue](../docs/structure/tests.md).
  Keep guest test binaries compatible with i486 across CPU builds.
- `guitest.c` dispatches the GUI tests. Put changes in `guitest/` by topic.
  `guitest.h` is the shared interface. Keep local helpers static.
- `dxtest.c` drives DXTEST and, with `DXTEST_HAL`, HALTEST. Put shared
  checks in `dxtest/` and HAL-only checks in `hal*.inc` there. Keep
  failure numbers and PASS markers stable when moving existing checks.
- `make check-NAME` runs host tests. `make test-NAME` runs a guest suite.
  For a new guest program add one template line (`mk/rules.mk`) in `mk/tests.mk` and its disk
  prerequisites in `mk/images.mk`. Follow the [integration test steps](../docs/STRUCTURE.md#test-disks).
  For a [focused run](../docs/BUILD.md#focused-builds-and-tests), update
  `scripts/modules.mk` and `scripts/test-module.sh` as well.
- Start a guest program from the headers in `lib/`; each says in its first
  lines what it needs. `test.h` is output and numbered checks of a Win32
  test, `say.h` the same without USER32, `crt.h` with the C library.
  `probe.h` is the log of a probe that also runs on Windows 98, `cases.h`
  a drawing probe's cases with their references. `guest.h` holds what they
  all share; `crc.h`, `tone.h`, `d3d.h`, `ks.h`, `vendor.h` and `note16.h`
  hold the rest. Put a helper there when a second program needs it.
- A group of GUITEST that also builds as a program of its own ends with
  `guitest/alone.h`; `words.h` and `records.h` compare what a group writes
  down with Windows 98.
