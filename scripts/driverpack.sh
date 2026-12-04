#!/usr/bin/env bash
# Fetches the driver packs listed in scripts/driverpack.list at their
# pinned commits and lays them out for the system disk. Opt-in:
# scripts/mksystem.sh runs it only for `make system DRIVERPACK=...`
# (docs/DRIVERPACK.md). Nothing it fetches goes into the repository or into
# the images CI publishes.
#
#   driverpack.sh OUT   makes OUT/<pack>/<class><nnn>/ for every driver
#                       folder, OUT/DRVINDEX.TXT (DRVINST /X) and
#                       OUT/README.TXT
#
# DRIVERPACK=1 takes BASE; DRIVERPACK=all every pack; DRIVERPACK=BASE,EXTRA
# (names from the list) those. DRIVERPACK_CLASSES (default "GFX SND HDC
# MBD") picks the kinds of driver: win98rw has no network, so NIC and the
# DOS network drivers (NDIS2) are left out unless named ("all" takes all).
# DRIVERPACK_LOCAL=dir adds a folder of drivers of your own as
# OUT/LOCAL/<subfolder>. Clones are kept in DRIVERPACK_DIR (default
# build/driverpack); a folder <name>/ you put there without .git (a copy
# of the repository) is used as it is.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
out=${1:?usage: driverpack.sh OUT}
cache=${DRIVERPACK_DIR:-$root/build/driverpack}
want=${DRIVERPACK:-1}
classes=${DRIVERPACK_CLASSES:-GFX SND HDC MBD}
drvinst=${DRVINST:-$root/build/host/drvinst}
mkdir -p "$cache" "$out"

fetch() { # name repo commit -> the tree in $cache/$name
    local name=$1 repo=$2 commit=$3 d=$cache/$1
    if [[ -d $d && ! -e $d/.git ]]; then
        echo "driverpack: $name: using $d as it is (no git, not checked)" >&2
        return 0
    fi
    if [[ ! -d $d/.git ]]; then
        rm -rf "$d"
        git init -q "$d"
        git -C "$d" remote add origin "$repo"
    fi
    if [[ $(git -C "$d" rev-parse -q --verify HEAD 2>/dev/null) != "$commit" ]]; then
        local i
        for i in 1 2 3 4; do
            git -C "$d" fetch -q --depth 1 origin "$commit" && break
            echo "driverpack: $name: fetch failed, retrying" >&2
            sleep $((i * 5))
        done
        git -C "$d" -c advice.detachedHead=false checkout -q --force FETCH_HEAD
    fi
    [[ $(git -C "$d" rev-parse HEAD) == "$commit" ]]
}

# the class of a driver folder: "[GFX]_ati_rage" -> GFX, "NDIS2" -> NDIS2
class_of() { local n=$1; [[ $n == \[*\]* ]] && { n=${n#[}; echo "${n%%]*}"; } || echo "$n"; }
wanted() { [[ $classes == all || " $classes " == *" $1 "* ]]; }

# copies a driver folder with the files that have DOS names (8.3);
# documents for other systems and long-named files stay behind
copy_folder() { # src dst
    local src=$1 dst=$2 f rel base name ext
    mkdir -p "$dst"
    while IFS= read -r -d '' f; do
        rel=${f#"$src"/}
        case /${rel,,}/ in
            */linux/*|*/nt/*|*/nt40/*|*/win2000/*|*/win2k/*|*/winxp/*|*/os2/*|*/manual/*) continue ;;
        esac
        base=${rel##*/}
        name=${base%.*}; ext=; [[ $base == *.* ]] && ext=${base##*.}
        if [[ $base == *:* || ${#name} -gt 8 || ${#ext} -gt 3 || $name == *.* || $base =~ [[:space:]+,\;=\[\]] ]]; then
            continue
        fi
        mkdir -p "$dst/$(dirname "$rel")"
        cp "$f" "$dst/$rel"
    done < <(find "$src" -type f -print0 | sort -z)
}

got=() missing=() map=()
while read -r name repo commit; do
    [[ -z $name || $name == \#* ]] && continue
    case ,$want, in
        ,1,|,yes,) [[ $name == BASE ]] || continue ;;
        ,all,) ;;
        *,"$name",*) ;;
        *) continue ;;
    esac
    if ! fetch "$name" "$repo" "$commit"; then
        echo "driverpack: $name: cannot get $repo at $commit" >&2
        missing+=("$name"); continue
    fi
    declare -A count=()
    n=0
    while IFS= read -r -d '' dir; do
        folder=${dir##*/}
        cls=$(class_of "$folder")
        wanted "$cls" || continue
        short=${cls:0:5}
        count[$short]=$(( ${count[$short]:-0} + 1 ))
        dst=$(printf '%s%03d' "$short" "${count[$short]}")
        copy_folder "$dir" "$out/$name/$dst"
        map+=("$name\\$dst  $folder")
        n=$((n + 1))
    done < <(find "$cache/$name" -mindepth 1 -maxdepth 1 -type d ! -name '.*' -print0 | sort -z)
    unset count
    got+=("$name ($n)")
done < "$root/scripts/driverpack.list"

if [[ -n ${DRIVERPACK_LOCAL:-} ]]; then
    for dir in "$DRIVERPACK_LOCAL"/*/; do
        [[ -d $dir ]] || continue
        folder=$(basename "$dir")
        short=$(printf '%.8s' "${folder^^}" | tr -c 'A-Z0-9_\n-' '_')
        copy_folder "${dir%/}" "$out/LOCAL/$short"
        map+=("LOCAL\\$short  $folder")
    done
    got+=("LOCAL")
fi

"$drvinst" /X "$out"

# What the disk tells the user (DOS line ends)
{
    echo 'Driver pack'
    echo
    echo 'Windows 95/98 drivers of their hardware makers, collected for'
    echo 'Windows 98 QuickInstall (github.com/oerg866), put here by the build'
    echo 'option DRIVERPACK (docs/DRIVERPACK.md in the win98rw sources). They'
    echo 'are not part of win98rw; each belongs to its maker.'
    echo
    echo 'Control Panel, Drivers, "Find drivers" lists the devices of this'
    echo 'computer and the best driver for each; "Install" installs it. The'
    echo 'same from DOS (or Start, Run without W32RUN):'
    echo '  W32RUN DRVINST /F         lists them'
    echo '  W32RUN DRVINST /F /A      installs the best driver of every'
    echo '                            device that has none'
    echo '  W32RUN DRVINST /X C:\DRIVERS   makes DRVINDEX.TXT again after'
    echo '                            you add a folder of drivers here'
    echo
    echo 'Folders:'
    for m in "${map[@]}"; do echo "  $m"; done
} | sed 's/$/\r/' > "$out/README.TXT"

echo "driverpack: ${got[*]:-none}${missing:+; not fetched: ${missing[*]}}; $(du -sm "$out" | cut -f1) MiB"
