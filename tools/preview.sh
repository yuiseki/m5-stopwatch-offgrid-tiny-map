#!/usr/bin/env bash
# The round screen as a picture, without the board: tools/preview.sh MAP.pmtiles LAT LON ZOOM OUT.ppm [LANG]
set -eu
here="$(cd "$(dirname "$0")/.." && pwd)"
bin="$here/.pio/preview"; mkdir -p "$here/.pio"
( cd "$here/src" && g++ -std=c++17 -O2 -o "$bin" ../tools/preview.cpp geo.cpp inflate.cpp pmtiles.cpp place_lang.cpp vtile.cpp vtrender.cpp round_map.cpp tile_builder.cpp )
exec "$bin" "$@"
