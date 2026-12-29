# TCGLense life counter firmware (Guition JC3636K718C knob display)

Firmware that turns a **Guition JC3636K718C** — an ESP32-S3 with a 1.8" round
360 × 360 touch screen inside a rotary knob — into a physical life counter for
[TCGLense](https://github.com/PNRxA/tcglense), the self-hostable trading-card
app. It pairs with your TCGLense account using a code it shows on screen,
lists your tracked games (or starts one), shows every seat's life total and
changes them with the knob. Every change lands in the same life-counter
history the TCGLense app writes, so undo, play stats, deck records and league
standings see no difference — and changes made in the app show up on the
device within a moment. Without Wi-Fi or an account it still keeps score, as a
[local game](#how-it-works) that stays on the counter.

> [!WARNING]
> **Little of this has been confirmed on real hardware.** On the Guition board
> v0.2.1 starts, on USB-C and on battery, without the restart loop earlier
> versions had; nothing else below has been recorded as checked, and nobody has
> tried the Waveshare board. It compiles for both boards, its logic is covered by host-side unit tests, and the protocol has
> been run end to end by a host build of the same core against a mock server
> and a real TCGLense API (see [What has been tested](#what-has-been-tested)).
> The rest of what touches the hardware — the display init, colours,
> orientation, touch axes, knob direction, backlight, LEDs, battery indicator —
> is unverified. Work through the
> [first power-on checklist](#first-power-on-checklist) before trusting it, and
> expect to adjust `src/board_pins.h`.

## What you need

| Part | Notes |
|---|---|
| Guition **JC3636K718C** | ESP32-S3R8 (8 MB octal PSRAM), 16 MB flash, 1.8" round 360 × 360 ST77916 (QSPI), CST816 touch, a knob that turns but does not press. Sold as a "smart knob" / "1.8 inch knob display". The Waveshare **ESP32-S3-Knob-Touch-LCD-1.8** is a near-twin with **different pins**: build env `ws-knob-18` (even less verified, see below). |
| USB-C cable (data) | Power, flashing and the serial log. The board has native USB only (no UART bridge). |
| 2.4 GHz Wi-Fi | The ESP32-S3 has no 5 GHz radio. |
| A TCGLense server with `LIFE_DEVICES_ENABLED=true` | `https://tcglense.com` by default, or your own instance. The server side is the TCGLense pull request for issue #852 (branch `feat/life-counter-device`). |

The board's speaker, microphone and microSD slot are not used (the speaker
amplifier is switched off at boot).

## How it works

1. **Wi-Fi setup.** With no saved network the device opens its own hotspot
   `TCGLense-Life-XXXX` (WPA2, a random password generated on first boot) and
   shows the network name, password and instructions on screen. Join it from
   a phone: a captive portal opens (or browse to `http://192.168.4.1`). Pick
   your Wi-Fi, check the **TCGLense server URL** field, save.
2. **Pairing.** Once online the device asks the server for a pairing code and
   shows it (`ABCD-EFGH`) with a QR code of
   `{server}/life-devices/pair?code=ABCD-EFGH` and a countdown. Scan it (or
   open the life-device page in TCGLense and type the code), name the device
   and approve. The device stores its token (with the server it belongs to)
   in flash.
3. **Choose a game.** A wheel of the account's active games (name, seat
   count, totals) plus **+ New game** and **Local game**. Turn the knob to
   scroll, tap to open.
   New game: *Players* (1–12), *Life* (1–9999; steps of 1 up to 10, then 5),
   *Format* (none / Commander / Standard / Brawl), then *Start*. The knob
   changes the highlighted field; tap a row to highlight it, tap **Start** to
   start (tapping elsewhere moves to the next field).
4. **Play.** Every seat's total is on screen at once, each seat in
   its own colour: a dark tint, or a brighter shade with a white outline for
   the selected seat. Seats 1–6 follow the TCGLense app's seat colours
   (orange, teal, violet, gold, blue, grey); 7–12 get their own instead of
   repeating as the app does. Tap a seat to select it, turn the knob to change its life
   (+1 / −1 per detent). With 3+ seats a centre disc repeats the selected
   seat's name and total and shows the running change (`-3`) until it is
   sent. See [the layouts](docs/layouts.png) for 1 to 12 seats.
5. **Back.** A **long press (~0.8 s) or a left-to-right swipe** goes back
   (game → list, new game → list). On the game list, the pairing screen and,
   while no Wi-Fi has been set up, the Wi-Fi setup screen a long press opens
   **Settings**: re-open the Wi-Fi/server setup portal, screen brightness
   (10–100 %), dim after (15 s to 5 min, or never), screen off (1 to 30 min, or never), LED brightness (boards with a ring;
   0–100 %, 0 is off), forget the pairing, back.
   To change a value tap it, turn the knob (brightness goes in steps of 5) and
   tap again.
6. **Local game.** Life totals without Wi-Fi, a server or an account. The
   **Local game** button is on the Wi-Fi setup, "Connecting…" and pairing
   screens, so it works before the first setup and while the counter is still
   connecting; on the game list it is the last item, also while the list
   can't be loaded. Choose *Players* and *Life*, then *Start*. It plays like any
   other game, with `LOCAL GAME` at the top. A long press or a left-to-right
   swipe leaves it and saves it. The counter keeps **one** local game: with
   one saved the button offers *Resume*, *New game* or *Back* (tap one, or turn
   the knob and tap), and starting another first warns that it deletes the saved
   one. There *Keep saved game* is highlighted; only a tap on *Delete, start new*
   while that is highlighted deletes, so by touch alone it takes two: the first
   highlights it. A tap beside the two does nothing.

The firmware version is at the bottom of every screen except the life counters
(a tracked game's or a local one's).

The outer ring is the status light: green = in sync, amber = changes waiting
to be sent or the server is being retried (`RETRYING`), red = no
Wi-Fi (`NO WI-FI`, plus an "N unsent" badge on the game screen), grey = a local
game's screens, where the connection doesn't matter.

**Screen.** The backlight runs at the brightness set in Settings, 25 % unless
changed; the screen itself previews it as you turn. It dims after 15 seconds
without input and turns off after 10 minutes, or what *Dim after* and *Screen
off* say, but not while a setting is being changed. If *Screen off* isn't
the longer one it turns off without dimming first. *Never* costs battery: with
*Screen off* at *Never* the backlight and the LED ring stay on, dimmed or not.
The first touch or detent only wakes it. The settings are saved when you finish
changing them (or leave them alone for 30 s) and outlast unpairing.

**Battery.** Every screen has a small battery with the charge left, in steps
of 5 %: at the bottom beside the version, or on the life counters (a local
game's too) in the centre disc (with 1–2 seats on a dark pill). It turns amber at 20 % and red at 10 %. On external power it is a solid
blue battery with a bolt and `USB` instead of a percentage. With no usable
reading nothing is drawn, and neither is it on the Waveshare board (see
[Hardware](#hardware)). The limits are under
[Behaviour worth knowing](#behaviour-worth-knowing).

**Feel and light.** Each detent that changes something clicks, a tap ticks
lightly, going back double-clicks and a finished game buzzes. Vibration
follows the backlight. On the game screen the LED ring stays lit in the
selected seat's colour at the brightness set in Settings, 15 % unless
changed; blinks and warnings use the same brightness.
While the backlight is dimmed all of it runs at a quarter of that (but no lower
than the 5 % setting, unless it is off), and it goes dark when the backlight turns
off. When that seat's life changes, on the counter or in the app, the whole
ring blinks: dark, **red for down or green for up**, dark, then the seat's
colour again. It holds the red or green while you keep turning, and never
flashes more than three times a second. Every other LED turns red
without Wi-Fi or amber while retrying, except during a blink. While you change the
LED brightness the ring previews it in seat 1's colour. The setting is saved when
you finish (or leave it alone for 30 s) and outlasts unpairing. At 0 the
warnings are off too; the screen still shows them. A local game's ring works the
same, without the warnings.

The setup and first "Connecting…" screens are silent and dark, as a precaution: the
radio runs off the same battery. A local game and Settings have vibration and
LEDs even then, also before the first setup: the hotspot transmits at reduced
power, and once online both run next to full-power Wi-Fi anyway. This hasn't been
tried on a battery yet. Settings show no warnings on the ring while the hotspot
is open or before the counter has been online. Build with `-DTCGD_HAPTICS=0` or
`-DTCGD_LED_RING=0` to switch either off. The Waveshare build has vibration only.

100 % is a deliberate limit, not all the LEDs can do: each LED gets one colour
channel's worth of power, so a pure colour runs at full duty and a mixed one
shares it. For 13 LEDs that is at most ~273 mA by calculation (~52 mA at the
default 15 %); all channels fully on would be about three times the 273. The
ring runs off the battery rail, whose capacity isn't documented. A lower brightness makes the battery last longer.

### Behaviour worth knowing

- **The setup hotspot transmits at reduced power** (8.5 dBm) to go easier on a
  battery, so keep the phone close. Joining your Wi-Fi and normal use run at
  full power. If the join fails the hotspot stays up for 5 minutes without
  retrying, so the settings can be corrected; then (or on *Exit* or a long
  press) the counter tries that Wi-Fi again at full power.
- **The setup page only answers on the hotspot**, never on your home network,
  and WiFiManager's firmware upload, erase and restart pages are blocked
  everywhere.
- **The battery level is an estimate** from the voltage alone, through a typical
  lithium-cell curve (`batteryPercent()` in `lib/tcgd_core/src/battery.cpp`;
  3.84 V = 50 %). The curve is flat in the middle and a cell under load reads
  low, so expect it to be 10 % or more off, more so with the LED ring bright.
  It is read every 10 s and averaged over about a minute.
- **`USB` is inferred too:** the board can't sense USB power or charging, so
  4.3 V and above, which a cell alone never reaches, counts as external power
  (until it drops below 4.25 V). Plugging in or out shows within about 12 s. A
  low cell that is charging can stay below 4.3 V: that looks like running on
  battery, with a percentage that is too high. `USB` doesn't mean
  fully charged, nor that a cell is connected.
- **Changing Wi-Fi or server later:** Settings → *Wi-Fi & server* opens the
  hotspot while the current Wi-Fi stays connected; games pause meanwhile. It
  closes when a new Wi-Fi is joined, when the form is saved with the Wi-Fi
  fields left empty (server URL only; an unusable URL is shown on the counter
  and the hotspot stays up), on *Exit* in the setup page, on a long
  press on the counter, or after 5 minutes. Saving a new Wi-Fi forgets the old
  one, even if the new one then can't be joined.
- **Leaving setup** (*Exit* or a long press) with a saved Wi-Fi that is failing
  goes back to trying it; the hotspot returns after 3 more minutes without a
  connection. With no Wi-Fi saved the hotspot always stays available, and a long
  press opens Settings instead (it stays up meanwhile); *Wi-Fi & server* or *Back*
  there returns to the setup screen.
- **A local game is never uploaded** and can't be turned into a tracked one.
  It is saved in flash when it starts, when it is left, and about 2 s after the
  last turn (every 10 s during continuous turning), so a power cut loses a few
  seconds at most. It survives restarts, forgetting the pairing and changing the
  server; only starting another one, or erasing the flash, removes it. Saved
  data that can't be read counts as no saved game.
- **While a local game is open** (its menu and form included) the rest goes
  on underneath: Wi-Fi connects, a pairing code already shown can be approved,
  and buffered changes to tracked games are sent. The game list isn't refreshed,
  no new pairing code is requested, and other players' changes to a tracked game
  show up after leaving. A saved Wi-Fi that keeps failing doesn't open the setup
  hotspot over the game; it gets its 3 minutes again afterwards. The hotspot of
  the first setup stays open, so a phone can finish it meanwhile (the counter
  doesn't respond for some seconds while it joins the chosen Wi-Fi).
- **Saving power.** What the counter cuts back while nothing happens (none of
  it has been measured yet):
  - The processor runs at 80 instead of 240 MHz from 3 s after the last touch or
    turn, except in Wi-Fi setup, while connecting (unless a local game is open)
    and for 10 s after Wi-Fi comes up.
  - After 30 s without input the Wi-Fi modem sleeps longer between beacons, so a
    change made in the app can show up to about 0.3 s later. Input ends that.
  - When the backlight goes off the panel sleeps too. Waking it takes a moment
    (about 0.15 s). `-DTCGD_PANEL_SLEEP=0` leaves it on.
  - During a local game without Wi-Fi the radio gives up after 1 minute, then
    looks again for 20 s every 2 minutes. So a Wi-Fi that comes back can be
    picked up about 2 minutes late; leaving the local game looks at once.
- **Knob turns are coalesced per seat.** Turns accumulate; ~700 ms after the
  last detent on a seat (or after 2.5 s of continuous turning, or when the
  run would pass ±1000) the run is frozen into one change with a fresh
  `change_id` and sent as a **delta** — one history row per run, like the
  app's own batched taps. The number on screen moves instantly (server total
  + everything unsent).
- **Retries never double-count.** A frozen change is resent with the
  byte-identical body (same `change_id`) after a network error, timeout, 5xx
  or 429; the server answers `duplicate: true` if the first attempt had
  landed. Turns made meanwhile accumulate separately and are never merged
  into a change already sent. At most one request per seat is in flight and
  at most ~4 writes a second in all.
- **Without Wi-Fi:** in a tracked game, turns keep accumulating (bounded per seat) and are replayed as
  deltas on reconnect, so changes made in the app meanwhile are kept, never
  overwritten. Buffers live in RAM only — a power cut loses unsent turns. A
  frozen change whose first send is more than **12 hours** old is dropped (the
  server forgets `change_id`s after 24 h) and the screen says so.
- **Two connections:** the long poll (`wait=25`, `since` = the version shown)
  has its own HTTPS connection; everything else (writes, reads, the list,
  pairing) uses a second one, so a knob turn never waits behind a poll. A poll
  answer that was overtaken by a write's answer is discarded and re-polled.
- **The game ends underneath you:** finished in the app → the device shows the
  results (knob picks *Games* or *Rematch*, tap confirms) and stops polling;
  anything still buffered is dropped (the server refuses it with
  `409 game_finished`). Deleted in the app → back to the list with "That game
  was deleted". A seat removed in the app drops its buffered changes.
- **Credential loss:** any `401` (device removed in TCGLense, password reset)
  wipes the stored token and every buffered change and shows a new pairing
  code. A `404`/`409` never does.
- **Pairing expiry is the server's call:** the device keeps polling past its
  own 10-minute countdown and only starts over on the server's `401`. After
  the countdown runs out, a tap asks for a fresh code.
- **Starting a game is not idempotent:** if the answer is lost the device does
  not resend; it returns to the list (where the new game, if it was created,
  is the newest). Only a `429` is retried.
- **Backoff:** network errors and 5xx back off exponentially with jitter
  (2 s doubling to 5 minutes, reset by any success); `429` waits
  `Retry-After`.
- **HTTPS is verified** against an embedded Mozilla CA bundle (`data/cert/`).
  There is no insecure mode. A plain `http://` server URL is accepted for a
  self-hosted instance on your LAN — the device token then travels
  unencrypted.
- **Server URL changes:** the token belongs to the server that issued it;
  another server means pairing again.

## Protocol

The device speaks the **Life-counter devices API contract** in TCGLense's
[docs/api-contracts.md](https://github.com/PNRxA/tcglense/blob/main/docs/api-contracts.md#life-counter-devices-api-contract)
(`/api/life-devices/device/…`), including its "What the firmware must do"
rules. The server feature lands with the TCGLense pull request for issue #852
and is off unless the server runs with `LIFE_DEVICES_ENABLED=true`.

| Call | Purpose |
|---|---|
| `POST /pair` | `device_secret`, `user_code`, `verification_url` (shown as a QR), `expires_in`, `interval` |
| `POST /token` | poll every `interval` s: `pending` → `approved` + `tcgd_…` token (exactly once) |
| `GET /games?limit=12` | the account's active games (the list) |
| `POST /games` | start: `{player_count, starting_life, format?}` or a rematch `{from_game_id}` |
| `GET /games/{id}?since=<version>&wait=25` | read / long-poll one game |
| `POST /games/{id}/players/{player_id}/life` | `{delta, change_id}` |

### Where the contract left a choice

The firmware takes the conservative reading wherever the contract is silent:

- **12 hours "from the first send"** is counted from the first send
  *attempt*. A change frozen without Wi-Fi and never sent has no expiry: the
  server has never seen its `change_id`, so it can't apply twice.
- A write answered **`400`/`415`** (named only among the body checks) is
  dropped like a `422` — resending the identical body can't succeed — and the
  game re-read. Any status the contract doesn't name (`403`, `3xx`, …) is
  treated like a `5xx`: kept, retried with backoff, subject to the 12 h limit.
- A **`200` whose body doesn't parse** clears the slot (it applied) and
  re-reads the game.
- Besides the ~700 ms quiet period, a run is also frozen after **2.5 s of
  continuous turning**, so a long spin shows up in the app while it happens.
- **A change that was sent but not answered** may or may not be in the totals
  the server reports meanwhile (the long poll often answers before the write
  does). So its seat stays at the last total known to be without it, plus the
  change; the other seats, the version and a finished game are taken at once.
  The change's own answer (or a re-read, if it is refused or expires) settles
  the seat. Until then an app-side change to that same seat isn't shown.
- **A write's answer overtaken by a newer read** (a poll or re-read adopted
  since the write was sent) only settles the change. The game it carries may be
  older, and versions have no order, so unless the version is the same the game
  is kept and read again. A finished game stays finished.
- **Starting a game** is retried only after a `429` (refused before it ran);
  a timeout or `5xx` is never resent — the device goes back to the list. A
  rematch answered `404` goes back to the list too.

## Build and flash

### Toolchain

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

### Building from source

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

### Flashing a release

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

To cut a release: put its notes in `docs/releases/v1.2.3.md` on `main`, then
run the **release** workflow on `main` (Actions → release → Run workflow) with
the tag `v1.2.3` and *publish* ticked. `.github/workflows/release.yml` runs the
host tests, builds both boards with the version from the tag, and only then
creates the tag and the release with the files above. Publishing a release by
hand works too: the workflow then builds it and attaches the files.

## Hardware

Nothing below was checked on a device by this project. Sources (tags used in
`src/board_pins.h`):

- **EH** — [MichalZaniewicz/esphome-guition-jc3636k718c-va](https://github.com/MichalZaniewicz/esphome-guition-jc3636k718c-va) `base/core.yaml`: a working ESPHome build whose pins and ST77916 init table come from the vendor demo `JC3636K718_knob_EN`.
- **ML** — [M0LTE/esp32-knob](https://github.com/M0LTE/esp32-knob) `docs/hardware.md`: checked against the manufacturer schematics, several items confirmed on hardware.
- **XZ** — the vendor's xiaozhi `board-jc3636k718/config.h`.
- **LM** — [kaspizzo/lamarzocco](https://github.com/kaspizzo/lamarzocco) `firmware/esp32/main/board_config.h`.
- **LJ** — [leeyj/guition-jc3636k718-knob-firmware](https://github.com/leeyj/guition-jc3636k718-knob-firmware) `knob/knob.ino`: battery sense, measured on hardware.
- **VR** — [albertzhang86/voltra-remote](https://github.com/albertzhang86/voltra-remote): an Arduino firmware (Arduino_GFX + arduino-esp32 3.3) with Guition and Waveshare ("Taiji") profiles.

### Guition JC3636K718C

| Function | GPIO | Sources | Confidence |
|---|---|---|---|
| LCD QSPI CS / SCK / D0–D3 / RST | 12 / 11 / 13,14,15,16 / 17 | EH, ML (schematic), XZ, LM, VR | high |
| Backlight | 21, active HIGH, PWM | EH, ML (low-side FET, off at reset), XZ, LM, VR | high |
| Touch CST816, I²C 0x15 | SDA 9, SCL 10, RST 8 (INT 7, unused: polled) | EH, ML, XZ, LM, VR | high for pins, medium-high for the address |
| Knob "clockwise" / "counter-clockwise" | 1 / 2, active LOW, external 10 k pull-ups | EH (logs), ML (hardware), LM, VR | high for the pins; **the sense is disputed** (the vendor's `knob.c` swaps them) |
| Speaker amp enable | 46, driven LOW (off) | ML (schematic) | medium |
| LED ring, WS2812 (GRB), on the battery rail | 0 (also the BOOT strap, read at reset only) | EH, ML (schematic), LM | high for pin and type; medium for the count (ML's schematic shows 12, EH and LM drive 13, so 13 are sent) |
| Vibration, DRV2605L at I²C 0x5A + LRA motor | the touch bus (9 / 10); no enable pin | ML (hardware + schematic), LM | high for the chip, medium-high for the motor type |
| Battery voltage, through a 10 k/10 k divider (×2) | 6 (ADC1, usable with Wi-Fi on) | EH, ML (pin), LJ (pin, divider; measured ~4.44 V with USB in, ~4.08 V on battery) | high for the pin, medium-high for the divider |
| Unused: I²S DAC 3/45/42, PDM mic 4/5, microSD | | EH, ML | — |

- **Knob:** not a quadrature encoder and no push switch. Each detent pulls one
  of two lines LOW for one pulse (~50–80 ms; a few ms when spun fast), the
  line saying the direction. VR saw microsecond glitches on the *other* line
  when a detent releases, so the firmware samples both lines every 500 µs and
  counts a pulse only after it has been stable for 1 ms, on press and release
  (`KnobDecoder` in `lib/tcgd_core/src/input.h`). `KNOB_INVERT` flips the
  sense.
- **Battery:** no USB-present or charger-status pin, only the voltage. With USB in
  GPIO6 sees the charger's output, not the cell.
- **Display:** ST77916, RGB565, panel inverted (INVON in the table), colour
  order RGB, rotation 0, no offsets (ML hardware-confirmed; the vendor's
  xiaozhi config mirrors X/Y instead). The firmware sends the **vendor init
  table** (`src/st77916_init.h`, transcribed from EH), never Arduino_GFX's
  built-in ST77916 table (a different panel's). QSPI at 40 MHz (vendor 50,
  EH 80) to be safe.
- **Memory:** 16 MB QIO flash, 8 MB octal PSRAM (`memory_type = qio_opi`).
  The 253 KB frame buffer lives in PSRAM; the whole frame is rendered by the
  pure core and pushed on every visible change.

### Waveshare ESP32-S3-Knob-Touch-LCD-1.8 (`ws-knob-18`)

Waveshare's wiki prints no GPIO numbers; these come from VR's "Taiji" profile
and IngoDuesentrieb's *esp32-s3-knob-hardware-explorer* — **medium
confidence at best**: LCD CS 14, SCK 13, D0–D3 15–18, RST 21, backlight 47;
touch SDA 11, SCL 12, RST 10; knob 8 (clockwise) / 7; display rotation 2. The
board has a second MCU (ESP32-U4WDH) that owns audio. One source treats its
knob as **quadrature**; this firmware assumes the same two-pulse scheme as
the Guition board (VR does too) — unverified. Its battery sense is GPIO1, but
the sources disagree on the divider (×2 or ×3), so `PIN_BATTERY_ADC` is −1
there: no battery indicator. The Guition clone of the
Waveshare is the JC3636K**5**18, **not** the K718: don't mix the pin maps.

### Unverified — only real hardware can confirm

- that the vendor init table, as transcribed, gives a stable picture (a
  truncated table reportedly gives a noisy image that fades), and that
  Arduino_GFX's own `begin()` doesn't undo it;
- colour order (RGB vs BGR) and inversion; orientation (rotation 0, no
  mirroring) and that the 360 × 360 image is centred without offsets;
- backlight polarity and PWM range (active HIGH, 10-bit, 20 kHz), and how the
  brightness steps look: whether 10 % is readable and dimming shows from there;
- touch: CST816 at 0x15, the register layout used, that idle NAKs are
  harmless when polling, and that touch X/Y match the screen at rotation 0;
- knob: which line is clockwise, pulse width at speed, that the 1 ms
  qualification neither misses fast detents nor counts glitches;
- that PSRAM (octal) initialises with `qio_opi` and the frame buffer lands in
  it; full-frame push speed at 40 MHz QSPI;
- the CA bundle with ESP-IDF 5.5's `esp_crt_bundle` (same format as 4.4 by
  every source read, but never handshaken on the device);
- LED ring: colour order, count, 3.3 V data against a battery-rail supply (stray
  flashes), and the current (by calculation at most ~52 mA at the default
  15 % brightness and ~273 mA at 100 %), including whether the battery rail holds up,
  also next to the setup hotspot in a local game;
- vibration: strength and crispness (the motor's rated voltage and resonant
  frequency are not documented);
- battery indicator: the divider and ADC accuracy, the 4.3 V threshold for
  external power, how far load (radio, backlight, LEDs) pulls the level down, how
  well the curve fits the cell, and what the pin reads with no cell connected;
- the captive portal on iOS/Android; Wi-Fi reconnect behaviour;
- power saving: that the panel wakes cleanly from sleep, that access points keep
  a counter whose modem sleeps longer, that Wi-Fi restarts after the radio was
  off, and what any of it saves;
- everything about the Waveshare board.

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
panel. It runs the two network channels on two threads, like the firmware.

```sh
tools/build_sim.sh
mkdir -p out
.pio/sim/lifesim --server http://127.0.0.1:18080 --script \
  "wait APPROVED 120; wait GAMES; new-game 4 40 Commander; wait STARTED; turn 2 -3; wait WRITE; render out/game.png; ascii"
.pio/sim/lifesim --server … --stdin             # one command per line, "DONE <cmd>" after each
.pio/sim/lifesim --layouts out/layouts --ascii  # the game screen for 1..12 seats
python3 tools/contact_sheet.py out/layouts docs/layouts.png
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
OFFLINE_START seats=4 life=40
OFFLINE_SAVED lives=40,40,37,40
```

`lifesim --help` lists the commands (`tap`, `long`, `back`, `knob N`,
`seat I`, `turn I N`, `select ID|new`, `new-game P L F`, `rematch`,
`wifi up|down|portal`, `battery MV|off`, `offline-new P L`, `offline-resume`,
`offline-replace`, `offline-keep`, `expect-life`, `expect-screen`, `render`, `ascii`, …). `--wifi
down` or `--wifi portal` starts it without ever having been online:

```sh
mkdir -p out
.pio/sim/lifesim --server http://127.0.0.1:1 --wifi portal --state-file "$(mktemp -d)/state.json" --script \
  "offline-new 4 40; turn 2 -3; wait OFFLINE_SAVED; wait OFFLINE_SAVED; render out/offline.png"
```

The new state file means no game is saved yet. With one saved, `offline-new`
stops at the replace warning; follow it with `offline-replace` to start the new
game (or `offline-keep`).

### Mock server

`tools/mock_server.py` (stdlib) implements the device side of the contract,
plus `/mock/*` routes standing in for the signed-in user and for trouble on
the wire: approve a code, change life or finish/delete a game "in the app",
revoke every token, inject failures on a route, or apply a write and then
drop its answer (to exercise the duplicate path).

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

Exactly what ran, on 2026-12-29 (Linux host, PlatformIO 6.2.0; the live API run is from 2026-12-21):

| What | How | Result |
|---|---|---|
| Host unit tests | `pio test -e native` — 9 Unity suites over `lib/tcgd_core`: protocol + URLs + backoff, the per-seat sync engine, the App state machine (every status the contract names, both channels, no Wi-Fi, pairing, settings from the setup screen), the local game (every way in, saving, menu and replace-warning taps, Wi-Fi and pairing changes under it), layout/hit-test for 1..12 seats + knob + gestures + renderer + seat colours, vibration + LED ring logic (including the flash-rate limit, a local game's ring and what stays dark before the first Wi-Fi), backlight levels, dimming and screen off, the screen and LED settings (also next to a saved local game) and their layout, battery level + where its indicator is drawn (also over a local game), the version on every screen but the counters, when the setup hotspot opens and closes and which requests it answers, when the processor, modem and radio save power | **172/172 pass** |
| Firmware compiles | `pio run -e jc3636k718c -e ws-knob-18` on `platformio/espressif32@8.0.0` (arduino-esp32 3.3.12), GFX Library for Arduino 1.7.0, WiFiManager 2.0.17, ArduinoJson 7.2.1 | **both build**, no warnings in this repo's code. `jc3636k718c`: RAM 52,976 B (16.2 % of 320 KB), flash 1,505,374 B (23.0 % of the 6.25 MB app slot); `ws-knob-18`: RAM 52,632 B, flash 1,493,038 B. `-t merged` writes a 1.60 MB full image |
| Simulator vs mock server | `python3 -m unittest tools/test_tools.py` — 18 scenarios: pairing (incl. rate-limited and expired codes), start + coalesced write, long poll of an app-side change, a lost response retried byte for byte and answered `duplicate`, 503 backoff, finish (both the poll-first and the `409` path), delete, revoke → re-pair, token reuse + picking a listed game, screen and LED settings kept across unpairing and a restart, replay after a Wi-Fi drop composing with an app-side change, a local game before any Wi-Fi and across restarts, settings before any Wi-Fi, brightness and a local game kept together, rendering | **18/18 pass** |
| Simulator vs the real TCGLense API | `tools/live_e2e.py` against the API built from `PNRxA/tcglense` branch `feat/life-counter-device` at commit `86c2eed` (SQLite, `SEED_DUMMY_DATA=true`, `LIFE_DEVICES_ENABLED=true`, port 18080), signed in as the seeded account | **13/13 steps pass**: pair (code + QR URL, preview, approve, token), the app shows the device online, start a 4-seat Commander game, a −3 turn lands as one `adjust` event, a lost answer is resent with the same `change_id` and answered `duplicate: true` (applied once), an app-side change reaches the device through the long poll in ~0.04 s, device and app deltas compose after a spell without Wi-Fi, a finish seen by the poll drops the buffered change, a write meeting a finished game gets `409 game_finished` → dropped → re-read → results, rematch, delete → back to the list, a game started in the app is listed and opened, unpair → `401` → token wiped → new code |
| Flash script | `python3 -m unittest tools/test_flash.py` — `scripts/flash.sh --dry-run` paths, checksums, port detection, image-kind checks, constants vs the real build's `flash_args.json` | **14/14 pass** (never run against a device) |
| CI | `.github/workflows/build.yml` runs all of the above except the live API run | see the Actions tab |

What none of that covers: **anything on the device.** Apart from
v0.2.1's start-up on the Guition board, the display, touch, knob, backlight,
LED, vibration, battery ADC, Wi-Fi portal, NVS and HTTPS code in `src/` has only been
compiled. The simulator speaks plain `http://`; the TLS path (CA bundle,
`WiFiClientSecure`) has never made a handshake. The simulator drives the App
with synthetic gestures, not a touch panel.

## First power-on checklist

Do these in order with `pio device monitor` open (USB CDC, 115200).

1. **Boot and memory.** The log's first lines should say
   `frame buffer ok; PSRAM … free` with several MB of PSRAM. If the frame
   buffer failed, PSRAM isn't up: check `board_build.arduino.memory_type =
   qio_opi` / your module's PSRAM type.
2. **Backlight.** The panel should light up within a second of boot. Dark but
   the log runs: flip `LCD_BL_ACTIVE_HIGH` in `src/board_pins.h`. If it is lit
   from reset and goes dark when the firmware starts, same thing.
   Later, in Settings: *Screen brightness* changes the panel as you turn, stays
   readable at 10 % and survives a restart; the screen dims after *Dim after*,
   visibly also at 10 %, and turns off after *Screen off*; the first detent then
   only wakes it.
3. **Init sequence.** Expect a stable black screen with the Wi-Fi setup text.
   Noise, a fading image or stripes: the init table (`src/st77916_init.h`)
   didn't take — compare it with the vendor demo; try a lower `LCD_SPI_HZ`.
4. **Colour order and inversion.** On the game screen the selected seat is
   its own colour with a white outline: seat 1 orange-red (RGB 164,56,3),
   seat 2 teal, seat 3 violet, seat 4 gold, seat 5 blue. The status ring is
   green, the pending change amber.
   Red/blue swapped → colour order (BGR); everything negative (white
   background) → inversion: the table's `0x21` (INVON) vs `0x20`.
5. **Orientation and centring.** Text upright and the status ring an even
   circle touching the bezel all round. Upside down / mirrored: `LCD_ROTATION`
   (the vendor's xiaozhi config mirrors X and Y; ML says it shouldn't be).
   Off-centre: the panel needs offsets.
6. **Touch.** Tap a seat: that seat must highlight. Wrong seat: work out the
   axes from the log's `gesture tap at x,y` lines and set `TP_SWAP_XY`,
   `TP_INVERT_X`, `TP_INVERT_Y`. No `gesture` lines at all: check the I²C
   address (0x15) and pins 9/10/8.
7. **Knob direction and pins.** Clockwise should raise the number (and scroll
   down the game list). Backwards: `KNOB_INVERT 1`. Nothing: check GPIO 1/2
   pull LOW per detent (they should). Spin fast: every detent should count
   once — missed or doubled detents mean the 1 ms qualification
   (`KnobDecoder::Config::qualifyUs`) or the 500 µs sampling period
   (`KNOB_SAMPLE_US`) need tuning.
8. **Gestures.** Long press (~0.8 s) and a left-to-right swipe must go back;
   a long press on the game list opens Settings, and so does one on the setup
   screen before any Wi-Fi is saved.
9. **Captive portal.** Joining `TCGLense-Life-XXXX` from iOS and Android
   should pop up the setup page; if not, `http://192.168.4.1` must work.
   Then, online: Settings → *Wi-Fi & server* must keep the hotspot up; check
   that a long press, *Exit*, a server-only save and a new Wi-Fi each leave it.
   With the router off, *Exit* must keep the hotspot away for 3 minutes (the
   screen says "Connecting..." only if the counter hasn't been online since it
   started, `NO WI-FI` otherwise). A wrong password followed by the right one
   must join. From the home network, `http://<the counter's address>/` must
   answer 403 while the hotspot is up.
10. **HTTPS.** Pair against `https://tcglense.com` (or your HTTPS instance);
    the log must show no certificate errors.
11. **QR code.** Scan the pairing QR with a couple of phones from ~30 cm.
12. **Sync.** With a game open on the device and in the app, turn the knob:
    the app follows within a few seconds; change a
    total in the app: the device follows within ~1 s.
13. **Long run.** Leave it on a game for an hour: no watchdog resets
    (`WATCHDOG_TIMEOUT_S`), heap stable (log), the app keeps showing it online.
14. **Speaker silent** (GPIO 46 low).
15. **Vibration.** The log says `vibration driver ok`, and detents feel crisp.
    Weak or buzzy: try open-loop drive (DRV2605L register 0x1D, bit 0).
16. **LED ring.** It matches the selected seat's colour (red and green swapped:
    colour order), all LEDs light, none flash at random, it dims
    with the screen and is back at full when that wakes, and it is dark on the
    setup and first "Connecting..." screens. Life down blinks
    red and up green, also on seat 1 (orange-red) and seat 7 (green). Settings →
    *LED brightness* previews as you turn and survives a restart. Feel whether
    the ring or the case gets warm after an hour at 100 %.
17. **Local game.** Start one from the setup screen, turn some totals, wait
    3 s and unplug: it must be there to resume after a restart. While it is open,
    joining the hotspot and saving a Wi-Fi must not leave it. Its detents click, and its ring
    lights and blinks like a tracked game's, before the first setup too, with no red
    without Wi-Fi.
18. **On battery.** Unplug USB-C and do the first-time setup (flash the full
    image to get back to it), then spin the knob fast with the ring at 100 %:
    no restarts. The same in a local game started from the setup screen, with a
    phone on the hotspot. If there are, try a lower LED brightness. After a restart caused by a sagging supply the screen says
    "Restarted: low voltage".
19. **Battery indicator.** With USB in it shows `USB` and the log says
    `battery rail … mV: external power` (at boot, on every change and every 5
    minutes). That is the charger's output, so compare it with a multimeter on
    the rail feeding the GPIO6 divider, not on the cell. Unplug: within about
    12 s it shows a percentage (there is no log on battery); compare it with a
    multimeter on the cell: about 4.1 V = 90 %, 3.84 V = 50 %, 3.69 V = 10 %. If
    either is off, scale `BATTERY_DIVIDER` in `src/board_pins.h` by the true
    voltage ÷ the one read. Plug in again: `USB` returns. Still a percentage
    with USB in and the cell full: the charger's output is below `externalOnMv`
    (`lib/tcgd_core/src/battery.h`).
20. **Saving power.** The log says `CPU 80 MHz` 3 s after the last input and
    `Wi-Fi modem sleep: long` after 30 s; a touch or detent brings back
    `CPU 240 MHz` and `short`. Then:
    - Spin the knob fast after a pause of 5–10 s: every detent still counts.
      (Once the screen has dimmed, the first one only wakes it.)
    - Let the backlight go off and wake it, several times, also right after it
      went off: the current screen comes up without noise, a white flash or an old
      picture. If not, build with `-DTCGD_PANEL_SLEEP=0`.
    - Leave a tracked game idle for an hour: no `NO WI-FI`, and a change in the
      app still shows within about a second.
    - Router off, open a local game: after a minute the log says `radio off for a
      while`. Router on: it reconnects within about 2.5 minutes; again, but
      leaving the local game: it reconnects at once. Save a new Wi-Fi in the setup
      page after such a pause: it must survive a restart.

Please report what you find (and fix this README and `src/board_pins.h`) so
the assumptions above become facts.

## Troubleshooting

| Symptom | Things to check |
|---|---|
| Screen dark, log running | Backlight polarity (checklist 2), init table (3). |
| Stuck on "Connecting… to Wi-Fi" | Wrong password or a 5 GHz-only network. After 3 minutes of failing the setup hotspot opens again; or long-press that screen to open it now. |
| No Wi-Fi at the table | Tap *Local game* on the setup, "Connecting…" or pairing screen; on the game list it is the last item. |
| "Getting a pairing code…" forever, `RETRYING` | The server URL (Settings shows it) or the server lacks `LIFE_DEVICES_ENABLED=true` (the routes then 404). |
| Pairing code rejected in TCGLense | Codes expire after 10 minutes — tap the screen once the countdown says expired for a new one. A printer's pairing page doesn't take life-counter codes. |
| "This device was removed - pair it again" | The device was unpaired in TCGLense, or the password was reset. Approve the new code. |
| Restarts over and over during first-time setup or on battery | Update to v0.2.1 or later: earlier versions could crash when both network tasks started at once (`No free interrupt inputs for AES interrupt` in the log). The fix was confirmed on the Guition board, on USB-C and on battery. If the screen says "Restarted: low voltage", the supply really did sag: charge the battery, plug in USB-C or lower the LED brightness. |
| TLS errors in the log | A self-hosted HTTPS server needs a certificate from a public CA (Let's Encrypt is fine). Use `http://` on a LAN otherwise. |
| Want to start over | Settings → *Forget pairing* (also remove the device in TCGLense), Settings → *Wi-Fi & server*, or flash the full image (wipes NVS). |

## Repository layout

```
src/                 Arduino glue: board_pins.h (THE pin map), display (ST77916 QSPI),
                     touch (CST816), knob (esp_timer sampling), HTTPS transport,
                     NVS storage, WiFiManager portal, haptics (DRV2605L), leds
                     (WS2812 ring), battery_adc (battery voltage), power (CPU clock, modem
                     sleep), main (tasks + UI loop)
lib/tcgd_core/       pure C++ (no Arduino): protocol, game_sync (coalescing,
                     change_id, retries), app (state machine),
                     offline_game (the one local game kept on the counter), layout
                     (1..12 seats + hit-test), input (knob, gestures), feedback
                     (what the motor and LEDs do), battery (voltage -> level
                     or external power), canvas + screens (the renderer),
                     portal_policy + portal_guard (when the setup hotspot opens
                     and closes, which requests it answers), power_policy (CPU
                     clock, modem sleep, radio rest), backoff, url, font
lib/qrcodegen/       Project Nayuki's QR Code generator (C), vendored, MIT
test/                Unity suites for lib/tcgd_core (pio test -e native)
tools/               sim/ (lifesim), build_sim.sh, mock_server.py, simdriver.py,
                     test_tools.py, live_e2e.py, test_flash.py, contact_sheet.py
scripts/             flash.sh, package_release.py, gen_crt_bundle.py, gen_font.py,
                     pio_version.py + pio_merged.py (PlatformIO hooks)
data/cert/           Mozilla CA list (from certifi 2026.11.20) + generated bundle
docs/layouts.png     the game screen for 1..12 seats, rendered by lifesim
```

To refresh the CA bundle: replace `data/cert/cacert.pem` with a current
Mozilla bundle and run `python3 scripts/gen_crt_bundle.py`. CI fails if the
two drift apart.

## Licence

MIT — see [LICENSE](LICENSE). `lib/qrcodegen` is Project Nayuki's QR Code
generator (MIT); `data/cert/cacert.pem` is Mozilla's CA list (MPL 2.0, via
certifi); the ST77916 init table in `src/st77916_init.h` is the vendor's,
transcribed from MichalZaniewicz/esphome-guition-jc3636k718c-va (MIT).
Fetched at build time, not vendored: ArduinoJson (MIT), WiFiManager (MIT),
GFX Library for Arduino (BSD).
