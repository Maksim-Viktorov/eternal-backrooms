#!/bin/sh
# Downloads the CC0 textures from ambientCG (https://ambientcg.com) and prepares them for the program,
# as 1024 x 1024 colour images in assets/textures/. Needs curl, unzip and ImageMagick 6 or 7.
# The prepared images are already in the repository, so this only needs running to change them.
set -e
cd "$(dirname "$0")/.."
out=assets/textures
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
mkdir -p "$out"

# Download one material and unpack only its colour image
get() {
	mkdir "$work/$1"
	curl -fsSL -o "$work/$1.zip" "https://ambientcg.com/get?file=$1_1K-JPG.zip"
	unzip -q "$work/$1.zip" "$1_1K-JPG_Color.jpg" -d "$work/$1"
}

get Fabric028
get OfficeCeiling001
get Concrete036

# Carpet: Fabric028, coloured mustard (multiplied by a yellow-brown, then brightened)
convert "$work/Fabric028/Fabric028_1K-JPG_Color.jpg" \( +clone -fill "#9a7a3a" -colorize 100 \) \
	-compose multiply -composite -modulate 160,100,100 -quality 92 "$out/carpet.jpg"

# Ceiling tiles: OfficeCeiling001, 6 x 6 tiles with the grout lines on the image's edges; grey, stored as colour
convert "$work/OfficeCeiling001/OfficeCeiling001_1K-JPG_Color.jpg" -type TrueColor -quality 92 "$out/ceiling_tiles.jpg"

# Concrete: Concrete036, unchanged
convert "$work/Concrete036/Concrete036_1K-JPG_Color.jpg" -quality 92 "$out/concrete.jpg"

ls -l "$out"
