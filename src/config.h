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
#define WATCHDOG_TIMEOUT_S 90  // network tasks: > 25 s long poll + 40 s read timeout + slack
#endif
#ifndef DIM_AFTER_MS
#define DIM_AFTER_MS (2UL * 60UL * 1000UL)  // no touch/knob this long -> dim the backlight
#endif
#ifndef SLEEP_AFTER_MS
#define SLEEP_AFTER_MS (10UL * 60UL * 1000UL)  // ...and this long -> backlight off (the network keeps running)
#endif
#ifndef BACKLIGHT_ON
#define BACKLIGHT_ON 800  // of 1023 (10-bit PWM)
#endif
#ifndef BACKLIGHT_DIM
#define BACKLIGHT_DIM 120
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
#define HTTP_CONNECT_TIMEOUT_MS 10000
#define KNOB_SAMPLE_US 500  // both knob lines are sampled this often
