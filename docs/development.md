# Development

Working on the firmware without a board, what has been tested, and where things are. [Back to the README](../README.md).

## Development without hardware

Everything that isn't hardware glue lives in `lib/tcgd_core` as plain C++ and
is unit-tested on the host:

```sh
pio test -e native                              # Unity tests: protocol, sync, app, local game, layout, input, rendering
python3 -m unittest tools/test_tools.py -v      # lifesim vs the mock server, end to end (builds lifesim)
python3 -m unittest tools/test_flash.py -v      # scripts/flash.sh in --dry-run
```

### The simulator (`lifesim`)

`tools/build_sim.sh` builds `.pio/sim/lifesim` from the **same**
`lib/tcgd_core` the firmware runs — App state machine, sync engine, layout,
renderer — with a POSIX-socket transport (plain `http://` only), a JSON state
file instead of NVS, and scripted gestures and knob turns instead of the
panel. It runs the network channels on threads of their own, like the firmware,
and records voice prints from a pretend microphone: a tone, silence, a fault, or a
WAV file.

```sh
tools/build_sim.sh
mkdir -p out
.pio/sim/lifesim --server http://127.0.0.1:18080 --script \
  "wait APPROVED 120; wait GAMES; new-game 4 40 Commander; wait STARTED; turn 2 -3; wait WRITE; render out/game.png; ascii"
.pio/sim/lifesim --server … --stdin             # one command per line, "DONE <cmd>" after each
.pio/sim/lifesim --layouts out/layouts --ascii  # the game screen for 1..12 seats
python3 tools/contact_sheet.py out/layouts docs/layouts.png
python3 tools/screens_sheet.py docs/screens.png   # the README's overview picture
```

It prints the user code and verification URL as `PAIR code=… url=…` (approve
it in TCGLense, or with the mock's `/mock/approve`), keeps the token, the
screen and LED settings and the local game in `.lifesim.json` (mode 0600), and prints one stable line per event
(the simulator and the code call a local game "offline"):

```
PAIR code=ABCD-EFGH url=http://localhost:5173/life-devices/pair?code=ABCD-EFGH expires_in=600 interval=5
APPROVED device_id=1 name="Kitchen table"
GAMES n=1 ids=42
STARTED game=43 seats=4
WRITE game=43 player=105 delta=-3 change_id=9f2c41d07a3be815-1 http=200 result=applied duplicate=false
GAME id=43 version=3f9a1c0b7d2e4a61 status=active lives=40,40,37,40 src=write
GAME id=43 version=… status=active lives=33,40,37,40 src=poll
FINISHED game=43 results=loss,loss,loss,win
VOICE_PROPOSALS n=1 printers=1
VOICE_PRINT id=Xk2… copies=2 result=queued
OFFLINE_START seats=4 life=40
OFFLINE_SAVED lives=40,40,37,40
```

`lifesim --help` lists the commands (`tap`, `long`, `back`, `knob N`,
`seat I`, `turn I N`, `select ID|new`, `new-game P L F`, `rematch`,
`wifi up|down|portal`, `battery MV|off`, `offline-new P L`, `offline-resume`,
`offline-replace`, `offline-keep`, `mic FILE|tone|silence|dead|broken`, `voice MS`,
`voice-button left|right`, `voice-printer`, `voice-message`, `expect-life`, `expect-screen`, `render`, `ascii`, …). `--wifi
down` or `--wifi portal` starts it without ever having been online:

```sh
mkdir -p out
.pio/sim/lifesim --server http://127.0.0.1:1 --wifi portal --state-file "$(mktemp -d)/state.json" --script \
  "offline-new 4 40; turn 2 -3; wait OFFLINE_SAVED; wait OFFLINE_SAVED; render out/offline.png"
```

The new state file means no game is saved yet. With one saved, `offline-new`
stops at the replace warning; follow it with `offline-replace` to start the new
game (or `offline-keep`).

A voice print from start to finish (against the mock server with `--voice`; a recording of
your own goes in with `mic FILE`, 16 kHz mono 16-bit):

```sh
python3 tools/mock_server.py --port 18080 --auto-approve 1 --voice &
.pio/sim/lifesim --server http://127.0.0.1:18080 --script \
  "wait GAMES 30; new-game 4 40 Commander; wait STARTED; sleep 500; voice 1500; wait VOICE_PROPOSALS 20; knob 1; render out/review.png; voice-button right; wait VOICE_DONE 20"
```

### Mock server

`tools/mock_server.py` (stdlib) implements the device side of the contract,
plus `/mock/*` routes standing in for the signed-in user and for trouble on
the wire: approve a code, change life or finish/delete a game "in the app",
revoke every token, inject failures on a route, or apply a write and then
drop its answer (to exercise the duplicate path). It hears every recording as the
same words and always proposes the same prints; `/mock/voice` changes them, the
printers and how long it thinks.

```sh
python3 tools/mock_server.py --port 18080 --auto-approve 3 --demo-games 1
```

To point real hardware at it, run it with `--host 0.0.0.0 --public-url
http://<your-pc-ip>:18080` and enter `http://<your-pc-ip>:18080` as the
server URL in the setup portal.

### Against a real TCGLense API

`tools/live_e2e.py` signs in as a user, and plays that user through the
normal session API while lifesim plays the device: approve the pairing, start
a game on the device, turn the knob, change life in "the app", drop Wi-Fi,
finish, rematch, delete, open a game started in the app, unpair — checking
the server's own view of the game after every step.

```sh
# in the tcglense checkout (SQLite, the seeded e2e account):
cd api && SEED_DUMMY_DATA=true ALLOW_INSECURE_DEV_SECRET=true LIFE_DEVICES_ENABLED=true \
  DATABASE_URL=sqlite:///tmp/lifedev.db?mode=rwc PORT=18080 cargo run
# here, once /api/ready answers:
python3 tools/live_e2e.py --server http://127.0.0.1:18080 --email e2e@tcglense.test --password password123
```

## What has been tested

> [!WARNING]
> **Little of this has been confirmed on real hardware.** On the Guition board
> v0.2.1 starts, on USB-C and on battery, without the restart loop earlier
> versions had; nothing else has been recorded as checked, and nobody has
> tried the Waveshare board. It compiles for both boards, its logic is covered by host-side unit tests, and the protocol has
> been run end to end by a host build of the same core against a mock server
> and a real TCGLense API (see the table below).
> The rest of what touches the hardware — the display init, colours,
> orientation, touch axes, knob direction, backlight, LEDs, battery indicator, microphone —
> is unverified. Work through the
> [first power-on checklist](power-on-checklist.md) before trusting it, and
> expect to adjust `src/board_pins.h`.

Exactly what ran, on 2026-12-30 (Linux host, PlatformIO 6.2.0; the live API run is from 2026-12-21):

| What | How | Result |
|---|---|---|
| Host unit tests | `pio test -e native` — 10 Unity suites over `lib/tcgd_core`: protocol + URLs + backoff, the per-seat sync engine, the App state machine (every status the contract names, both channels, no Wi-Fi, pairing, settings from the setup screen), the local game (every way in, saving, menu and replace-warning taps, Wi-Fi and pairing changes under it), layout/hit-test for 1..12 seats + knob + gestures + renderer + seat colours, vibration + LED ring logic (including the flash-rate limit, a local game's ring and what stays dark before the first Wi-Fi), backlight levels, dimming and screen off, the screen and LED settings (also next to a saved local game) and their layout, battery level + where its indicator is drawn (also over a local game), the version on every screen but the counters, when the setup hotspot opens and closes and which requests it answers, when the processor, modem and radio save power, voice prints (cleaning up the recording, the whole flow through the App with every way out of it, what is and isn't sent again, the screens with the longest texts, the microphone clear of everything for 1..12 seats) | **209/209 pass** |
| Firmware compiles | `pio run -e jc3636k718c -e ws-knob-18` on `platformio/espressif32@8.0.0` (arduino-esp32 3.3.12), GFX Library for Arduino 1.7.0, WiFiManager 2.0.17, ArduinoJson 7.2.1 | **both build**, no warnings in this repo's code. `jc3636k718c`: RAM 53,040 B (16.2 % of 320 KB), flash 1,556,750 B (23.8 % of the 6.25 MB app slot); with `-DTCGD_VOICE=0` RAM 53,016 B, flash 1,538,114 B; `ws-knob-18`: RAM 52,656 B, flash 1,525,954 B. RAM is the static part: see [Hardware](hardware.md#guition-jc3636k718c) for what a voice print takes. `-t merged` writes a 1.65 MB full image |
| Simulator vs mock server | `python3 -m unittest tools/test_tools.py` — 24 scenarios: pairing (incl. rate-limited and expired codes), start + coalesced write, long poll of an app-side change, a lost response retried byte for byte and answered `duplicate`, 503 backoff, finish (both the poll-first and the `409` path), delete, revoke → re-pair, token reuse + picking a listed game, screen and LED settings kept across unpairing and a restart, replay after a Wi-Fi drop composing with an app-side change, a local game before any Wi-Fi and across restarts, settings before any Wi-Fi, brightness and a local game kept together, rendering, a voice print (with a life change just before, a lost answer, one the server itself is unsure of, errors, cancelling, a server that doesn't offer it) | **24/24 pass** |
| Simulator vs the real TCGLense API | `tools/live_e2e.py` against the API built from `PNRxA/tcglense` branch `feat/life-counter-device` at commit `86c2eed` (SQLite, `SEED_DUMMY_DATA=true`, `LIFE_DEVICES_ENABLED=true`, port 18080), signed in as the seeded account | **13/13 steps pass**: pair (code + QR URL, preview, approve, token), the app shows the device online, start a 4-seat Commander game, a −3 turn lands as one `adjust` event, a lost answer is resent with the same `change_id` and answered `duplicate: true` (applied once), an app-side change reaches the device through the long poll in ~0.04 s, device and app deltas compose after a spell without Wi-Fi, a finish seen by the poll drops the buffered change, a write meeting a finished game gets `409 game_finished` → dropped → re-read → results, rematch, delete → back to the list, a game started in the app is listed and opened, unpair → `401` → token wiped → new code |
| Flash script | `python3 -m unittest tools/test_flash.py` — `scripts/flash.sh --dry-run` paths, checksums, port detection, image-kind checks, constants vs the real build's `flash_args.json` | **14/14 pass** (never run against a device) |
| CI | `.github/workflows/build.yml` runs all of the above except the live API run | see the Actions tab |

What none of that covers: **anything on the device.** Apart from
v0.2.1's start-up on the Guition board, the display, touch, knob, backlight,
LED, vibration, battery ADC, microphone, Wi-Fi portal, NVS and HTTPS code in `src/` has only been
compiled. The simulator speaks plain `http://`; the TLS path (CA bundle,
`WiFiClientSecure`) has never made a handshake. The simulator drives the App
with synthetic gestures, not a touch panel, and records a synthetic microphone.
Voice prints have only met the mock server, never the real API, real speech or a printer.

## Repository layout

```
src/                 Arduino glue: board_pins.h (THE pin map), display (ST77916 QSPI),
                     touch (CST816), knob (esp_timer sampling), HTTPS transport,
                     NVS storage, WiFiManager portal, haptics (DRV2605L), leds
                     (WS2812 ring), battery_adc (battery voltage), power (CPU clock, modem
                     sleep), mic (PDM microphone), main (tasks + UI loop)
lib/tcgd_core/       pure C++ (no Arduino): protocol, game_sync (coalescing,
                     change_id, retries), app (state machine),
                     offline_game (the one local game kept on the counter), layout
                     (1..12 seats + hit-test), input (knob, gestures), feedback
                     (what the motor and LEDs do), battery (voltage -> level
                     or external power), canvas + screens (the renderer),
                     portal_policy + portal_guard (when the setup hotspot opens
                     and closes, which requests it answers), power_policy (CPU
                     clock, modem sleep, radio rest), voice (the voice print's
                     state machine), voice_audio (cleans up the recording), backoff, url, font
lib/qrcodegen/       Project Nayuki's QR Code generator (C), vendored, MIT
test/                Unity suites for lib/tcgd_core (pio test -e native)
tools/               sim/ (lifesim), build_sim.sh, mock_server.py, simdriver.py,
                     test_tools.py, live_e2e.py, test_flash.py, contact_sheet.py,
                     screens_sheet.py
scripts/             flash.sh, package_release.py, gen_crt_bundle.py, gen_font.py,
                     pio_version.py + pio_merged.py (PlatformIO hooks)
data/cert/           Mozilla CA list (from certifi 2026.11.20) + generated bundle
docs/                usage, protocol, building, hardware, power-on-checklist and
                     development (.md); releases/ (release notes)
docs/screens.png     the main screens, rendered by lifesim
docs/layouts.png     the game screen for 1..12 seats, rendered by lifesim
```

## Licence and third-party code

MIT — see [LICENSE](../LICENSE). `lib/qrcodegen` is Project Nayuki's QR Code
generator (MIT); `data/cert/cacert.pem` is Mozilla's CA list (MPL 2.0, via
certifi); the ST77916 init table in `src/st77916_init.h` is the vendor's,
transcribed from MichalZaniewicz/esphome-guition-jc3636k718c-va (MIT).
Fetched at build time, not vendored: ArduinoJson (MIT), WiFiManager (MIT),
GFX Library for Arduino (BSD).
