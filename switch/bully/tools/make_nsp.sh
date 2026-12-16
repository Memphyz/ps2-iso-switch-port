#!/bin/sh
# Bully as an NSP: the loader, the 1.4.311 library and the data packs in the romfs. Personal use only.
set -e
cd "$(dirname "$0")"; root=$(cd ../.. && pwd); bin=/c/devkitPro/tools/bin; title=01004255C0D10000
[ -f sd/assets/data_4.zip.idx ] || { echo "faltam os pacotes de dados (tools/make_packs.py)" >&2; exit 1; }
rm -rf nsp; mkdir -p nsp/exefs nsp/control nsp/romfs/assets
"$bin/elf2nso" bully_nx/bully_nx.elf nsp/exefs/main
"$bin/npdmtool" "${NPDM:-bully.json}" nsp/exefs/main.npdm 2>/dev/null
"$bin/nacptool" --create "Bully: Anniversary Edition" "ps2-iso-switch-port" 1.4.311 nsp/control/control.nacp --titleid=0x$title
for l in AmericanEnglish BritishEnglish Japanese French German LatinAmericanSpanish Spanish Italian Dutch CanadianFrench Portuguese Russian Korean TraditionalChinese SimplifiedChinese BrazilianPortuguese; do cp icon-bully.jpg nsp/control/icon_$l.dat; done
ln sd/libBully.so sd/libc++_shared.so nsp/romfs/
ln sd/assets/data_*.zip sd/assets/data_*.idx nsp/romfs/assets/
mkdir -p nsp/romfs/assets/movies; ln sd/assets/movies/* nsp/romfs/assets/movies/   # the intro and the logo
cp -r sd/assets/rockstar nsp/romfs/assets/
home=$(cygpath -u "$USERPROFILE")
cd nsp; "$root/tools/hacbrewpack-src/hacbrewpack.exe" -k "$home/.switch/prod.keys" --exefsdir exefs --romfsdir romfs --controldir control --nologo --titleid $title --nspdir . > pack.log 2>&1 || { grep -viE 'key' pack.log | tail -20; exit 1; }
mkdir -p "$root/build/nsp"; mv $title.nsp "$root/build/nsp/Bully.nsp"; ls -la "$root/build/nsp/Bully.nsp"
