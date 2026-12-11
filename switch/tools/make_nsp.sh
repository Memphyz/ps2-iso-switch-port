#!/bin/sh
# The game as an NSP, from the build's ELF (docs/guia/08-nsp.md). Run by the
# ghclassic_nsp* targets, or by hand:
#
#   sh switch/tools/make_nsp.sh [build dir] [prod.keys] [edition]
#
# edition: empty for the plain NSP (discs read off the SD), or gh2, gh1,
# gh80s for a complete one, that game's discs inside (GH2's always: it is
# the one that runs) and opening as that game. Discs come from ISOS/
# (GHC_ISO_DIR to change it), found by name; GHC_DISC_GH2, GHC_DISC_GH1 and
# GHC_DISC_GH80S name one outright. Build dir defaults to build/nx;
# prod.keys to the Windows user's .switch/ (the console's own, from
# Lockpick_RCM). hacbrewpack comes from switch/tools/get_hacbrewpack.sh.
# Out: build/nsp/GHClassic[-<GAME>].nsp (or $GHC_NSP_DIR), the user's own: never shared,
# never committed.
set -e
root=$(cd "$(dirname "$0")/../.." && pwd)
build="${1:-$root/build/nx}"
home=$HOME
[ -n "$USERPROFILE" ] && command -v cygpath >/dev/null 2>&1 && home=$(cygpath -u "$USERPROFILE")
keys="${2:-}"
[ -n "$keys" ] || keys="$home/.switch/prod.keys"
edition="${3:-}"
pack="$root/tools/hacbrewpack-src/hacbrewpack.exe"
bin="${DEVKITPRO:-/opt/devkitpro}/tools/bin"
[ -d "$bin" ] || bin=/c/devkitPro/tools/bin
version=$(sed -n 's/^set(GHC_PORT_VERSION "\(.*\)")$/\1/p' "$root/CMakeLists.txt")
isos="${GHC_ISO_DIR:-$root/ISOS}"

# The first image under ISOS/ whose name matches, else what the variable names.
disc() {
    if [ -n "$2" ]; then
        echo "$2"
        return
    fi
    find "$isos" -type f -iname "$1" 2>/dev/null | sort | head -1
}

# Application ids (0100...): Atmosph�re's hbmenu takeover (hold R while
# opening) works only for those. "GH" (4748) and C1A5 ("classic") make a
# collision with a real game's id unlikely; 0x2000 apart, so one's update
# (+0x800) and add-ons (+0x1000...) never reach the next. The data
# directory follows the edition, not the id: saves stay across id changes.
case "$edition" in
"")    title=01004748C1A50000; name="GH Classic"; file=GHClassic; games="" ;;
gh2)   title=01004748C1A52000; name="GH Classic: Guitar Hero II"; file=GHClassic-GH2; games="gh2" ;;
gh1)   title=01004748C1A54000; name="GH Classic: Guitar Hero"; file=GHClassic-GH1; games="gh2 gh1" ;;
gh80s) title=01004748C1A56000; name="GH Classic: Rocks the 80s"; file=GHClassic-GH80s; games="gh2 gh80s" ;;
*)     echo "NSP: edição desconhecida '$edition' (gh2, gh1 ou gh80s)" >&2; exit 1 ;;
esac

missing=""
[ -f "$build/ghclassic.elf" ] || missing="$missing\n  - o ELF ($build/ghclassic.elf): compile o alvo ghclassic primeiro"
[ -f "$keys" ] || missing="$missing\n  - o prod.keys do seu console ($keys): rode o Lockpick_RCM e copie sd:/switch/prod.keys para lá, ou passe -DGHC_PROD_KEYS=<arquivo> no cmake"
[ -x "$pack" ] || missing="$missing\n  - o hacbrewpack: rode sh switch/tools/get_hacbrewpack.sh"
discs=""
for game in $games; do
    case $game in
    gh2)   image=$(disc "*Guitar Hero II*.iso" "$GHC_DISC_GH2") ;;
    gh1)   image=$(disc "Guitar Hero (*).iso" "$GHC_DISC_GH1"); [ -n "$image" ] || image=$(disc "Guitar Hero.iso" "") ;;
    gh80s) image=$(disc "*80s*.iso" "$GHC_DISC_GH80S") ;;
    esac
    if [ -z "$image" ] || [ ! -f "$image" ]; then
        missing="$missing\n  - o disco de $game em $isos (ou GHC_DISC_$(echo $game | tr a-z A-Z)=<arquivo>)"
    else
        discs="$discs$image
"
    fi
done
if [ -n "$missing" ]; then
    printf "NSP $file: falta$missing\n" >&2
    exit 1
fi

out="$build/nsp${edition:+-$edition}"
rm -rf "$out"
mkdir -p "$out/exefs" "$out/control" "$out/romfs"
"$bin/elf2nso" "$build/ghclassic.elf" "$out/exefs/main"
"$bin/npdmtool" "$root/switch/nsp/ghclassic.json" "$out/exefs/main.npdm" 2>/dev/null
"$bin/nacptool" --create "$name" "ps2-iso-switch-port" "$version" "$out/control/control.nacp" --titleid=0x$title
# The game's box art when switch/tools/get_icons.sh has made it (tools/art,
# never committed), else libnx's default.
icon="$root/tools/art/icon-${edition:-classic}.jpg"
[ -f "$icon" ] || icon="${DEVKITPRO:-/opt/devkitpro}/libnx/default_icon.jpg"
# One per language the NACP lists: the home menu shows the system
# language's, so a console in Brazilian Portuguese needs its own copy.
for lang in AmericanEnglish BritishEnglish Japanese French German LatinAmericanSpanish Spanish Italian Dutch \
    CanadianFrench Portuguese Russian Korean TraditionalChinese SimplifiedChinese BrazilianPortuguese; do
    cp "$icon" "$out/control/icon_$lang.dat"
done
if [ -z "$edition" ]; then
    # hacbrewpack wants a romfs; this one reads everything off the SD.
    echo "GH Classic: os arquivos do jogo ficam no SD, em /switch/ghclassic." > "$out/romfs/leiame.txt"
else
    # Where upstream's portable install looks (switch/src/nx_edition.cpp).
    # Hard links: the same bytes, not gigabytes copied.
    mkdir -p "$out/romfs/PUT_DISC_HERE"
    echo "$discs" | while IFS= read -r image; do
        [ -n "$image" ] || continue
        ln "$image" "$out/romfs/PUT_DISC_HERE/" 2>/dev/null || cp "$image" "$out/romfs/PUT_DISC_HERE/"
        echo "  disco: $(basename "$image")"
    done
    echo "$edition" > "$out/romfs/edition.txt"
fi

cd "$out"
"$pack" -k "$keys" --exefsdir exefs --romfsdir romfs --controldir control --nologo \
    --titleid $title --nspdir . >pack.log 2>&1 || { cat pack.log >&2; exit 1; }
dest="${GHC_NSP_DIR:-$root/build/nsp}"
mkdir -p "$dest"
mv "$out/$title.nsp" "$dest/$file.nsp"
# Only the links and the small parts are left: the NSP holds it all.
rm -rf "$out/romfs"
echo "NSP: $dest/$file.nsp ($(du -h "$dest/$file.nsp" | cut -f1))"
