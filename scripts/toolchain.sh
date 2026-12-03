#!/usr/bin/env bash
# Builds the win98rw toolchain from source into PREFIX (default /opt/w98tc):
#   i686-elf-*          binutils + GCC (C only) for the kernel and VxDs
#   i686-w64-mingw32-*  binutils + GCC (C, and C++ without libstdc++ for the
#                       ReactOS PortCls of the WDM layer) + mingw-w64 against
#                       MSVCRT.DLL, defaulting to -march=i486 so its runtime
#                       runs on a 486
#   nasm
# Versions are in scripts/toolchain.env. Needs a host C/C++ compiler, make,
# bison, flex, texinfo and the GMP, MPFR and MPC development packages.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
source "$here/toolchain.env"
prefix=${1:-/opt/w98tc}
jobs=${JOBS:-$(nproc)}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
export PATH="$prefix/bin:$PATH"
cd "$work"

fetch() { # url file
    for i in 1 2 3 4; do
        curl -fL --retry 3 -o "$2" "$1" && return 0
        sleep $((i * 5))
    done
    echo "cannot download $1" >&2
    exit 1
}

gnu=https://ftpmirror.gnu.org/gnu
fetch "$gnu/binutils/binutils-$BINUTILS_VER.tar.xz" binutils.tar.xz
fetch "$gnu/gcc/gcc-$GCC_VER/gcc-$GCC_VER.tar.xz" gcc.tar.xz
fetch "https://downloads.sourceforge.net/project/mingw-w64/mingw-w64/mingw-w64-release/mingw-w64-v$MINGW_VER.tar.bz2" mingw.tar.bz2
fetch "https://www.nasm.us/pub/nasm/releasebuilds/$NASM_VER/nasm-$NASM_VER.tar.xz" nasm.tar.xz
for f in binutils.tar.xz gcc.tar.xz mingw.tar.bz2 nasm.tar.xz; do tar xf "$f"; done

common=(--prefix="$prefix" --disable-nls --disable-werror)

# NASM
(cd "nasm-$NASM_VER" && ./configure --prefix="$prefix" >/dev/null && make -j"$jobs" >/dev/null && make install >/dev/null)

# i686-elf: binutils and a freestanding C compiler with libgcc
mkdir b-elf && (cd b-elf && "../binutils-$BINUTILS_VER/configure" "${common[@]}" --target=i686-elf \
    --disable-gdb --disable-sim --disable-gprofng >/dev/null && make -j"$jobs" >/dev/null && make install >/dev/null)
mkdir g-elf && (cd g-elf && "../gcc-$GCC_VER/configure" "${common[@]}" --target=i686-elf \
    --enable-languages=c --without-headers --disable-shared --disable-libssp \
    --disable-libquadmath --disable-libgomp --with-arch=i486 --with-tune=pentium >/dev/null &&
    make -j"$jobs" all-gcc all-target-libgcc >/dev/null && make install-gcc install-target-libgcc >/dev/null)

# i686-w64-mingw32: binutils, headers, GCC, CRT (msvcrt.dll), libgcc
mw=i686-w64-mingw32
mkdir b-mw && (cd b-mw && "../binutils-$BINUTILS_VER/configure" "${common[@]}" --target=$mw \
    --disable-gdb --disable-sim --disable-gprofng >/dev/null && make -j"$jobs" >/dev/null && make install >/dev/null)
mkdir h-mw && (cd h-mw && "../mingw-w64-v$MINGW_VER/mingw-w64-headers/configure" --host=$mw \
    --prefix="$prefix/$mw" --with-default-msvcrt=msvcrt >/dev/null &&
    make install >/dev/null)
mkdir g-mw && (cd g-mw && "../gcc-$GCC_VER/configure" "${common[@]}" --target=$mw \
    --enable-languages=c,c++ --disable-libstdcxx --disable-shared --enable-static --disable-multilib \
    --enable-threads=win32 --disable-libssp --disable-libquadmath --disable-libgomp \
    --disable-sjlj-exceptions --with-dwarf2 \
    --with-arch=i486 --with-tune=pentium >/dev/null && make -j"$jobs" all-gcc >/dev/null &&
    make install-gcc >/dev/null)
mkdir c-mw && (cd c-mw && "../mingw-w64-v$MINGW_VER/mingw-w64-crt/configure" --host=$mw \
    --prefix="$prefix/$mw" --with-default-msvcrt=msvcrt --disable-lib64 --enable-lib32 \
    CFLAGS="-O2 -march=i486 -mtune=pentium" >/dev/null && make -j"$jobs" >/dev/null && make install >/dev/null)
(cd g-mw && make -j"$jobs" >/dev/null && make install >/dev/null)

# smaller: no docs, stripped host binaries
rm -rf "$prefix/share/info" "$prefix/share/man" "$prefix/share/doc"
find "$prefix/bin" "$prefix/libexec" -type f -perm -u+x -exec strip --strip-unneeded {} + 2>/dev/null || true
for t in nasm i686-elf-gcc i686-elf-ld $mw-gcc $mw-ld; do "$t" --version | head -1; done
