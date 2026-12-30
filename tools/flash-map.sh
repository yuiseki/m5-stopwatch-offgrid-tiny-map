#!/usr/bin/env bash
# Puts a small regional map into the StopWatch's flash, for use without a card.
#
#   tools/flash-map.sh cut PLANET.pmtiles WEST,SOUTH,EAST,NORTH OUT.pmtiles
#   tools/flash-map.sh write PORT MAP.pmtiles
#
# `cut` needs the pmtiles command (https://github.com/protomaps/go-pmtiles). The archive must
# fit the `map` partition: 13,565,952 bytes, about 30 square kilometres of central Tokyo to
# zoom 14. Outside the area the map shows what the wider zooms know.
set -euo pipefail
cd "$(dirname "$0")/.."
line=$(grep '^map,' partitions.csv)
OFFSET=$(echo "$line" | cut -d, -f4 | tr -d ' '); MAX=$(( $(echo "$line" | cut -d, -f5 | tr -d ' ') ))
fits() {
  [ "$(head -c 7 "$1")" = PMTiles ] || { echo "$1 is not a PMTiles archive" >&2; exit 1; }
  local n; n=$(stat -c %s "$1")
  [ "$n" -le "$MAX" ] || { echo "$1 has $n bytes, the partition only $MAX: choose a smaller area" >&2; exit 1; }
  echo "$1: $n of $MAX bytes"
}
case "${1:-}" in
  cut)   pmtiles extract "$2" "$4" --bbox="$3" --maxzoom=14; fits "$4" ;;
  write) fits "$3"; "${ESPTOOL:-$HOME/.platformio/penv/bin/esptool}" --chip esp32s3 --port "$2" write-flash "$OFFSET" "$3" ;;
  *)     sed -n '2,10p' "$0"; exit 2 ;;
esac
