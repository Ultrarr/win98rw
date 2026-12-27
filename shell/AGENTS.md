# Desktop shell

`shell.c` runs the desktop, taskbar and Start menu; `selftest.h`, included
by it, is `SHELL /T`; `../apps/app.h` stands in for a C runtime. Pair resource IDs
in `shellres.h` with the English and Russian strings in `shell.rc`.
See `SHELL.INI` and [AUTOSTART.md](../docs/AUTOSTART.md) for startup. Check `w32/shell32/` for the
DLL side of shell APIs and `tools/control/` for settings.

Use `make build-shell` and `make test-shell`. For interactive checks
see [Shell and programs](../docs/testing/shell.md#shell-and-programs).
