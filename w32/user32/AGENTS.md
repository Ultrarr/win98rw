# USER32

`wnd.c` owns the window table and initialisation. Its `wnd/` directory
separates window lifetime, activation, z-order (`position.inc`),
visibility and painting (`paint.inc`), and the default procedure.
`msg.c` handles queues, input and timers. Check `user.h` for shared state.

A message can destroy or move the target before a call returns.
Recheck handles and paint state across callbacks. For cross-process DDE
use the [specification](../../docs/cleanroom/dde.md).

Use `make build-user32` and `make test-user32`. For the EDIT control,
start with `make test-user32-edit`. GUITEST's child and thread
checks live in `tests/guitest/process.c` and DDE checks in `tests/guitest/dde.c`.
