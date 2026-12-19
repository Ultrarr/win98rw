# Shared code

Check consumers in the kernel, Win32 and host tools before changing
types or allocation rules. `reg.c` handles the tree, `creg.c` the disk
format and `regstore.c` the tools' choice of backing store.

Use `make check-registry check-drivers` for registry and INI work,
`make check-input` for joysticks and `make check-kernel` for kernel settings.
Use `make check-settings` for Control Panel options and translations.
Verify live registry behaviour with `make test-registry`.
