#!/bin/sh
# The NSPs' icons: each game's box art from libretro-thumbnails (named as
# Redump names the discs), made the 256x256 JPEG a NACP icon has to be.
# Into tools/art/ (ignored by git: the art is the games', never committed);
# switch/tools/make_nsp.sh takes tools/art/icon-<game>.jpg when it is there.
#
#   sh switch/tools/get_icons.sh
set -e
root=$(cd "$(dirname "$0")/../.." && pwd)
art="$root/tools/art"
mkdir -p "$art"
base=https://raw.githubusercontent.com/libretro-thumbnails/Sony_-_PlayStation_2/master/Named_Boxarts

# A square of the picture (x, y, side in its pixels) as a 256x256 JPEG, at a
# quality that keeps it far under the NACP's 128 KB.
square() {
    game=$1
    x=$2
    y=$3
    side=$4
    win=$(cygpath -w "$art")
    powershell.exe -NoProfile -Command "
        Add-Type -AssemblyName System.Drawing
        \$src = [Drawing.Image]::FromFile('$win\\$game.png')
        \$dst = New-Object Drawing.Bitmap 256, 256
        \$g = [Drawing.Graphics]::FromImage(\$dst)
        \$g.InterpolationMode = 'HighQualityBicubic'
        \$g.DrawImage(\$src, (New-Object Drawing.Rectangle 0, 0, 256, 256), (New-Object Drawing.Rectangle $x, $y, $side, $side), 'Pixel')
        \$codec = [Drawing.Imaging.ImageCodecInfo]::GetImageEncoders() | Where-Object { \$_.MimeType -eq 'image/jpeg' }
        \$params = New-Object Drawing.Imaging.EncoderParameters 1
        \$params.Param[0] = New-Object Drawing.Imaging.EncoderParameter ([Drawing.Imaging.Encoder]::Quality), 90L
        \$dst.Save('$win\\icon-$game.jpg', \$codec, \$params)
        \$g.Dispose(); \$dst.Dispose(); \$src.Dispose()
    "
    echo "ícone: $art/icon-$game.jpg ($(wc -c < "$art/icon-$game.jpg") bytes)"
}

# The cover, from under the PlayStation 2 band: where its logo is.
fetch() {
    url="$base/$(echo "$2" | sed 's/ /%20/g').png"
    curl -sfL -m 60 "$url" -o "$art/$1.png"
    square "$1" "$3" "$4" "$5"
}

# The covers are 512 wide, about 726 high.
fetch gh2 "Guitar Hero II (USA)" 0 85 512
fetch gh1 "Guitar Hero (USA)" 68 216 444
fetch gh80s "Guitar Hero Encore - Rocks the 80s (USA)" 0 85 512
# The plain NSP: upstream's own icon, GH Classic's.
cp "$root/upstream/GHClassic/assets/icon.png" "$art/classic.png"
square classic 0 0 1024
