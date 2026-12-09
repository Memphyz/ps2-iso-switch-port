#!/bin/sh
# hacBrewPack, the NSP packer, built from source into tools/hacbrewpack-src
# (docs/guia/08-nsp.md). Needed only for the NSP; run once, in the devkitPro
# MSYS2 bash:
#
#   sh switch/tools/get_hacbrewpack.sh
#
# The original repository (The-4n) is gone from GitHub; this is a fork with
# the same code, at a fixed commit. Its .exe needs msys-2.0.dll, so it runs
# from the MSYS2 bash.
set -e
root=$(cd "$(dirname "$0")/../.." && pwd)
dir="$root/tools/hacbrewpack-src"
repo=https://github.com/XITRIX/hacBrewPack.git
commit=745b16e

if ! command -v gcc >/dev/null 2>&1 || ! command -v make >/dev/null 2>&1; then
    echo "gcc e make do MSYS2 (repositório oficial msys):"
    pacman -S --noconfirm --needed gcc make
fi
if [ ! -d "$dir/.git" ]; then
    mkdir -p "$root/tools"
    git clone -q "$repo" "$dir"
fi
cd "$dir"
git -c advice.detachedHead=false checkout -q "$commit"
[ -f config.mk ] || cp config.mk.template config.mk
make >/dev/null
echo "pronto: $dir/hacbrewpack.exe"
