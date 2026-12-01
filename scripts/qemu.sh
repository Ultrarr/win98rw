#!/usr/bin/env bash
# Builds qemu-system-i386 (QEMU_VER from scripts/qemu.env) from source
# into PREFIX (default /opt/qemu): only the i386 system emulator, no docs,
# no tools, no display. Needs ninja, pkg-config, python3-venv, GLib and
# pixman development packages (installed by its Dockerfile stage).
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
source "$here/qemu.env"
prefix=${1:-/opt/qemu}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
for i in 1 2 3 4; do
    curl -fL --retry 3 -o qemu.tar.xz "https://download.qemu.org/qemu-$QEMU_VER.tar.xz" && break
    [[ $i -eq 4 ]] && { echo "cannot download QEMU $QEMU_VER" >&2; exit 1; }
    sleep $((i * 5))
done
tar xf qemu.tar.xz
mkdir build && cd build
"../qemu-$QEMU_VER/configure" --prefix="$prefix" --target-list=i386-softmmu \
    --disable-docs --disable-tools --disable-guest-agent --disable-werror \
    --disable-debug-info --disable-rust --disable-gtk --disable-sdl \
    --disable-vnc --disable-spice --disable-opengl --disable-curses --enable-alsa >/dev/null
make -j"${JOBS:-$(nproc)}" >/dev/null
make install >/dev/null
rm -rf "$prefix/share/doc" "$prefix/share/man" "$prefix/share/applications" "$prefix/share/icons"
strip --strip-unneeded "$prefix/bin/qemu-system-i386"
"$prefix/bin/qemu-system-i386" --version | head -1
