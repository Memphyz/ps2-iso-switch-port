#!/bin/sh
# Ghost Rider as an NSP (docs/jogos/ghost-rider/build.md), the disc inside:
#
#   sh switch/ghostrider/tools/make_nsp.sh [build dir] [prod.keys]
#
# The disc is the PC pipeline's extracted one (build/gr-pc/data/ghostrider/discs/usa,
# GOW_DISC_DIR to change it). Only saves and settings go to the SD card,
# the rest travels in the romfs, as romfs:/usa/ (switch/ghostrider/src/gow_nx_startup.cpp).
# Build dir defaults to build/gr-nx; prod.keys to the Windows user's
# .switch/ (the console's own, from Lockpick_RCM). hacbrewpack comes from
# switch/tools/get_hacbrewpack.sh. Out: build/nsp/GhostRider.nsp, the user's
# own: never shared, never committed.
set -e
root=$(cd "$(dirname "$0")/../../.." && pwd)
build="${1:-$root/build/gr-nx}"
home=$HOME
[ -n "$USERPROFILE" ] && command -v cygpath >/dev/null 2>&1 && home=$(cygpath -u "$USERPROFILE")
keys="${2:-}"
[ -n "$keys" ] || keys="$home/.switch/prod.keys"
pack="$root/tools/hacbrewpack-src/hacbrewpack.exe"
bin="${DEVKITPRO:-/opt/devkitpro}/tools/bin"
[ -d "$bin" ] || bin=/c/devkitPro/tools/bin
disc="${GOW_DISC_DIR:-$root/build/gr-pc/data/ghostrider/discs/usa}"
# Application id (0100...: Atmosphère's hbmenu takeover works only for
# those). "GR" (4752) and C0D1; a real game's id is unlikely to collide.
title=01004752C0D10000
name="Ghost Rider"
version=0.1.0

missing=""
[ -f "$build/gow.elf" ] || missing="$missing\n  - o ELF ($build/gow.elf): compile o alvo gow primeiro"
[ -f "$keys" ] || missing="$missing\n  - o prod.keys do seu console ($keys)"
[ -x "$pack" ] || missing="$missing\n  - o hacbrewpack: rode sh switch/tools/get_hacbrewpack.sh"
[ -f "$disc/SLUS_213.06" ] || missing="$missing\n  - o disco extraído ($disc): rode o pipeline do PC (estágio discs)"
if [ -n "$missing" ]; then
    printf "NSP Ghost Rider: falta$missing\n" >&2
    exit 1
fi

out="$build/nsp"
# On Windows the romfs folder must tell upper and lower case apart, or the
# lower-case names below are the same file as the disc's (cp: "are the same
# file") and the script stops. NTFS does it per folder (new subfolders
# inherit it), but fsutil may be refused in some folders (C:\Github here:
# "Access is denied", and still exit 0): then the staging goes under
# %LOCALAPPDATA%, on the same volume for the hard links.
case_sensitive() {
    command -v fsutil.exe >/dev/null 2>&1 || return 0 # not Windows
    fsutil.exe file setCaseSensitiveInfo "$(cygpath -w "$1")" enable >/dev/null 2>&1
    fsutil.exe file queryCaseSensitiveInfo "$(cygpath -w "$1")" 2>/dev/null | grep -q enabled
}
rm -rf "$out"
mkdir -p "$out/romfs"
if ! case_sensitive "$out/romfs"; then
    rm -rf "$out"
    out="$(cygpath -u "$LOCALAPPDATA")/ps2-iso-switch-port/ghostrider-nsp"
    rm -rf "$out"
    mkdir -p "$out/romfs"
    case_sensitive "$out/romfs" ||
        { echo "NSP Ghost Rider: nenhuma pasta com maiúsculas/minúsculas distintas para o romfs (fsutil)" >&2; exit 1; }
fi
mkdir -p "$out/exefs" "$out/control" "$out/romfs/usa"
# elf2nso refuses a file over 2 GB, which the debug information alone passes
strip="$bin/../../devkitA64/bin/aarch64-none-elf-strip"
"$strip" -g -o "$build/gow-nodebug.elf" "$build/gow.elf" || exit 1
"$bin/elf2nso" "$build/gow-nodebug.elf" "$out/exefs/main" || exit 1
"$bin/npdmtool" "$root/switch/ghostrider/nsp/gow.json" "$out/exefs/main.npdm" 2>/dev/null
"$bin/nacptool" --create "$name" "ps2-iso-switch-port" "$version" "$out/control/control.nacp" --titleid=0x$title
icon="$root/tools/art/icon-ghostrider.jpg"
[ -f "$icon" ] || icon="${DEVKITPRO:-/opt/devkitpro}/libnx/default_icon.jpg"
for lang in AmericanEnglish BritishEnglish Japanese French German LatinAmericanSpanish Spanish Italian Dutch \
    CanadianFrench Portuguese Russian Korean TraditionalChinese SimplifiedChinese BrazilianPortuguese; do
    cp "$icon" "$out/control/icon_$lang.dat"
done
# The disc as the pipeline extracted it, by hard links (no gigabytes
# copied). Its memory cards and save-slot pictures stay out: the runtime
# writes those, and the romfs is read-only.
(cd "$disc" && find . -type d \( -name mc0 -o -name mc1 -o -name .gow-save-slots \) -prune -o -type f ! -name "*.orig" ! -name "*.hero-backup" -print) |
while IFS= read -r file; do
    mkdir -p "$out/romfs/usa/$(dirname "$file")"
    ln "$disc/$file" "$out/romfs/usa/$file" 2>/dev/null || cp "$disc/$file" "$out/romfs/usa/$file"
done
# The game asks for its IOP modules in lower case ("IOP_MOD/sio2man.irx"),
# the disc has them in upper case, and the romfs, unlike Windows, tells them
# apart: without these the modules fell back to HLE or did not load, and the
# boot stopped before the first frame. Small files only: a second name for
# the big archives would double the NSP.
(cd "$out/romfs/usa" && find . -type f -size -16M) | while IFS= read -r file; do
    lower=$(dirname "$file")/$(basename "$file" | tr 'A-Z' 'a-z')
    [ "$lower" = "$file" ] || ln "$out/romfs/usa/$file" "$out/romfs/usa/$lower" 2>/dev/null || cp "$out/romfs/usa/$file" "$out/romfs/usa/$lower"
done

cd "$out"
"$pack" -k "$keys" --exefsdir exefs --romfsdir romfs --controldir control --nologo \
    --titleid $title --nspdir . >pack.log 2>&1 || { cat pack.log >&2; exit 1; }
dest="${GOW_NSP_DIR:-$root/build/nsp}"
mkdir -p "$dest"
mv "$out/$title.nsp" "$dest/GhostRider.nsp"
rm -rf "$out/romfs"
echo "NSP: $dest/GhostRider.nsp ($(du -h "$dest/GhostRider.nsp" | cut -f1))"
