#!/usr/bin/env bash
# Fetches the Liberation Fonts 2.1.5 (SIL OFL 1.1, THIRD_PARTY.md), the
# TrueType fonts win98rw ships, from the Ubuntu 24.04 archive (the package
# is checked against its SHA-256), and puts them in build/ttf under 8.3
# names, unchanged, with their licence as LIBERATN.TXT. They are not kept
# in the repository.
set -euo pipefail
root=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
b=${B:-$root/build}
out="$b/ttf"
url=http://archive.ubuntu.com/ubuntu/pool/main/f/fonts-liberation/fonts-liberation_2.1.5-3_all.deb
sum=065c2ab1abc9108b17d401016dc594b79750904390f095845c93bb06e1153acc
names=(Sans:LSANS Serif:LSERIF Mono:LMONO)
[[ -f "$out/LMONOBI.TTF" && -f "$out/LIBERATN.TXT" ]] && exit 0
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
for i in 1 2 3 4; do
    curl -fsSL --retry 3 -o "$tmp/f.deb" "$url" && break
    [[ $i -eq 4 ]] && { echo "cannot fetch $url" >&2; exit 1; }
    sleep $((i * 5))
done
echo "$sum  $tmp/f.deb" | sha256sum -c --quiet
dpkg-deb -x "$tmp/f.deb" "$tmp/x"
src="$tmp/x/usr/share/fonts/truetype/liberation"
mkdir -p "$out"
for n in "${names[@]}"; do
    fam=${n%%:*} short=${n#*:}
    cp "$src/Liberation$fam-Regular.ttf" "$out/$short.TTF"
    cp "$src/Liberation$fam-Bold.ttf" "$out/${short}B.TTF"
    cp "$src/Liberation$fam-Italic.ttf" "$out/${short}I.TTF"
    cp "$src/Liberation$fam-BoldItalic.ttf" "$out/${short}BI.TTF"
done
sed 's/$/\r/' "$tmp/x/usr/share/doc/fonts-liberation/copyright" > "$out/LIBERATN.TXT"
