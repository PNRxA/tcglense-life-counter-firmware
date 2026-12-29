# Build and flash

Building the firmware, flashing it, and cutting a release. [Back to the README](../README.md).

## Toolchain

PlatformIO with the **official** `platformio/espressif32@8.0.0` platform,
which ships **arduino-esp32 3.3.12** (ESP-IDF 5.5). Arduino 3.x is
**required**: the display driver (`GFX Library for Arduino` 1.7.0 —
`Arduino_ESP32QSPI` + `Arduino_ST77916`) includes `esp32-hal-periman.h`,
which only exists in arduino-esp32 ≥ 3, so the 2.0.x cores of platforms
6.x/7.x cannot build it. The community **pioarduino** platform is *not*
needed: since late 2026 the official platform ships the 3.x core. Every
platform and library version is pinned in `platformio.ini`.

A cold build downloads several GB of toolchains (platform 8.0.0 also installs
the RISC-V toolchain it doesn't use) — allow a few minutes the first time.

## Building from source

```sh
pip install platformio==6.2.0
pio run -e jc3636k718c                    # build for the Guition board
pio run -e jc3636k718c -t upload          # flash over USB-C (or: scripts/flash.sh --build)
pio run -e jc3636k718c -t merged          # also write .pio/build/jc3636k718c/firmware-merged.bin (flash at 0x0)
pio device monitor                        # serial log, 115200 baud (USB CDC)
pio run -e ws-knob-18                     # the Waveshare near-twin
```

The serial log (info level) shows every App event (`PAIR`, `APPROVED`,
`GAMES`, `GAME`, `WRITE`, `DROPPED`, …), gestures, heap/PSRAM figures and
every HTTP failure — keep it open the first time.

The firmware version (reported to the server and in the User-Agent) is
`0.1.0` from `platformio.ini`; `TCGD_FIRMWARE_VERSION=1.2.3 pio run …`
overrides it (`scripts/pio_version.py`).

## Flashing a release

Each [GitHub release](https://github.com/PNRxA/tcglense-life-counter-firmware/releases)
carries, per board (`jc3636k718c`, `ws-knob-18`):

| File | What it is | Flash at |
|---|---|---|
| `tcglense-life-counter-<v>-<board>-full.bin` | bootloader + partition table + `boot_app0` + app: **use this one** | `0x0` |
| `tcglense-life-counter-<v>-<board>-app.bin` | the app alone, to update a device already running this firmware | `0x10000` |
| `…-bootloader.bin`, `…-partitions.bin`, `…-boot_app0.bin` | the parts, for flashing by hand | `0x0`, `0x8000`, `0xe000` |
| `SHA256SUMS` | checksums of all of the above | |

All images are for `--chip esp32s3 --flash_mode dio --flash_freq 80m --flash_size 16MB`.

```sh
scripts/flash.sh                               # latest release, Guition board, full image
scripts/flash.sh --board ws-knob-18            # the Waveshare image
scripts/flash.sh --version v0.2.0 --app-only   # update, keeping Wi-Fi and pairing
scripts/flash.sh --file ~/Downloads/tcglense-life-counter-0.2.0-jc3636k718c-full.bin
scripts/flash.sh --build                       # build from source and upload with PlatformIO
scripts/flash.sh --dry-run …                   # print the esptool command, flash nothing
```

It verifies the image against `SHA256SUMS`, finds the serial port when exactly
one is plugged in (`/dev/ttyACM*`, `/dev/cu.usbmodem*` for the S3's native
USB), and asks before writing (`--yes` skips the question). Downloads use the
GitHub CLI (`gh auth login`) when it is installed — required if the repository is
private — and fall back to plain `curl`.
`scripts/flash.sh` has only been exercised with `--dry-run`.

**What a flash keeps.** Wi-Fi, the server URL and the token live in the `nvs`
partition (`0x9000`–`0xDFFF`, `default_16MB.csv`). The **full image**
overwrites it (the device starts its setup hotspot again); `--app-only`,
`--build` and `pio run -t upload` keep it; `--erase` wipes everything.

## Cutting a release

To cut a release: put its notes in `docs/releases/v1.2.3.md` on `main`, then
run the **release** workflow on `main` (Actions → release → Run workflow) with
the tag `v1.2.3` and *publish* ticked. `.github/workflows/release.yml` runs the
host tests, builds both boards with the version from the tag, and only then
creates the tag and the release with the files above. Publishing a release by
hand works too: the workflow then builds it and attaches the files.

## Refreshing the CA bundle

To refresh the CA bundle: replace `data/cert/cacert.pem` with a current
Mozilla bundle and run `python3 scripts/gen_crt_bundle.py`. CI fails if the
two drift apart.
