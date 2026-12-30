#!/usr/bin/env bash
# Tests that need neither the board nor PlatformIO: g++ and zlib.
#
#   tools/run-tests.sh                 everything
#   tools/run-tests.sh gesture geo     only these
#   SAN=1 tools/run-tests.sh           with AddressSanitizer and UBSan
#
# The modules are built with no Arduino headers on the path, so the build itself proves
# that they do not need any. main.cpp, the panel, touch and the Base need the hardware.
set -eu
cd "$(dirname "$0")/.."
flags="-std=c++17 -Wall -Wextra -Werror -O1 -g"
if [ "${SAN:-0}" = 1 ]; then
  flags="$flags -fsanitize=address,undefined,float-cast-overflow -fno-sanitize-recover=all"
fi
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
core="src/b64.cpp src/geo.cpp src/inflate.cpp src/pmtiles.cpp src/place_lang.cpp src/vtile.cpp src/vtrender.cpp src/chunk_map.cpp src/base_link.cpp src/gesture.cpp src/round_map.cpp src/tile_builder.cpp"
for c in $core; do ( g++ $flags -c "$c" -o "$out/$(basename "$c" .cpp).o" ) & done
wait
for c in $core; do [ -f "$out/$(basename "$c" .cpp).o" ] || { echo "FAILED: $c does not compile"; exit 1; }; done
ar rcs "$out/core.a" "$out"/*.o
if [ "$#" -gt 0 ]; then names="$*"; else names=$(ls test/test_*.cpp | sed 's|.*/test_||; s|\.cpp$||'); fi
for n in $names; do
  while [ "$(jobs -rp | wc -l)" -ge "${JOBS:-6}" ]; do sleep 0.05; done
  ( rc=0; { g++ $flags -o "$out/$n" "test/test_$n.cpp" "$out/core.a" -lz && "$out/$n"; } > "$out/$n.log" 2>&1 || rc=$?; echo $rc > "$out/$n.rc" ) &
done
wait
failed=""
for n in $names; do echo "== $n"; tail -n 40 "$out/$n.log"; [ "$(cat "$out/$n.rc")" = 0 ] || failed="$failed $n"; done
echo
if [ -z "$failed" ]; then echo "ALL PASS"; else echo "FAILED:$failed"; exit 1; fi
