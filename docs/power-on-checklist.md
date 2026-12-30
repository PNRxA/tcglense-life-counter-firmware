# First power-on checklist

What to check, in order, the first time the firmware runs on a board. [Back to the README](../README.md).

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
   (the vendor's xiaozhi config mirrors X and Y; [ML](hardware.md#sources) says it shouldn't be).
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
21. **Printing by voice.** Needs a server that offers it (`PRINT_ASSISTANT_ENABLED=true`)
    and a paired printer; never tried on a real counter. In a tracked game:
    - The microphone icon is in the middle. Tap it: the log says `voice print: internal
      RAM … free`. Note that number, and the one after each `voice request done`. Close
      to 0, or life changes failing meanwhile: raise `VOICE_MIN_FREE_INTERNAL`.
    - The bars move when you speak and are nearly flat when it is quiet. Always flat, or
      "no sound from the microphone": swap `PIN_MIC_CLK` and `PIN_MIC_DATA` in
      `src/board_pins.h`; flat but alive: set `MIC_SLOT_LEFT` to 0.
    - Speak at arm's length. `recorded … ms, loudness …` should say well over 40 (it was
      400–800 elsewhere, from 1–2 m), and a silent room well below 40. If not, adjust
      `kSilentRms` in `lib/tcgd_core/src/voice_audio.h`.
    - *You said* shows your words, the first one included. If the start is missing, wait
      for "Listening", or lower `kSettle`.
    - Change a life total and tap the microphone at once: the change still reaches the app.
    - Let 10 s run out, cancel while it works, leave a page alone for 90 s: nothing
      prints. Then print two things: each comes out once.
    - Repeat ten times in a row: the free RAM returns to the same value, no resets.

Please report what you find (and fix [the hardware notes](hardware.md) and
`src/board_pins.h`) so the assumptions there become facts.
