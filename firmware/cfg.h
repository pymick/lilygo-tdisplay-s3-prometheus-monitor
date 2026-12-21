// Runtime settings: the values the firmware actually uses.
//
// Where a value comes from, first match wins:
//   1. saved on the device (NVS flash, namespace "cfg"), set via the serial
//      console (console.cpp), the settings page (webcfg.cpp) or the setup
//      hotspot (portal.cpp)
//   2. user_config.h, if it exists (build-time defaults for people who build
//      the firmware themselves)
//   3. the defaults in settings.h
//
// Loaded once in setup() and never changed while running: a changed setting
// is saved to flash and applied by rebooting. That keeps every module simple
// and makes `cfg` safe to read from any task without locking.
#pragma once
#include <Arduino.h>
#include "settings.h"
#include "logic/names.h"   // NodeAliasEntry

struct Config {
  // Network
  char wifiSsid[33];             // empty = not set up yet
  char wifiPass[65];
  char hostname[33];             // DHCP hostname + mDNS name (<hostname>.local)
  char staticIp[16];             // empty = DHCP
  char gateway[16];
  char subnet[16];
  char dns[16];                  // empty = gateway
  char otaPass[65];              // ArduinoOTA password; under OTA_PASS_MIN = ArduinoOTA off

  // Time
  char tz[64];                   // POSIX TZ string
  char ntp1[64];
  char ntp2[64];

  // Prometheus
  char promHost[64];             // empty = not configured yet
  uint16_t promPort;
  char promJob[64];
  char rateWindow[8];
  char netRegex[96];
  char rootMount[64];
  char tempChips[128];
  uint16_t exporterPort;         // node_exporter port for TCP checks

  // Friendly names and rack order
  NodeAliasEntry nodeMap[MAX_NODES];
  uint8_t nodeMapCount;

  // Thresholds
  uint8_t warnPct, critPct;
  uint8_t tempWarnC, tempCritC, tempBarMaxC;

  // Display
  uint8_t rotation;              // 1 = USB-C right, 3 = USB-C left
  uint8_t backlight;             // 0..255
  char promptUser[16];           // "user@host" in the top strip
  char promptHost[16];
  char accent[8];                // "#rrggbb": prompts and healthy values

  // Night screen
  bool nightMode;
  uint8_t nightStart, nightEnd;  // hours, local time
  uint16_t nightWakeMin;         // stats stay up this long after a button press
  uint8_t nightSaver;            // 0 = random, 1..4 = fixed
  uint8_t nightBacklight;
};

extern Config cfg;               // read-only after cfg::begin()

namespace cfg_store {            // (cfg is the variable above, so the functions live here)

enum class Type : uint8_t { Text, Number, Bool, Secret, Ip, NodeMap };

struct Field {
  const char* key;               // NVS key and console/web name (max 15 chars)
  Type type;
  const char* group;             // for listing: "network", "prometheus", ...
  const char* help;
};

void begin();                    // defaults, then saved values; call first in setup()

size_t count();
const Field& field(size_t i);
int indexOf(const char* key);    // -1 if unknown
String valueText(size_t i);      // current value as text (secrets masked)
bool isSaved(size_t i);          // overridden on the device?
bool isPending(size_t i);        // changed since boot, applied after a reboot

// Validate and save to flash. Applied after a reboot. On error returns false
// and writes the reason to `err`.
bool set(const char* key, const char* value, String& err);
bool check(const char* key, const char* value, String& err);   // validate only, save nothing
// Numbers: allowed range. Text: lo = 0, hi = maximum length.
void limits(size_t i, long& lo, long& hi);
bool unset(const char* key);     // back to the build default
void resetAll();                 // remove every saved setting

// Button pins follow the rotation, so the upper button stays the upper one
uint8_t upperButtonPin();
uint8_t lowerButtonPin();
}
