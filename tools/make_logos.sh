#!/bin/sh
# Fill assets/logos/ with the logos worth bundling over Orem, Utah, plus our
# own emblems. Run it from Git Bash, then rebuild and flash over USB.
#
#   tools/make_logos.sh         the "keep" lines of tools/logos/logos.tsv
#   tools/make_logos.sh --all   every logo, to go back to the full set
#
# The full-quality originals stay in backup/logos-full/ (not in git); without
# that folder they are downloaded again. They are stored in flash with a
# 128-color palette: no visible difference and about a third of the size.
set -e
cd "$(dirname "$0")/.."
full=backup/logos-full
list=tools/logos/logos.tsv

if [ ! -e "$full/AAL.png" ]; then
    tmp=$(mktemp -d)
    git clone -q --depth 1 https://github.com/theqkash/esp32flight-logos "$tmp/r"
    mkdir -p "$full"
    cp "$tmp/r/logos/"*.png "$full/"
    rm -rf "$tmp"
fi

if [ "$1" = "--all" ]; then
    codes=$(tr -d '\r' < "$list" | awk -F'\t' '!/^#/ { print $1 }')
else
    codes=$(tr -d '\r' < "$list" | awk -F'\t' '!/^#/ && $2 == "keep" { print $1 }')
fi

stage=$(mktemp -d)
for c in $codes; do
    echo "$full/$c.png"
done | xargs cp -t "$stage"
# own emblems: _US = US military, _PV = private and everything without a logo.
# Any picture will do, it is scaled to the size of the logos.
cp tools/logos/custom/_*.png "$stage/"
(cd "$stage" && magick mogrify -background none -resize 90x90 -gravity center -extent 90x90 \
    -strip -colors 128 -define png:compression-level=9 -define png:format=png8 "*.png")

mkdir -p assets/logos
rm -f assets/logos/*.png
cp "$stage/"*.png assets/logos/
rm -rf "$stage"

# Every logo that exists, bundled or not: the firmware downloads the missing
# ones. Sorted bytewise, logos.c does a binary search in it.
tr -d '\r' < "$list" | awk -F'\t' '!/^#/ { print $1 }' | LC_ALL=C sort > assets/logos/index.txt

echo "Bundled: $(ls assets/logos/*.png | wc -l) logos, $(cat assets/logos/*.png | wc -c | awk '{ print int($1 / 1024) }') KB"
