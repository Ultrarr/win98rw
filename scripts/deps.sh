#!/usr/bin/env bash
# Host packages for building and testing win98rw (Ubuntu 24.04).
# Used by the Dockerfile and by CI so both use the same toolchain.
set -euo pipefail
SUDO=; [[ $(id -u) -eq 0 ]] || SUDO=sudo
$SUDO apt-get -o Acquire::Retries=3 update
$SUDO apt-get -o Acquire::Retries=3 install -y --no-install-recommends \
    ca-certificates curl git make python3 xz-utils \
    nasm gcc gcc-multilib binutils gcc-mingw-w64-i686 \
    qemu-system-x86 mtools dosfstools
