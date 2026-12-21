#include "cfg.h"
#include <Preferences.h>
#include <stddef.h>
#include "logic/names.h"

Config cfg;

namespace {

using cfg_store::Field;
using cfg_store::Type;

const char* const NVS_NAMESPACE = "cfg";

// One row per setting: where it lives in Config, and its limits.
struct Def {
  Field f;
  size_t off;      // offsetof(Config, member)
  size_t size;     // sizeof(member): buffer size for text, 1 or 2 bytes for numbers
  long min, max;   // numbers only
};

#define TEXT(k, m, g, h)        {{k, Type::Text, g, h}, offsetof(Config, m), sizeof(Config::m), 0, 0}
#define SECRET(k, m, g, h)      {{k, Type::Secret, g, h}, offsetof(Config, m), sizeof(Config::m), 0, 0}
#define IP(k, m, g, h)          {{k, Type::Ip, g, h}, offsetof(Config, m), sizeof(Config::m), 0, 0}
#define NUM(k, m, lo, hi, g, h) {{k, Type::Number, g, h}, offsetof(Config, m), sizeof(Config::m), lo, hi}
#define BOOL(k, m, g, h)        {{k, Type::Bool, g, h}, offsetof(Config, m), sizeof(Config::m), 0, 1}

const Def DEFS[] = {
  TEXT  ("wifi_ssid",    wifiSsid,     "network",    "Wi-Fi name (2.4 GHz)"),
  SECRET("wifi_pass",    wifiPass,     "network",    "Wi-Fi password"),
  TEXT  ("hostname",     hostname,     "network",    "network name, as your router shows it"),
  IP    ("static_ip",    staticIp,     "network",    "fixed IP, empty = DHCP"),
  IP    ("gateway",      gateway,      "network",    "with static_ip"),
  IP    ("subnet",       subnet,       "network",    "with static_ip, e.g. 255.255.255.0"),
  IP    ("dns",          dns,          "network",    "with static_ip, empty = gateway"),
  SECRET("ota_pass",     otaPass,      "network",    "own builds: password for pio run -e ota"),

  TEXT  ("tz",           tz,           "time",       "POSIX TZ string, e.g. CET-1CEST,M3.5.0,M10.5.0/3"),
  TEXT  ("ntp1",         ntp1,         "time",       "NTP server"),
  TEXT  ("ntp2",         ntp2,         "time",       "second NTP server, may be empty"),

  TEXT  ("prom_host",    promHost,     "prometheus", "Prometheus IP or DNS name"),
  NUM   ("prom_port",    promPort,     1, 65535,     "prometheus", "Prometheus port"),
  TEXT  ("prom_job",     promJob,      "prometheus", "job label of node_exporter: node, node-exporter, ..."),
  TEXT  ("rate_window",  rateWindow,   "prometheus", "rate() window, >= 4x scrape interval (1m, 2m)"),
  TEXT  ("net_regex",    netRegex,     "prometheus", "interfaces counted for rx/tx"),
  TEXT  ("root_mount",   rootMount,    "prometheus", "filesystem shown as disk"),
  TEXT  ("temp_chips",   tempChips,    "prometheus", "hwmon chips used as CPU temperature"),
  NUM   ("exporter_port", exporterPort, 1, 65535,    "prometheus", "node_exporter port for direct checks"),

  {{"nodes", Type::NodeMap, "nodes", "instance=name,instance=name,... in rack order"}, 0, 0, 0, 0},

  NUM   ("warn_pct",     warnPct,      1, 100,       "thresholds", "amber from this %"),
  NUM   ("crit_pct",     critPct,      1, 100,       "thresholds", "red from this %"),
  NUM   ("temp_warn",    tempWarnC,    1, 150,       "thresholds", "amber from this degC"),
  NUM   ("temp_crit",    tempCritC,    1, 150,       "thresholds", "red from this degC"),
  NUM   ("temp_bar_max", tempBarMaxC,  1, 200,       "thresholds", "degC that fills the bar"),

  NUM   ("rotation",     rotation,     1, 3,         "display",    "1 = USB-C right, 3 = USB-C left"),
  NUM   ("backlight",    backlight,    0, 255,       "display",    "brightness 0..255"),
  TEXT  ("prompt_user",  promptUser,   "display",    "top strip: <user>@host"),
  TEXT  ("prompt_host",  promptHost,   "display",    "top strip: user@<host>"),
  TEXT  ("accent",       accent,       "display",    "accent colour #rrggbb: prompts, healthy values"),

  BOOL  ("night_mode",   nightMode,    "night",      "animation at night"),
  NUM   ("night_start",  nightStart,   0, 23,        "night",      "from this hour"),
  NUM   ("night_end",    nightEnd,     0, 23,        "night",      "until this hour"),
  NUM   ("night_wake",   nightWakeMin, 1, 1440,      "night",      "minutes the stats stay after a button press"),
  NUM   ("night_saver",  nightSaver,   0, 4,         "night",      "0 random, 2 cube grid, 3 tunnel, 4 zoom"),
  NUM   ("night_bl",     nightBacklight, 0, 255,     "night",      "brightness at night 0..255"),
};
const size_t DEF_COUNT = sizeof(DEFS) / sizeof(DEFS[0]);

bool s_saved[DEF_COUNT];      // a saved value exists in flash
bool s_pending[DEF_COUNT];    // saved/removed since boot, applied after reboot
Config s_scratch;             // for validating a new value without touching cfg

void copyText(char* dst, size_t size, const char* src) { strlcpy(dst, src ? src : "", size); }

void setDefaults(Config& c) {
  memset(&c, 0, sizeof(c));
  copyText(c.wifiSsid, sizeof(c.wifiSsid), WIFI_SSID);
  copyText(c.wifiPass, sizeof(c.wifiPass), WIFI_PASSWORD);
  copyText(c.hostname, sizeof(c.hostname), DEVICE_HOSTNAME);
#ifdef STATIC_IP
  copyText(c.staticIp, sizeof(c.staticIp), STATIC_IP);
#endif
#ifdef STATIC_GATEWAY
  copyText(c.gateway, sizeof(c.gateway), STATIC_GATEWAY);
#endif
#ifdef STATIC_SUBNET
  copyText(c.subnet, sizeof(c.subnet), STATIC_SUBNET);
#endif
#ifdef STATIC_DNS
  copyText(c.dns, sizeof(c.dns), STATIC_DNS);
#endif
  copyText(c.otaPass, sizeof(c.otaPass), OTA_PASSWORD);

  copyText(c.tz, sizeof(c.tz), TIME_ZONE);
  copyText(c.ntp1, sizeof(c.ntp1), NTP_SERVER_1);
  copyText(c.ntp2, sizeof(c.ntp2), NTP_SERVER_2);

  copyText(c.promHost, sizeof(c.promHost), PROM_HOST);
  c.promPort = PROM_PORT;
  copyText(c.promJob, sizeof(c.promJob), PROM_JOB);
  copyText(c.rateWindow, sizeof(c.rateWindow), PROM_RATE_WINDOW);
  copyText(c.netRegex, sizeof(c.netRegex), NET_DEVICE_REGEX);
  copyText(c.rootMount, sizeof(c.rootMount), ROOT_MOUNTPOINT);
  copyText(c.tempChips, sizeof(c.tempChips), TEMP_CHIP_REGEX);
  c.exporterPort = NODE_EXPORTER_PORT;

  for (const NodeAlias& a : NODE_MAP) {
    if (!a.instance || !a.instance[0] || c.nodeMapCount >= MAX_NODES) continue;
    NodeAliasEntry& e = c.nodeMap[c.nodeMapCount++];
    copyText(e.instance, sizeof(e.instance), a.instance);
    copyText(e.name, sizeof(e.name), a.name);
  }

  c.warnPct = WARN_PCT;
  c.critPct = CRIT_PCT;
  c.tempWarnC = TEMP_WARN_C;
  c.tempCritC = TEMP_CRIT_C;
  c.tempBarMaxC = TEMP_BAR_MAX_C;

  c.rotation = DISPLAY_ROTATION;
  c.backlight = BACKLIGHT_LEVEL;
  copyText(c.promptUser, sizeof(c.promptUser), PROMPT_USER);
  copyText(c.promptHost, sizeof(c.promptHost), PROMPT_HOST);
  snprintf(c.accent, sizeof(c.accent), "#%06lx", (unsigned long)(ACCENT_COLOR & 0xFFFFFF));

  c.nightMode = NIGHT_MODE;
  c.nightStart = NIGHT_START_HOUR;
  c.nightEnd = NIGHT_END_HOUR;
  c.nightWakeMin = (uint16_t)(NIGHT_WAKE_MS / 60000UL);
  c.nightSaver = NIGHT_SAVER;
  c.nightBacklight = NIGHT_BACKLIGHT_LEVEL;
}

String trimmed(const char* s) {
  String t(s ? s : "");
  t.trim();
  return t;
}

// "192.168.1.10:9100=router, 192.168.1.21:9100=pve-01"
bool parseNodeMap(const char* text, Config& c, String& err) {
  char why[160];
  if (logic::parseNodeMap(text, c.nodeMap, MAX_NODES, c.nodeMapCount, why, sizeof(why))) return true;
  err = why;
  return false;
}

bool parseBool(const String& s, bool& out) {
  String t = s;
  t.toLowerCase();
  if (t == "1" || t == "true" || t == "on" || t == "yes") { out = true; return true; }
  if (t == "0" || t == "false" || t == "off" || t == "no") { out = false; return true; }
  return false;
}

// "#c0ff00", "C0FF00" or "0xc0ff00" -> "#c0ff00"
bool parseColor(const String& v, char* out, size_t size, String& err) {
  if (logic::parseColor(v.c_str(), out, size)) return true;
  err = "expected a colour like #c0ff00";
  return false;
}

// Parse `text` into the field of `c`. Returns false (and why) if invalid.
bool apply(const Def& d, const char* text, Config& c, String& err) {
  uint8_t* p = reinterpret_cast<uint8_t*>(&c) + d.off;
  const String v = trimmed(text);
  switch (d.f.type) {
    case Type::NodeMap:
      return parseNodeMap(v.c_str(), c, err);

    case Type::Ip:
      if (v.length()) {
        IPAddress ip;
        if (!ip.fromString(v)) {
          err = "not an IPv4 address: " + v;
          return false;
        }
      }
      // stored as text, like Text:
      // fall through
    case Type::Text:
    case Type::Secret:
      if (strcmp(d.f.key, "accent") == 0) return parseColor(v, reinterpret_cast<char*>(p), d.size, err);
      if (strcmp(d.f.key, "prom_host") == 0 && (v.indexOf(':') >= 0 || v.indexOf('/') >= 0)) {
        err = "only the IP or name, without http:// or :port (the port is prom_port)";
        return false;
      }
      if (v.length() >= d.size) {
        err = "too long (max " + String((int)d.size - 1) + " characters)";
        return false;
      }
      if (strcmp(d.f.key, "ota_pass") == 0 && v.length() && v.length() < OTA_PASS_MIN) {
        err = "too short (at least " + String(OTA_PASS_MIN) + " characters)";
        return false;
      }
      copyText(reinterpret_cast<char*>(p), d.size, v.c_str());
      return true;

    case Type::Bool: {
      bool b;
      if (!parseBool(v, b)) {
        err = "expected on/off";
        return false;
      }
      *reinterpret_cast<bool*>(p) = b;
      return true;
    }

    case Type::Number: {
      char* end = nullptr;
      const long n = strtol(v.c_str(), &end, 10);
      if (!v.length() || *end) {
        err = "not a number: " + v;
        return false;
      }
      if (n < d.min || n > d.max) {
        err = "must be " + String(d.min) + ".." + String(d.max);
        return false;
      }
      if (strcmp(d.f.key, "rotation") == 0 && n != 1 && n != 3) {
        err = "must be 1 or 3";
        return false;
      }
      if (d.size == 1) *p = (uint8_t)n;
      else *reinterpret_cast<uint16_t*>(p) = (uint16_t)n;
      return true;
    }
  }
  return false;
}

String rawText(const Def& d, const Config& c) {
  const uint8_t* p = reinterpret_cast<const uint8_t*>(&c) + d.off;
  switch (d.f.type) {
    case Type::NodeMap: {
      String s;
      for (int i = 0; i < c.nodeMapCount; i++) {
        if (i) s += ",";
        s += c.nodeMap[i].instance;
        s += "=";
        s += c.nodeMap[i].name;
      }
      return s;
    }
    case Type::Bool:
      return *reinterpret_cast<const bool*>(p) ? "on" : "off";
    case Type::Number:
      return String(d.size == 1 ? (unsigned)*p : (unsigned)*reinterpret_cast<const uint16_t*>(p));
    default:
      return String(reinterpret_cast<const char*>(p));
  }
}

}  // namespace

namespace cfg_store {

void begin() {
  setDefaults(cfg);
  memset(s_saved, 0, sizeof(s_saved));
  memset(s_pending, 0, sizeof(s_pending));
  Preferences prefs;
  if (!prefs.begin(NVS_NAMESPACE, true)) {       // fails if nothing was ever saved
    LOGF("[cfg] no saved settings, using build defaults\n");
    return;
  }
  int n = 0;
  for (size_t i = 0; i < DEF_COUNT; i++) {
    if (!prefs.isKey(DEFS[i].f.key)) continue;
    const String v = prefs.getString(DEFS[i].f.key);
    String err;
    if (apply(DEFS[i], v.c_str(), cfg, err)) {
      s_saved[i] = true;
      n++;
    } else {
      LOGF("[cfg] ignoring saved %s: %s\n", DEFS[i].f.key, err.c_str());
    }
  }
  prefs.end();
  LOGF("[cfg] %d saved setting(s) applied\n", n);
}

size_t count() { return DEF_COUNT; }
const Field& field(size_t i) { return DEFS[i].f; }

int indexOf(const char* key) {
  for (size_t i = 0; i < DEF_COUNT; i++) {
    if (strcmp(DEFS[i].f.key, key) == 0) return (int)i;
  }
  return -1;
}

String valueText(size_t i) {
  if (DEFS[i].f.type == Type::Secret) return rawText(DEFS[i], cfg).length() ? "********" : "";
  return rawText(DEFS[i], cfg);
}

bool isSaved(size_t i) { return s_saved[i]; }
bool isPending(size_t i) { return s_pending[i]; }

bool check(const char* key, const char* value, String& err) {
  const int i = indexOf(key);
  if (i < 0) {
    err = String("unknown setting: ") + key;
    return false;
  }
  s_scratch = cfg;
  return apply(DEFS[i], value, s_scratch, err);
}

void limits(size_t i, long& lo, long& hi) {
  const Def& d = DEFS[i];
  if (d.f.type == Type::Number || d.f.type == Type::Bool) {
    lo = d.min;
    hi = d.max;
  } else {
    lo = 0;
    hi = d.size ? (long)d.size - 1 : 0;
  }
}

bool set(const char* key, const char* value, String& err) {
  if (!check(key, value, err)) return false;
  const int i = indexOf(key);
  Preferences prefs;
  if (!prefs.begin(NVS_NAMESPACE, false)) {
    err = "cannot open flash storage";
    return false;
  }
  // Store the normalised form (trimmed, numbers without leading zeros, ...)
  const bool ok = prefs.putString(key, rawText(DEFS[i], s_scratch)) > 0 || rawText(DEFS[i], s_scratch).length() == 0;
  prefs.end();
  if (!ok) {
    err = "writing flash failed";
    return false;
  }
  s_saved[i] = true;
  s_pending[i] = true;
  return true;
}

bool unset(const char* key) {
  const int i = indexOf(key);
  if (i < 0) return false;
  Preferences prefs;
  if (!prefs.begin(NVS_NAMESPACE, false)) return false;
  if (prefs.isKey(key)) prefs.remove(key);
  prefs.end();
  s_saved[i] = false;
  s_pending[i] = true;
  return true;
}

void resetAll() {
  Preferences prefs;
  if (prefs.begin(NVS_NAMESPACE, false)) {
    prefs.clear();
    prefs.end();
  }
  for (size_t i = 0; i < DEF_COUNT; i++) {
    if (s_saved[i]) s_pending[i] = true;
    s_saved[i] = false;
  }
}

uint8_t upperButtonPin() { return cfg.rotation == 3 ? BUTTON_LOWER_PIN : BUTTON_UPPER_PIN; }
uint8_t lowerButtonPin() { return cfg.rotation == 3 ? BUTTON_UPPER_PIN : BUTTON_LOWER_PIN; }

}  // namespace cfg_store
