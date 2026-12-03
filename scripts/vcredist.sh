#!/usr/bin/env bash
# Fetches Microsoft's Visual C++ runtime installers listed in
# scripts/vcredist.list and checks them against the listed sums. Opt-in:
# scripts/mksystem.sh runs it only for `make system VCREDIST=1`
# (docs/VCREDIST.md). Nothing it fetches goes into the repository or into
# the images CI publishes.
#
#   vcredist.sh OUT     puts OUT/<name>/<file> for every installer it has,
#                       plus OUT/README.TXT
#
# Downloads are kept in VCREDIST_DIR (default build/vcredist) as
# <name>/<file>. A file you put there yourself is used as it is, if its
# sum matches, so a machine without access to the URLs can build too.
# VCREDIST=all takes every listed installer; VCREDIST=VC6,VC2005 (names
# from the list) takes those; VCREDIST=1 takes the ones with a sum.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
out=${1:?usage: vcredist.sh OUT}
cache=${VCREDIST_DIR:-$root/build/vcredist}
want=${VCREDIST:-1}
mkdir -p "$cache" "$out"

check() { # file hash -> 0 if the file matches
    local f=$1 h=$2 sum
    case $h in
        sha256:*) sum=$(sha256sum "$f") ;;
        sha1:*)   sum=$(sha1sum "$f") ;;
        *) return 1 ;;
    esac
    [[ ${sum%% *} == "${h#*:}" ]]
}

got=() missing=()
while read -r name file hash urls; do
    [[ -z $name || $name == \#* ]] && continue
    case ,$want, in
        ,1,|,yes,|,all,) ;;
        *,"$name",*) ;;
        *) continue ;;
    esac
    if [[ $hash == - ]]; then
        echo "vcredist: $name has no published checksum in scripts/vcredist.list, skipped" >&2
        missing+=("$name"); continue
    fi
    f="$cache/$name/$file"
    if [[ -f $f ]] && ! check "$f" "$hash"; then
        echo "vcredist: $f does not match $hash, fetching it again" >&2
        rm -f "$f"
    fi
    if [[ ! -f $f ]]; then
        mkdir -p "$cache/$name"
        for u in $urls; do
            if curl -fsSL --retry 3 -o "$f.part" "$u" && check "$f.part" "$hash"; then
                mv "$f.part" "$f"; break
            fi
            echo "vcredist: $name: no matching file from $u" >&2
            rm -f "$f.part"
        done
    fi
    if [[ -f $f ]]; then
        mkdir -p "$out/$name"
        cp "$f" "$out/$name/$file"
        got+=("$name")
    else
        missing+=("$name")
    fi
done < "$root/scripts/vcredist.list"

# What the disk tells the user (DOS line ends)
{
    echo 'Microsoft Visual C++ runtime installers'
    echo
    echo 'These are Microsoft'"'"'s own installers, unchanged, put here by the'
    echo 'build option VCREDIST (docs/VCREDIST.md in the win98rw sources).'
    echo 'They are not part of win98rw. Each one shows Microsoft'"'"'s licence'
    echo 'when you start it; installing means accepting it.'
    echo
    echo 'Run the ones a program needs, in this order:'
    for n in MSI20 VC6 VC2005R VC2005S1 VC2005; do
        [[ -d $out/$n ]] || continue
        case $n in
            MSI20)    echo '  MSI20\INSTMSIA.EXE    Windows Installer 2.0, needed by the 2005 ones' ;;
            VC6)      echo '  VC6\VC6RED.EXE        Visual C++ 6.0 (MSVCP60, MFC42, MSVCIRT)' ;;
            VC2005R)  echo '  VC2005R\VCREDIST.EXE  Visual C++ 2005 (MSVCR80, MSVCP80, MFC80)' ;;
            VC2005S1) echo '  VC2005S1\VCREDIST.EXE Visual C++ 2005 SP1' ;;
            VC2005)   echo '  VC2005\VCREDIST.EXE   Visual C++ 2005 SP1, latest update' ;;
        esac
    done
    if [[ -d $out/VC6 ]]; then
        echo
        echo 'VC6RED.EXE also puts Microsoft'"'"'s MSVCRT.DLL, OLEAUT32.DLL and'
        echo 'COMCTL32.DLL in place of win98rw'"'"'s own when theirs are newer.'
        echo 'Keep a copy of the disk image before you run it.'
    fi
    echo
    echo 'Visual C++ .NET 2002 and 2003 have no installer: programs built'
    echo 'with them bring MSVCR70.DLL or MSVCR71.DLL themselves.'
} | sed 's/$/\r/' > "$out/README.TXT"

echo "vcredist: ${#got[@]} installer(s): ${got[*]:-none}${missing:+; not fetched: ${missing[*]}}"
