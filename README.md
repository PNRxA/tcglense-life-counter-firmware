# TCGLense life counter firmware

Turns a **Guition JC3636K718C**, an ESP32-S3 with a 1.8" round touch screen
inside a rotary knob, into a life counter for
[TCGLense](https://github.com/PNRxA/tcglense), the self-hostable trading-card
app. Turn the knob to change a player's life: every change lands in the app's
own game history (undo, play stats, deck records, league standings), and changes
made in the app show up on the counter within a moment. Without Wi-Fi or an
account it still keeps score in a local game. With a thermal printer paired to
your account, tap the middle of the screen and [say what to print](docs/usage.md#printing-by-voice).

![The main screens: Wi-Fi setup, pairing, game list, new game, a four-player game, a local game, settings, results, and a voice print: listening, what was heard, checking it, sent](docs/screens.png)

See also [the game screen for 1 to 12 seats](docs/layouts.png).

> [!WARNING]
> **Little of this has been confirmed on real hardware.** v0.2.1 starts on the
> Guition board, on USB-C and on battery. Nothing else has been recorded as
> checked, and nobody has tried the Waveshare board. Display, touch, knob
> direction, LEDs, battery reading and the microphone are all unverified. Work through the
> [first power-on checklist](docs/power-on-checklist.md) before trusting it, and
> expect to adjust `src/board_pins.h`. See also
> [what has been tested](docs/development.md#what-has-been-tested).

## What you need

| Part | Notes |
|---|---|
| Guition **JC3636K718C** | Build env `jc3636k718c`. The Waveshare **ESP32-S3-Knob-Touch-LCD-1.8** has different pins: env `ws-knob-18`, even less verified. |
| USB-C cable | A data cable, for power, flashing and the log. |
| 2.4 GHz Wi-Fi | The board has no 5 GHz radio. |
| A TCGLense server | `https://tcglense.com` or your own, running with `LIFE_DEVICES_ENABLED=true`. |

## Quick start

1. **Flash** the latest release from a checkout of this repository (needs
   `pip install esptool`; see [flashing a release](docs/building.md#flashing-a-release)):

   ```sh
   scripts/flash.sh                       # Guition board
   scripts/flash.sh --board ws-knob-18    # Waveshare board
   ```

   This writes the full image, which wipes any saved Wi-Fi, pairing, settings
   and local game. To update a counter and keep them, add `--app-only`.
2. **Set up Wi-Fi.** Join the hotspot shown on the counter
   (`TCGLense-Life-XXXX`) from your phone, pick your Wi-Fi and check the server
   URL.
3. **Pair.** Scan the QR code, or type the code into TCGLense, and approve the
   device.
4. **Play.** Pick a game or start a new one, and turn the knob.

## Controls

| Do this | To |
|---|---|
| Turn the knob | Change the selected seat's life, scroll a list or change a value |
| Tap | Select a seat, open a game or confirm |
| Long press (about 0.8 s) or swipe right | Go back |
| Long press on the game list, the pairing screen or the first Wi-Fi setup screen | Open Settings |
| Tap the middle of a game (microphone icon) | [Print by voice](docs/usage.md#printing-by-voice), where the server offers it. The recording is sent to your TCGLense server, which has ElevenLabs turn it into text and Anthropic's Claude find the cards |
| Tap *Local game* | Play without Wi-Fi or an account; saved on the counter, never uploaded |

The ring around the edge of the screen shows the status:

| Colour | Meaning |
|---|---|
| Green | In sync |
| Amber | Changes waiting to be sent, or retrying the server |
| Red | No Wi-Fi |
| Grey | Local game |

## Build from source

```sh
pip install platformio==6.2.0
pio run -e jc3636k718c              # build
pio run -e jc3636k718c -t upload    # flash over USB-C, keeping Wi-Fi and pairing
pio device monitor                  # serial log
```

## Documentation

| Document | What is in it |
|---|---|
| [Using the counter](docs/usage.md) | Every screen and setting, battery, vibration and LEDs, behaviour worth knowing, [troubleshooting](docs/usage.md#troubleshooting) |
| [First power-on checklist](docs/power-on-checklist.md) | What to check on a real board, and what to change if it is wrong |
| [Build and flash](docs/building.md) | Toolchain, flashing options, cutting a release |
| [Hardware](docs/hardware.md) | Pin maps, their sources, what is still unverified |
| [Protocol](docs/protocol.md) | The TCGLense API calls the counter makes |
| [Development](docs/development.md) | Simulator, mock server, test results, repository layout |

## Licence

MIT, see [LICENSE](LICENSE). Bundled third-party code and data (QR generator,
Mozilla CA list, display init table) and the libraries used are listed under
[third-party code](docs/development.md#licence-and-third-party-code).
