# StopWatch Base: what the map needs to know

Written on 2026-12-31, before the Bases were on sale. Nothing here has been tried on a real Base.

Sources: **[F]** [M5StopWatch-BSCN-Base-Internal-FW](https://github.com/m5stack/M5StopWatch-BSCN-Base-Internal-FW)
(firmware 0x01, commit 6cad918), **[D]** the [StopWatch documentation](https://docs.m5stack.com/en/core/StopWatch),
**[B]** the diagram printed on the boxes of the BS and BSCN Bases.

## Check the StopWatch first

Both Bases connect a 600 mAh battery to the `BAT` pin of the rear connector, through a fuse [B].
There are two versions of the StopWatch [D]:

| Version | Sticker | What the pin is |
|---|---|---|
| v1.0 | `BAT` (misprint) or `5V IN` | **5 V input. Never connect a battery** |
| v1.0.1 (from 2026-08-27) | `*BAT` | Battery |

How a Base behaves on a v1.0 is not documented. Do not join them until M5Stack says it is safe.

## Wiring

| Signal | Pin | Source |
|---|---|---|
| Supply of the Base | `3V3_L2`, switched by M5PM1 (I2C 0x6E), register 0x06, bit 1 | [B], [D] |
| PY32 control link, one wire | G0, which is also the BOOT pin | [B] |
| microSD SCK, MOSI, MISO, CS | G3, G4, G5, G6 | [B] |
| microSD power, card detect | PY32 PB0 (command 04), PB2 (command 07) | [F], [B] |
| BSCN only: NFC on the same SPI bus | CS G9, IRQ G8 | [B] |
| BSCN only: camera on USB | G20, G19 | [B] |

The BS and BSCN Bases wire the microSD slot the same way. The BSCN's NFC chip shares the bus, so
G9 is held high. Its box gives PB5 as the NFC supply, while [F] calls PB5 the LoRa supply: the
firmware is probably common to several Bases. We leave that output alone.

## Bringing up the card

1. Switch `3V3_L2` on.
2. Ask for the version: `A5 FF 00 FF` gives `5A FF 01 00`. No reply: there is no Base.
3. Slot power on: `A5 04 01 05`. It is off at every power-up.
4. Read the outputs back (`08`) and look for bit 3, then ask for a card (`07`).
5. Start SPI, and mount.

The chip keeps half a request for ever and joins it to the next one, so a retry first sends
zeros to complete it. `src/base_link.cpp` does this, and `test/test_base_link.cpp` checks it
against a model of the chip's firmware.

## To find out on the first real Base

* Does the BS Base run the same firmware as the BSCN? Only the BSCN's is published.
* Does the PY32 answer on G0 at 115200 through the pull-ups that are there?
* How long after power-on can the card be mounted? The code waits 50 ms.
* Does the card run at 20 MHz, or faster, through the connector?
* Does holding G0 for the link ever put the StopWatch into download mode at a reset?
