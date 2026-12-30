// Build-time configuration. Every value can be overridden with a -D flag in
// platformio.ini (build_flags). Pins live in board_pins.h, nowhere else.
#pragma once

#ifndef TCGD_FIRMWARE_VERSION
#define TCGD_FIRMWARE_VERSION "0.0.0-dev"
#endif

// Server used until the setup portal stores another one.
#ifndef TCGD_DEFAULT_SERVER
#define TCGD_DEFAULT_SERVER "https://tcglense.com"
#endif

#ifndef WIFI_RETRY_BEFORE_PORTAL_MS
#define WIFI_RETRY_BEFORE_PORTAL_MS (3UL * 60UL * 1000UL)  // saved Wi-Fi failing this long -> open the portal
#endif
#ifndef WIFI_PORTAL_TIMEOUT_S
#define WIFI_PORTAL_TIMEOUT_S 300  // the setup portal closes after this when there is a saved network to go back to
#endif
#ifndef WIFI_PORTAL_TX_POWER
#define WIFI_PORTAL_TX_POWER 34  // setup hotspot, in 0.25 dBm (34 = 8.5 dBm): the phone is next to it, and a battery sags less
#endif
#ifndef WATCHDOG_TIMEOUT_S
#define WATCHDOG_TIMEOUT_S 150  // network tasks: > DNS + 10 s connect + 30 s TLS + the longest answer (60 s, voice) + slack
#endif
#ifndef BACKLIGHT_MAX
#define BACKLIGHT_MAX 1023  // screen brightness 100 % (10-bit PWM)
#endif
#ifndef BACKLIGHT_DIM
#define BACKLIGHT_DIM 120  // dimmed; less when the screen brightness is set low
#endif
#ifndef BROWNOUT_NOTICE_MS
#define BROWNOUT_NOTICE_MS 2500  // after a low-voltage reset: show why this long before starting the radio
#endif
#ifndef BATTERY_READ_MS
#define BATTERY_READ_MS 10000  // battery voltage: how often (sooner while USB coming or going is being confirmed)
#endif
#ifndef BATTERY_SAMPLES
#define BATTERY_SAMPLES 16  // ...and ADC samples averaged into one reading
#endif
#ifndef BATTERY_LOG_MS
#define BATTERY_LOG_MS (5UL * 60UL * 1000UL)  // log the reading this often, besides every visible change
#endif
#ifndef CPU_BOOST_MS
#define CPU_BOOST_MS 3000  // full CPU clock this long after a touch or detent, a third of it when quiet
#endif
#ifndef CPU_CONNECT_BOOST_MS
#define CPU_CONNECT_BOOST_MS 10000  // ...and this long after Wi-Fi came up, for the TLS handshakes
#endif
#ifndef WIFI_IDLE_AFTER_MS
#define WIFI_IDLE_AFTER_MS 30000  // no touch/knob this long -> the Wi-Fi modem sleeps longer between beacons
#endif
#ifndef POWER_RETRY_MS
#define POWER_RETRY_MS 30000  // a clock or modem change that failed is tried again after this
#endif
#ifndef WIFI_LOCAL_FIRST_TRY_MS
#define WIFI_LOCAL_FIRST_TRY_MS 60000  // local game without Wi-Fi: look for it this long...
#endif
#ifndef WIFI_LOCAL_REST_MS
#define WIFI_LOCAL_REST_MS 120000  // ...then switch the radio off this long...
#endif
#ifndef WIFI_LOCAL_TRY_MS
#define WIFI_LOCAL_TRY_MS 20000  // ...look again this long, and repeat
#endif
#ifndef TCGD_PANEL_SLEEP
#define TCGD_PANEL_SLEEP 1  // -DTCGD_PANEL_SLEEP=0: the panel stays on behind a dark backlight
#endif
#ifndef TCGD_VOICE
#define TCGD_VOICE 1  // -DTCGD_VOICE=0: no voice prints, the microphone is never used
#endif
#ifndef VOICE_MIN_FREE_INTERNAL
// Internal RAM that must be free before a voice print opens its own task (12 KB) and
// TLS connection (~45 KB): short of that, say so instead of starving the others.
#define VOICE_MIN_FREE_INTERNAL (72 * 1024)
#endif
#ifndef VOICE_UPLOAD_MS
#define VOICE_UPLOAD_MS 30000  // sending the recording (at most 320 KB) may take this long
#endif
#ifndef VOICE_IDLE_CLOSE_MS
#define VOICE_IDLE_CLOSE_MS 10000  // the voice connection is closed after this long unused (e.g. in the review)
#endif
#define HTTP_CONNECT_TIMEOUT_MS 10000
#define KNOB_SAMPLE_US 500  // both knob lines are sampled this often
