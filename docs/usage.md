# Using the counter

What every screen, gesture and light does, and what to check when something goes wrong. [Back to the README](../README.md).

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
   sent. See [the layouts](layouts.png) for 1 to 12 seats.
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

7. **Print by voice.** See [below](#printing-by-voice).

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
[Hardware](hardware.md)). The limits are under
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

## Printing by voice

In a tracked game, tap the middle of the screen, say what you want printed ("two
human tokens and a treasure"), check it, and tap *Print*: it comes out of the
thermal printer paired to your TCGLense account.

> [!NOTE]
> **The microphone has never been tried on a real counter by this project.** The
> pins and settings come from other firmware for the same board (see
> [Hardware](hardware.md)); everything after it ran only in the simulator.

> [!IMPORTANT]
> **What you say leaves the counter.** The recording, up to 10 seconds, is sent to
> your TCGLense server, which passes it to **ElevenLabs** to be turned into text,
> with the names of tokens that game's decks make. Your words then go to
> **Anthropic's Claude**, along with the game's player names and decks and what it
> looks up, which can be your other decks. The microphone runs only while the
> *Listening* screen is up, never in the background. The counter keeps the
> recording in memory until you are done, never in flash, and writes neither it
> nor your words to its log.

A small microphone shows where to tap: at the bottom of the centre disc with 3 or
more seats (the whole disc works), a button of its own with 1 or 2. It is only
there if the server offers voice prints to your account, the board has a microphone
(the Guition; the Waveshare build doesn't use one) and Wi-Fi is up. Local games
don't have it. Whether the server offers it is learned with the game list, so after
switching it on there, go back to the list once.

1. **Listening.** Speak. The bars follow your voice, with the seconds left below.
   Tap when you are done; it stops by itself after 10 seconds. Hold, or swipe
   right, to cancel. If nothing was heard it says so and sends nothing.
2. **You said.** What was understood, while the assistant looks for it. That can
   take most of a minute. Hold to cancel: an answer that comes later is ignored.
3. **Print this?** One page per thing to print, up to five. Turn the knob for the
   number of copies, 0 to 10; 0 skips it. With more than one printer, tap
   its row to change it; a printer that isn't connected is marked *offline* and
   prints when it is back, if that is within 10 minutes. *Next* goes on, a swipe back;
   **nothing is sent before you tap *Print*** on the last page. Leave it alone
   for 90 seconds and it closes without printing.
   Below the copies is what the assistant has to say, for example what it couldn't
   find. If it ends in *Tap: read all*, a tap there shows all of it; any tap, long press or
   swipe leads back.
   If there is nothing to print the assistant says why, with *Try again* and *Close*.
4. **Sent to …** and back to the game. If not everything went through, the counter
   lists each print: *Queued*, *Not printed* with the reason, *Not sent*, or
   *No answer - it may have printed*. Look at the printer before asking for that last
   one again.

The game goes on underneath: changes made just before are sent, others' arrive, and
the screen stays lit. If the game finishes or is deleted meanwhile, a voice
print closes unprinted, unless *Print* was already tapped: that is seen
through. Removing the device in TCGLense or changing the server closes it as well.
Without Wi-Fi, listening and waiting end with a message; a page being checked stays.

The motor ticks when listening starts and stops. The LED ring is blue while it
listens, every fourth LED until it is done, and green when everything is sent.
Build with `-DTCGD_VOICE=0` to leave the feature out.

## Behaviour worth knowing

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
- **A third connection** exists only while a voice print is open, so that the
  assistant's long answer holds up neither of the others.
- **Voice requests are sent once.** Turning speech into text and the assistant cost
  the server's owner money, so a failure is shown and *Try again* starts over.
  Only a print is repeated by itself: up to 30 s, with the same id, which
  the server queues once however often it arrives.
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

## Troubleshooting

| Symptom | Things to check |
|---|---|
| Screen dark, log running | Backlight polarity ([checklist](power-on-checklist.md) 2), init table (3). |
| Stuck on "Connecting… to Wi-Fi" | Wrong password or a 5 GHz-only network. After 3 minutes of failing the setup hotspot opens again; or long-press that screen to open it now. |
| No Wi-Fi at the table | Tap *Local game* on the setup, "Connecting…" or pairing screen; on the game list it is the last item. |
| "Getting a pairing code…" forever, `RETRYING` | The server URL (Settings shows it) or the server lacks `LIFE_DEVICES_ENABLED=true` (the routes then 404). |
| Pairing code rejected in TCGLense | Codes expire after 10 minutes — tap the screen once the countdown says expired for a new one. A printer's pairing page doesn't take life-counter codes. |
| "This device was removed - pair it again" | The device was unpaired in TCGLense, or the password was reset. Approve the new code. |
| Restarts over and over during first-time setup or on battery | Update to v0.2.1 or later: earlier versions could crash when both network tasks started at once (`No free interrupt inputs for AES interrupt` in the log). The fix was confirmed on the Guition board, on USB-C and on battery. If the screen says "Restarted: low voltage", the supply really did sag: charge the battery, plug in USB-C or lower the LED brightness. |
| TLS errors in the log | A self-hosted HTTPS server needs a certificate from a public CA (Let's Encrypt is fine). Use `http://` on a LAN otherwise. |
| No microphone in the middle | The server must offer voice prints (`PRINT_ASSISTANT_ENABLED=true` and what it needs; go back to the game list once after switching it on), Wi-Fi must be up, and it must be a tracked game on the Guition board. |
| "Nothing was heard" although you spoke | The microphone or its settings: see step 21 of the [checklist](power-on-checklist.md). |
| "Can't listen: not enough memory" | Internal memory was too short for another secure connection. Restart the counter; if it stays, please report the `voice print: internal RAM` line of the log. |
| Want to start over | Settings → *Forget pairing* (also remove the device in TCGLense), Settings → *Wi-Fi & server*, or flash the full image (wipes NVS). |
