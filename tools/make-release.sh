#!/usr/bin/env bash
# Builds the files to hand out, into firmware/:
#
#   tools/make-release.sh MAP.pmtiles
#
#   StopWatchMaps-VERSION-full.bin   everything with the map, for a new StopWatch: write at 0x0
#   StopWatchMaps-VERSION-app.bin    the program alone, for an update: write at 0x10000
set -euo pipefail
map="$(realpath "${1:?usage: tools/make-release.sh MAP.pmtiles}")"
cd "$(dirname "$0")/.."
version=$(sed -n 's/^#define APP_VER_STR "\(.*\)"/\1/p' src/main.cpp)
[ -n "$version" ] || { echo "no version in src/main.cpp" >&2; exit 1; }
"${PIO:-$HOME/.platformio/penv/bin/pio}" run
mkdir -p firmware
python3 - "$version" "$map" <<'PY'
import glob, os, sys
version, map_path = sys.argv[1:]
b = ".pio/build/stopwatch/"
part = {}
for l in open("partitions.csv"):
    if l.strip() and l[0] != "#":
        name, _, _, off, size = [f.strip() for f in l.split(",")]
        part[name] = int(off, 0), int(size, 0)
packages = os.environ.get("PLATFORMIO_PACKAGES_DIR", os.path.expanduser("~/.platformio/packages"))
boot_app0 = glob.glob(packages + "/framework-arduinoespressif32*/tools/partitions/boot_app0.bin")[0]
read = lambda p: open(p, "rb").read()
app, tiles = read(b + "firmware.bin"), read(map_path)
if tiles[:7] != b"PMTiles": sys.exit(map_path + " is not a PMTiles archive")
if len(app) > part["app0"][1] or len(tiles) > part["map"][1]: sys.exit("does not fit its partition")
image = bytearray()
for off, data in [(0, read(b + "bootloader.bin")), (0x8000, read(b + "partitions.bin")),
                  (part["otadata"][0], read(boot_app0)), (part["app0"][0], app), (part["map"][0], tiles)]:
    if len(image) > off: sys.exit("the parts overlap at 0x%x" % off)
    image += b"\xff" * (off - len(image)) + data
for home in (b"/home/", b"/Users/"):
    if home in app: sys.exit("the program contains a path of this computer")
open(f"firmware/StopWatchMaps-{version}-full.bin", "wb").write(image)
open(f"firmware/StopWatchMaps-{version}-app.bin", "wb").write(app)
PY
( cd firmware && sha256sum StopWatchMaps-"$version"-*.bin | tee SHA256SUMS && ls -l StopWatchMaps-"$version"-*.bin )
