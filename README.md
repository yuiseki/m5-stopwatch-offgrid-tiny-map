# m5-stopwatch-offgrid-tiny-map

> The whole planet offline, on a round screen, under your finger.

![The map on the StopWatch: zooming into Tokyo, dragging, zooming out](docs/images/demo.gif)

Every picture here was drawn by the StopWatch and read back over USB. In the animation the red dot
stands for the finger, and it was put together one frame at a time: it does not show the real speed.

| | | |
|---|---|---|
| ![World](docs/images/world.png) | ![Japan](docs/images/japan.png) | ![Tokyo, zoom 14](docs/images/tokyo.png) |
| ![Tokyo Station, zoom 16](docs/images/station.png) | ![Tokyo in Japanese](docs/images/tokyo-ja.png) | ![Start screen](docs/images/splash.png) |

An offline vector map for the [M5Stack StopWatch](https://docs.m5stack.com/en/core/StopWatch)
(ESP32-S3R8, 1.75" round AMOLED, touch). It draws plain PMTiles vector tiles on the device: no
network, no tile server, no pre-rendered images. It is the sibling of
[m5-cardputer-offgrid-tiny-map](https://github.com/yuiseki/m5-cardputer-offgrid-tiny-map) and
shares its tile reader and renderer.

**Status: in preparation.** It runs on a StopWatch from a small archive in the StopWatch's own
flash. The microSD card needs a StopWatch Base (BS or BSCN), which is not on sale yet: that path is
written and tested against a model, and has never met a real Base.

## Controls

| | |
|---|---|
| Drag, flick | Move the map |
| Double tap | Zoom in there |
| Blue button, yellow button | Zoom in, zoom out |
| Tap | Show or hide the position and the attribution |

The touch panel reports one finger, so there is no pinch. The screen dims after one minute and
goes dark after three; a touch wakes it.

The power button belongs to the power chip: one click restarts, a double click switches off. **Held
down, it enters download mode, and the screen stays dark** until it is clicked once. After a restart
the title and the attribution show in about one second, and the whole map in under four.

## Build and try it without a Base

    git clone https://github.com/yuiseki/m5-stopwatch-offgrid-tiny-map
    cd m5-stopwatch-offgrid-tiny-map
    curl -o tokyo.pmtiles https://z.yuiseki.net/static/m5-stopwatch/tokyo-z0-14/map.pmtiles
    ~/.platformio/penv/bin/pio run -t upload --upload-port PORT
    tools/flash-map.sh write PORT tokyo.pmtiles

That map (11 MB) is central Tokyo to zoom 14, with the wide zooms around it. **This replaces
whatever is on the StopWatch**, so back up the flash first if you want it again.

For another city, cut your own from a planet archive. The `map` partition holds 12.9 MiB:

    tools/flash-map.sh cut planet.pmtiles WEST,SOUTH,EAST,NORTH city.pmtiles

## With a Base

Put a map on a FAT32 card as `map.pmtiles`. The world to zoom 8 is ready to download:
[map.pmtiles](https://z.yuiseki.net/static/m5-stopwatch/planet-z0-8/map.pmtiles) (681 MB). For
every street on Earth, split a planet with `tools/split-pmtiles.sh` into `map.pmtiles.000`, `.001`
and so on. The card is found when the Base is put on, and is used instead of the flash. See
[docs/base.md](docs/base.md) for the wiring, and for **which StopWatch must not be joined to a
battery Base**.

## Tests

    tools/run-tests.sh            # g++ and zlib only; SAN=1 adds the sanitizers
    tools/preview.sh planet.pmtiles 35.681 139.767 14 out.ppm      # the round screen as a picture

## How it works

* Core 1 reads the finger and puts frames together from 256 px tiles in PSRAM. Core 0 draws the
  tiles, nearest to the centre first. A tile that is not ready is replaced by an enlarged
  ancestor or by the four below, so the map never waits for the card.
* Past the archive's last zoom the tile is drawn anew from the same vectors, so it stays sharp.
* The microSD slot is off until a small chip on the Base is told to switch it on, over one wire.

Serial commands, one per line: `stat`, `center LAT LON`, `zoom N`, `lang ja`, `drag X0 Y0 X1 Y1 MS`,
`dtap X Y`, `pan DX DY`, `splash`, `waiting`,
`shot`, `panel`, `reboot`. A build with `-DBOOT_LOG` keeps a record of the last 24 starts;
`bootlog` prints it. Opening the USB port of a board that has just started resets it, so a start
cannot be watched from outside. `tools/shots.py` takes the pictures.

## Licence

Apache License 2.0. Map data © OpenMapTiles, © OpenStreetMap contributors (ODbL). See [NOTICE](NOTICE).
