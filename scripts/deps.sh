#!/usr/bin/env bash
# Host packages for building and testing win98rw (Ubuntu 24.04): the tools
# around the compilers (QEMU's runtime libraries included), and what
# scripts/toolchain.sh needs to build the compilers.
# Used by the Dockerfile and by CI so both use the same environment.
set -euo pipefail
SUDO=; [[ $(id -u) -eq 0 ]] || SUDO=sudo
$SUDO apt-get -o Acquire::Retries=3 update
$SUDO apt-get -o Acquire::Retries=3 install -y --no-install-recommends \
    ca-certificates curl git make python3 xz-utils bzip2 \
    gcc g++ bison flex texinfo libgmp-dev libmpfr-dev libmpc-dev \
    libglib2.0-0t64 libpixman-1-0 mtools dosfstools
