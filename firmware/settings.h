// Build-time defaults: loads user_config.h (optional) and fills in a default for
// every setting it does not define. Edit user_config.h, not this file.
// Most of these can also be changed on the device without rebuilding; those
// values live in cfg (cfg.h), which starts from the defaults below.
#pragma once
#include <Arduino.h>

#define FW_VERSION "1.11.0-rc.1"

// Board pins, checked against LilyGO's T-Display-S3 pin_config.h
// (examples/*/pin_config.h) and the pin map in their README.
#define PIN_POWER_ON   15   // LCD + peripheral power enable, must be HIGH
#define PIN_LCD_BL     38   // backlight (PWM)
#define PIN_BUTTON_1   0    // BOOT button
#define PIN_BUTTON_2   14   // second user button

// Colour helper for user_config.h: 8-bit r, g, b -> RGB565
#define RGB565(r, g, b) ((uint16_t)((((r) & 0xF8) << 8) | (((g) & 0xFC) << 3) | ((b) >> 3)))

// One entry of NODE_MAP in user_config.h
struct NodeAlias {
  const char* instance;  // Prometheus `instance` label ("ip:port" or "ip")
  const char* name;      // friendly name shown on screen
};

// user_config.h is optional. Without it, the firmware is the generic build:
// everything is set on the device.
#if __has_include("user_config.h")
  #include "user_config.h"
#else
  static const NodeAlias NODE_MAP[] = {{nullptr, nullptr}};
#endif

// ---- defaults ---------------------------------------------------------------
#ifndef WIFI_SSID
  #define WIFI_SSID ""             // empty: no Wi-Fi until it is set up
#endif
#ifndef WIFI_PASSWORD
  #define WIFI_PASSWORD ""
#endif
#ifndef PROM_HOST
  #define PROM_HOST ""             // empty: Prometheus not configured yet
#endif
#ifndef DEVICE_HOSTNAME
  #define DEVICE_HOSTNAME "homelab-display"
#endif
#ifndef WIFI_RETRY_INTERVAL_MS
  #define WIFI_RETRY_INTERVAL_MS 15000
#endif
#ifndef WIFI_REBOOT_AFTER_MS
  #define WIFI_REBOOT_AFTER_MS (30UL * 60UL * 1000UL)
#endif
// ArduinoOTA (pio run -e ota): uploads over the network, for your own builds
// only. The official release leaves it out. Even when built in, it never starts
// without a password of at least OTA_PASS_MIN characters: without one, anyone
// on the network could replace the firmware.
#ifndef ENABLE_ARDUINO_OTA
  #define ENABLE_ARDUINO_OTA 0
#endif
#ifndef OTA_PASSWORD
  #define OTA_PASSWORD ""
#endif
#define OTA_PASS_MIN 16
#if ENABLE_ARDUINO_OTA
static_assert(sizeof(OTA_PASSWORD) == 1 || sizeof(OTA_PASSWORD) > OTA_PASS_MIN,
              "OTA_PASSWORD needs at least 16 characters (or leave it empty and set ota_pass over USB)");
#endif
#ifndef TIME_ZONE
  #define TIME_ZONE "UTC0"
#endif
#ifndef NTP_SERVER_1
  #define NTP_SERVER_1 "pool.ntp.org"
#endif
#ifndef NTP_SERVER_2
  #define NTP_SERVER_2 "time.cloudflare.com"
#endif
#ifndef PROM_PORT
  #define PROM_PORT 9090
#endif
#ifndef PROM_JOB
  #define PROM_JOB "node"
#endif
#ifndef PROM_RATE_WINDOW
  #define PROM_RATE_WINDOW "2m"
#endif
#ifndef NET_DEVICE_REGEX
  #define NET_DEVICE_REGEX "en.*|eth.*|wl.*"
#endif
#ifndef ROOT_MOUNTPOINT
  #define ROOT_MOUNTPOINT "/"
#endif
#ifndef TEMP_CHIP_REGEX
  #define TEMP_CHIP_REGEX "coretemp|k10temp|zenpower|cpu_thermal|cpu-thermal|soc_thermal"
#endif
#ifndef NODE_EXPORTER_PORT
  #define NODE_EXPORTER_PORT 9100   // used for TCP checks when instance has no port
#endif

#ifndef REFRESH_INTERVAL_MS
  #define REFRESH_INTERVAL_MS 10000
#endif
#ifndef SPARKLINE_INTERVAL_MS
  #define SPARKLINE_INTERVAL_MS 60000
#endif
#ifndef SPARKLINE_MINUTES
  #define SPARKLINE_MINUTES 30
#endif
#ifndef SPARKLINE_STEP_S
  #define SPARKLINE_STEP_S 60
#endif
#ifndef PROBE_INTERVAL_MS
  #define PROBE_INTERVAL_MS 15000
#endif
#ifndef HTTP_CONNECT_TIMEOUT_MS
  #define HTTP_CONNECT_TIMEOUT_MS 1500
#endif
#ifndef HTTP_TIMEOUT_MS
  #define HTTP_TIMEOUT_MS 3000                 // longest pause inside one answer
#endif
// Limits for one Prometheus answer: a broken or hostile server can't hold the
// display or fill its memory. The largest answer is the sparkline, about 1 KB
// per machine in the job (26 KB with 24), so 256 KiB leaves room for ~240.
#ifndef PROM_MAX_RESPONSE_BYTES
  #define PROM_MAX_RESPONSE_BYTES (256UL * 1024UL)
#endif
#ifndef PROM_RESPONSE_MS
  #define PROM_RESPONSE_MS 5000                // whole request, connect included
#endif
#ifndef PROBE_TIMEOUT_MS
  #define PROBE_TIMEOUT_MS 800
#endif
#ifndef PROM_FAILS_BEFORE_OFFLINE
  #define PROM_FAILS_BEFORE_OFFLINE 2
#endif
#ifndef DOWN_CONFIRMATIONS
  #define DOWN_CONFIRMATIONS 2
#endif
#ifndef FORGET_NODE_AFTER_MS
  #define FORGET_NODE_AFTER_MS (15UL * 60UL * 1000UL)
#endif
#ifndef STALE_AFTER_MS
  #define STALE_AFTER_MS (3UL * REFRESH_INTERVAL_MS)   // grey out values older than this
#endif

#ifndef WARN_PCT
  #define WARN_PCT 70
#endif
#ifndef CRIT_PCT
  #define CRIT_PCT 90
#endif
#ifndef TEMP_WARN_C
  #define TEMP_WARN_C 70
#endif
#ifndef TEMP_CRIT_C
  #define TEMP_CRIT_C 85
#endif
#ifndef TEMP_BAR_MAX_C
  #define TEMP_BAR_MAX_C 100
#endif

#ifndef DISPLAY_ROTATION
  #define DISPLAY_ROTATION 1
#endif
#ifndef BUTTON_UPPER_PIN
  #define BUTTON_UPPER_PIN PIN_BUTTON_2
#endif
#ifndef BUTTON_LOWER_PIN
  #define BUTTON_LOWER_PIN PIN_BUTTON_1
#endif
#ifndef LONG_PRESS_MS
  #define LONG_PRESS_MS 700
#endif
#ifndef IDLE_RETURN_MS
  #define IDLE_RETURN_MS 30000
#endif
#ifndef OVERVIEW_PAGE_MS
  #define OVERVIEW_PAGE_MS 5000
#endif
#ifndef BACKLIGHT_LEVEL
  #define BACKLIGHT_LEVEL 180
#endif
#ifndef BOOT_SCREEN_MS
  #define BOOT_SCREEN_MS 4000
#endif
#ifndef NIGHT_MODE
  #define NIGHT_MODE 1
#endif
#ifndef NIGHT_START_HOUR
  #define NIGHT_START_HOUR 23
#endif
#ifndef NIGHT_END_HOUR
  #define NIGHT_END_HOUR 6
#endif
#ifndef NIGHT_WAKE_MS
  #define NIGHT_WAKE_MS (15UL * 60UL * 1000UL)
#endif
#ifndef NIGHT_SAVER
  #define NIGHT_SAVER 0             // 0 = random each time, 2..4 = fixed animation
#endif
#ifndef NIGHT_BACKLIGHT_LEVEL
  #define NIGHT_BACKLIGHT_LEVEL BACKLIGHT_LEVEL
#endif
#ifndef SETUP_HOLD_MS
  #define SETUP_HOLD_MS 5000         // hold the upper button this long: menu (settings page, hotspot)
#endif
#ifndef MENU_PICK_MS
  #define MENU_PICK_MS 6000          // the menu opens the selected item after this long without a press
#endif
#ifndef SETTINGS_SCREEN_MS
  #define SETTINGS_SCREEN_MS (2UL * 60UL * 1000UL)    // the settings QR code stays on screen this long
#endif
#ifndef SETTINGS_OPEN_MS
  #define SETTINGS_OPEN_MS (15UL * 60UL * 1000UL)     // the settings page accepts changes this long
#endif
// Firmware updates from the settings page: where the latest official release
// is described (written by the release workflow to GitHub Pages, next to the
// browser installer). Release builds of a fork point at the fork's own page.
// "" turns the update button off.
#ifndef UPDATE_URL
  #define UPDATE_URL "https://pymick.github.io/lilygo-tdisplay-s3-prometheus-monitor/update.json"
#endif
// A new firmware's trial (fwupdate.h): kept once it has been on Wi-Fi this
// long, Prometheus answered and an update check worked ...
#ifndef UPDATE_CONFIRM_MS
  #define UPDATE_CONFIRM_MS 30000
#endif
#ifndef UPDATE_GIVE_UP_MS
  #define UPDATE_GIVE_UP_MS (5UL * 60UL * 1000UL)     // ... else it goes back to the old one after this
#endif
#ifndef UPDATE_HANG_MS
  #define UPDATE_HANG_MS 60000       // ... or as soon as loop() has stood still this long
#endif
#ifndef BOOT_SCREEN_MAX_MS
  #define BOOT_SCREEN_MAX_MS 20000   // leave the boot screen even without Wi-Fi
#endif

// "Glass terminal" palette
#ifndef COLOR_BG
  #define COLOR_BG RGB565(0x00, 0x00, 0x00)      // terminal black
#endif
#ifndef COLOR_TEXT
  #define COLOR_TEXT RGB565(0xE6, 0xE6, 0xE6)    // primary text
#endif
#ifndef COLOR_MUTED
  #define COLOR_MUTED RGB565(0x6B, 0x6B, 0x6B)   // labels, timestamps, meta
#endif
#ifndef COLOR_DIM
  #define COLOR_DIM RGB565(0x3A, 0x3A, 0x3A)     // stale values, empty bar cells
#endif
#ifndef COLOR_TRACK
  #define COLOR_TRACK RGB565(0x44, 0x44, 0x44)   // dashed dividers
#endif
// Accent colour (prompts, healthy values) as 0xRRGGBB. Also on the settings page.
#ifdef COLOR_OK
  #warning "COLOR_OK is no longer used: set ACCENT_COLOR 0xRRGGBB in user_config.h"
#endif
#ifndef ACCENT_COLOR
  #define ACCENT_COLOR 0xC0FF00
#endif
#ifndef COLOR_WARN
  #define COLOR_WARN RGB565(0xFF, 0xB0, 0x00)
#endif
#ifndef COLOR_CRIT
  #define COLOR_CRIT RGB565(0xFF, 0x28, 0x00)
#endif
// Soft colour blobs that glow through the glass panels, as 0xRRGGBB
#ifndef GLOW_COLOR_1
  #define GLOW_COLOR_1 0x000000                  // bottom left; 0x000000 = no blob
#endif
#ifndef GLOW_COLOR_2
  #define GLOW_COLOR_2 0x000000                  // top right, e.g. 0x231A45 for violet
#endif
// 0 = flat panels without glass, glow and background blobs
#ifndef GLASS_EFFECTS
  #define GLASS_EFFECTS 1
#endif
// Shell prompt pill in the top strip: "user@host ~ status"
#ifndef PROMPT_USER
  #define PROMPT_USER "admin"
#endif
#ifndef PROMPT_HOST
  #define PROMPT_HOST "homelab"
#endif

#ifndef MAX_NODES
  #define MAX_NODES 24
#endif

// Serial logging. Never blocks (see setup()), so it is safe to leave on.
#ifndef LOG_ENABLED
  #define LOG_ENABLED 1
#endif
#if LOG_ENABLED
  #define LOGF(...) Serial.printf(__VA_ARGS__)
#else
  #define LOGF(...) do {} while (0)
#endif
