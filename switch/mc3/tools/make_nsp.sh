#!/bin/sh
# Midnight Club 3 Remix as an NSP: the program. The disc's files, the saves and
# the settings stay in sdmc:/switch/mcdub3remix-nx, shared with the NRO.
# Personal use only. After build.sh, in devkitPro's bash:
#
#   sh switch/mc3/tools/make_nsp.sh        -> build/nsp/MidnightClub3.nsp
#
#   PROD_KEYS=<file>   default %USERPROFILE%\.switch\prod.keys
set -e
root=$(cd "$(dirname "$0")/../../.." && pwd); bin=/opt/devkitpro/tools/bin; title=01004D4333C10000
elf="$root/build/mc3-nx/mcdub3remix.elf"; stage="$root/build/mc3/nsp"; icon="$root/build/mc3/icon.jpg"
home=$(cygpath -u "${USERPROFILE:-C:/Users/$(id -un)}")  # a login shell loses USERPROFILE
keys="${PROD_KEYS:-$home/.switch/prod.keys}"
[ -f "$elf" ] || { echo "erro: sem $elf; rode switch/mc3/tools/build.sh" >&2; exit 1; }
[ -f "$keys" ] || { echo "erro: sem $keys (docs/guia/08-nsp.md)" >&2; exit 1; }
[ -f "$icon" ] || { echo "erro: sem $icon (JPEG de 256x256)" >&2; exit 1; }
rm -rf "$stage"; mkdir -p "$stage/exefs" "$stage/control" "$stage/romfs" "$root/build/nsp"
"$bin/elf2nso" "$elf" "$stage/exefs/main" > /dev/null
"$bin/npdmtool" "$root/switch/mc3/nsp/mc3.json" "$stage/exefs/main.npdm" 2> /dev/null
"$bin/nacptool" --create "Midnight Club 3: DUB Edition Remix" "ps2-iso-switch-port" 1.1.0 "$stage/control/control.nacp" --titleid=0x$title > /dev/null
for l in AmericanEnglish BritishEnglish Japanese French German LatinAmericanSpanish Spanish Italian Dutch CanadianFrench Portuguese Russian Korean TraditionalChinese SimplifiedChinese BrazilianPortuguese; do
    cp "$icon" "$stage/control/icon_$l.dat"
done
echo "Os arquivos do jogo ficam em sdmc:/switch/mcdub3remix-nx" > "$stage/romfs/leia-me.txt"
cd "$stage"
"$root/tools/hacbrewpack-src/hacbrewpack.exe" -k "$keys" --exefsdir exefs --romfsdir romfs --controldir control \
    --nologo --titleid $title --nspdir . > pack.log 2>&1 || { grep -vi key pack.log | tail -20; exit 1; }
mv $title.nsp "$root/build/nsp/MidnightClub3.nsp"
ls -la "$root/build/nsp/MidnightClub3.nsp"
