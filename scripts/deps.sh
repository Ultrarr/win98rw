#!/usr/bin/env bash
# Host packages for building and testing win98rw (Ubuntu 24.04): the tools
# around the compilers, and what scripts/toolchain.sh needs to build them.
# Used by the Dockerfile and by CI so both use the same environment.
set -euo pipefail
SUDO=; [[ $(id -u) -eq 0 ]] || SUDO=sudo
$SUDO apt-get -o Acquire::Retries=3 update
$SUDO apt-get -o Acquire::Retries=3 install -y --no-install-recommends \
    ca-certificates curl git make python3 xz-utils bzip2 \
    gcc g++ bison flex texinfo libgmp-dev libmpfr-dev libmpc-dev \
    qemu-system-x86 mtools dosfstools
