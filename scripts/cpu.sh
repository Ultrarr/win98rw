# Sourced by mkimages.sh, test-qemu.sh, bench.sh and qprof.sh: the build
# folder and the target CPU of the build (Makefile CPU=..., docs/BUILD.md).
#   CPU  486 (default), pmmx or p2
#   B    the build folder: build/ for 486, build/pmmx/ and build/p2/ for
#        the others; relative to the repository root, or absolute
# Needs $root. Sets b (the absolute build folder), build_cpu, cpu_level (4 = 486,
# 5 = Pentium MMX, 6 = Pentium II class) and the function qemu_level CPU,
# the level of a QEMU -cpu model as the profiles use them.
build_cpu=${CPU:-486}
case $build_cpu in
    486) cpu_level=4 ;;
    pmmx) cpu_level=5 ;;
    p2) cpu_level=6 ;;
    *) echo "CPU must be 486, pmmx or p2, not $build_cpu" >&2; exit 1 ;;
esac
if [[ $build_cpu == 486 ]]; then b=${B:-build}; else b=${B:-build/$build_cpu}; fi
[[ $b == /* ]] || b="$root/$b"
b=${b%/}
qemu_level() { # QEMU -cpu model (486,tsc=on / pentium,mmx=on / pentium3)
    case ${1%%,*} in
        486) echo 4 ;;
        pentium) [[ $1 == *mmx=on* ]] && echo 5 || echo 4 ;;
        *) echo 6 ;;
    esac
}
