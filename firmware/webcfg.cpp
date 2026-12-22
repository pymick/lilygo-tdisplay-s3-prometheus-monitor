#include "webcfg.h"
#include <WiFi.h>
#include <WebServer.h>
#include <ArduinoJson.h>
#include <esp_system.h>
#include <esp_heap_caps.h>
#include "settings.h"
#include "cfg.h"
#include "model.h"
#include "net.h"
#include "qr.h"
#include "tz_list.h"
#include "fwupdate.h"
#include "prometheus.h"
#include "webcfg_page.h"   // the page itself (HTML, CSS, JS in one string)

namespace {

WebServer* s_server = nullptr;   // only exists while the page is open
bool s_open = false;
uint32_t s_openedAt = 0, s_openFor = 0;
uint32_t s_restartAt = 0;        // Save: restart at this millis() (0 = no)
char s_key[8] = "";
char s_addr[48] = "";            // "192.168.1.50/?k=K7PX2M"
uint32_t s_addrIp = 0;           // the IP s_addr was made for
QrCode s_qr;
uint8_t s_badKeys = 0;           // requests with a wrong or no key since the page opened
bool s_lockSoon = false;         // close after the current request (not from inside it)
const uint8_t MAX_BAD_KEYS = 20; // then the page closes: a new key needs the display

// Kept in RTC memory across the restart after Save, so the page reopens with
// the same key and the phone simply carries on. Power loss clears it.
struct Carry {
  uint32_t magic;
  uint32_t leftMs;
  char key[8];
};
const uint32_t CARRY_MAGIC = 0x57454231;   // "WEB1"
RTC_NOINIT_ATTR Carry s_carry;
bool s_armed = false;            // s_carry kept up to date for a crash (new firmware on probation)

void arm() {
  s_carry.magic = CARRY_MAGIC;
  s_carry.leftMs = webcfg::openForMs();
  memcpy(s_carry.key, s_key, sizeof(s_key));
}

// Settings the page shows; the API refuses the others, for reading and saving.
// Wi-Fi and the static IP stay off it: a wrong value there cuts the page off
// (the hotspot and the serial console do those). ota_pass too: 15 minutes on
// the page must not turn into lasting firmware uploads (USB console only).
bool onPage(const char* key) {
  static const char* const HIDDEN[] = {"wifi_ssid", "wifi_pass", "static_ip", "gateway", "subnet", "dns",
                                       "ota_pass"};
  for (const char* h : HIDDEN)
    if (strcmp(key, h) == 0) return false;
  return cfg_store::indexOf(key) >= 0;
}

const char* typeName(cfg_store::Type t) {
  switch (t) {
    case cfg_store::Type::Number: return "num";
    case cfg_store::Type::Bool: return "bool";
    case cfg_store::Type::Secret: return "secret";
    case cfg_store::Type::Ip: return "ip";
    case cfg_store::Type::NodeMap: return "nodes";
    default: return "text";
  }
}

// 6 characters from 31 that can't be mixed up (no 0/O, 1/I/L): ~30 bits,
// far more than can be tried in 15 minutes against a microcontroller
void newKey() {
  static const char ABC[] = "ABCDEFGHJKMNPQRSTUVWXYZ23456789";
  for (int i = 0; i < 6; i++) s_key[i] = ABC[esp_random() % (sizeof(ABC) - 1)];
  s_key[6] = '\0';
}

void makeAddress() {
  const IPAddress ip = WiFi.localIP();
  s_addrIp = (uint32_t)ip;
  snprintf(s_addr, sizeof(s_addr), "%s/?k=%s", ip.toString().c_str(), s_key);
  char url[64];
  snprintf(url, sizeof(url), "http://%s", s_addr);
  s_qr.make(url);
  LOGF("[web] settings page: %s (open for %lu min)\n", url, (unsigned long)(webcfg::openForMs() / 60000));
}

// ---- requests ----------------------------------------------------------------

void noCache() { s_server->sendHeader("Cache-Control", "no-store"); }

// The page answers only to the address in the QR code: the IP (and
// <hostname>.local in builds with ArduinoOTA, which runs mDNS). Any other name
// is a web site that points its own name at the display (DNS rebinding) to
// reach it from your browser.
bool rightHost() {
  String host = s_server->hostHeader();
  const int colon = host.indexOf(':');
  if (colon >= 0) host.remove(colon);
  if (host == WiFi.localIP().toString()) return true;
#if ENABLE_ARDUINO_OTA
  if (host.equalsIgnoreCase(String(cfg.hostname) + ".local")) return true;
#endif
  LOGF("[web] refused a request for \"%.40s\"\n", host.c_str());
  noCache();
  s_server->send(421, "text/plain", "Open the settings page with the address shown on the display.");
  return false;
}

// Every API call carries the key from the QR code in the X-Key header. (A
// custom header also means another web site can't send these requests from
// your browser: the browser would have to ask first, and we never agree.)
// After MAX_BAD_KEYS wrong keys the page closes, so guessing gets nowhere. A
// tab left open from an earlier session costs one: the page stops at "closed".
bool authorized() {
  if (!rightHost()) return false;
  if (s_key[0] && s_server->header("X-Key") == s_key) return true;
  noCache();
  s_server->send(403, "application/json", "{\"error\":\"closed\"}");
  if (s_key[0] && !s_lockSoon && ++s_badKeys >= MAX_BAD_KEYS) {
    LOGF("[web] %u wrong keys, closing the settings page\n", (unsigned)MAX_BAD_KEYS);
    s_lockSoon = true;
  }
  return false;
}

void handlePage() {
  if (!rightHost()) return;
  noCache();
  s_server->sendHeader("Referrer-Policy", "no-referrer");   // links (release notes) don't get the key
  s_server->send_P(200, "text/html; charset=utf-8", WEBCFG_PAGE);
}

void handleState() {
  if (!authorized()) return;
  JsonDocument doc;
  doc["fw"] = FW_VERSION;
  doc["host"] = cfg.hostname;
  doc["left"] = webcfg::openForMs() / 1000;
  char accent0[8];                              // for the Default button
  snprintf(accent0, sizeof(accent0), "#%06lx", (unsigned long)(ACCENT_COLOR & 0xFFFFFF));
  doc["accent0"] = accent0;
  JsonObject sys = doc["sys"].to<JsonObject>();   // health, as in the hourly log line
  sys["up"] = millis() / 1000;
  sys["free"] = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  sys["block"] = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
  sys["low"] = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
  sys["prom"] = prom::largestResponse();
  if (fwupdate::enabled()) {
    JsonObject u = doc["update"].to<JsonObject>();
    u["err"] = fwupdate::lastError();          // last install failed before the restart
    u["back"] = fwupdate::rolledBack();        // installed, but did not work out
    u["trial"] = fwupdate::onProbation();      // new, not confirmed yet
  }

  JsonArray fields = doc["fields"].to<JsonArray>();
  for (size_t i = 0; i < cfg_store::count(); i++) {
    const cfg_store::Field& f = cfg_store::field(i);
    if (!onPage(f.key)) continue;
    JsonObject o = fields.add<JsonObject>();
    o["k"] = f.key;
    o["t"] = typeName(f.type);
    o["g"] = f.group;
    o["h"] = f.help;
    const String v = cfg_store::valueText(i);   // secrets come back masked
    if (f.type == cfg_store::Type::Secret) {
      o["v"] = "";
      o["set"] = v.length() > 0;                // the page only learns whether one is set
    } else {
      o["v"] = v;
    }
    long lo, hi;
    cfg_store::limits(i, lo, hi);
    o["lo"] = lo;
    o["hi"] = hi;
  }

  JsonArray nodes = doc["nodes"].to<JsonArray>();
  {
    ModelLock lock;
    const Model& m = model::m();
    for (int i = 0; i < m.count; i++) {
      const Node& n = m.nodes[i];
      JsonObject o = nodes.add<JsonObject>();
      o["i"] = n.instance;
      o["n"] = n.name;
      o["p"] = n.promCovered;                   // Prometheus knows it (comes back by itself)
      o["st"] = n.state == NodeState::Up ? 1 : n.state == NodeState::Down ? 2 : 0;
    }
  }

  JsonArray tz = doc["tz"].to<JsonArray>();
  for (int i = 0; i < TZ_COUNT; i++) {
    JsonArray e = tz.add<JsonArray>();
    e.add(TZ_LIST[i].name);
    e.add(TZ_LIST[i].posix);
  }

  String out;
  serializeJson(doc, out);
  noCache();
  s_server->send(200, "application/json", out);
}

// {"set": {"key": "value", ...}, "unset": ["key", ...]}
// Everything is checked first: either all of it is saved, or nothing.
void handleSave() {
  if (!authorized()) return;
  noCache();
  if (s_restartAt) {
    s_server->send(409, "application/json", "{\"error\":\"restarting\"}");
    return;
  }
  JsonDocument req;
  if (deserializeJson(req, s_server->arg("plain"))) {
    s_server->send(400, "application/json", "{\"error\":\"bad request\"}");
    return;
  }
  JsonObject set = req["set"];
  JsonArray unset = req["unset"];

  JsonDocument res;
  JsonObject errors = res["errors"].to<JsonObject>();
  for (JsonPair kv : set) {
    const char* key = kv.key().c_str();
    String err;
    if (!onPage(key)) errors[key] = "not a setting of this page";
    else if (!cfg_store::check(key, kv.value().as<String>().c_str(), err)) errors[key] = err;
  }
  for (JsonVariant k : unset) {
    if (!onPage(k.as<const char*>() ? k.as<const char*>() : "")) errors[k.as<String>()] = "not a setting of this page";
  }

  int changed = 0;
  if (errors.size() == 0) {
    for (JsonPair kv : set) {
      String err;
      if (cfg_store::set(kv.key().c_str(), kv.value().as<String>().c_str(), err)) {
        changed++;
        LOGF("[web] %s saved\n", kv.key().c_str());
      } else {
        errors[kv.key().c_str()] = err;     // flash trouble
      }
    }
    for (JsonVariant k : unset) {
      if (cfg_store::unset(k.as<const char*>())) changed++;
    }
  }
  res["ok"] = errors.size() == 0;
  res["restart"] = changed > 0;
  String out;
  serializeJson(res, out);
  s_server->send(errors.size() ? 400 : 200, "application/json", out);
  if (changed) {
    LOGF("[web] %d setting(s) saved, restarting to apply\n", changed);
    s_restartAt = millis() + 800;            // let the answer reach the phone
    if (!s_restartAt) s_restartAt = 1;
  }
}

// GET: is there a newer release? (The display asks GitHub, 1-5 s.)
void handleUpdateCheck() {
  if (!authorized()) return;
  noCache();
  const fwupdate::Latest l = fwupdate::check();
  JsonDocument res;
  res["ok"] = l.ok;
  res["current"] = FW_VERSION;
  if (l.ok) {
    res["latest"] = l.version;
    res["newer"] = l.newer;
    res["size"] = l.size;
    if (l.notes.length()) res["notes"] = l.notes;
  } else {
    res["error"] = l.err;
  }
  String out;
  serializeJson(res, out);
  s_server->send(200, "application/json", out);
}

// POST: install what the last check found. Nothing to choose: always the
// latest official release, from where UPDATE_URL says.
void handleUpdateInstall() {
  if (!authorized()) return;
  noCache();
  String err;
  if (s_restartAt) err = "Restarting";
  else fwupdate::install(err);
  JsonDocument res;
  res["ok"] = err.length() == 0;
  if (err.length()) res["error"] = err;
  else LOGF("[web] update requested\n");
  String out;
  serializeJson(res, out);
  s_server->send(200, "application/json", out);
}

void startServer() {
  static const char* HEADERS[] = {"X-Key"};
  s_server = new WebServer(80);
  s_server->collectHeaders(HEADERS, 1);
  s_server->on("/", HTTP_GET, handlePage);
  s_server->on("/api/state", HTTP_GET, handleState);
  s_server->on("/api/save", HTTP_POST, handleSave);
  s_server->on("/api/update", HTTP_GET, handleUpdateCheck);
  s_server->on("/api/update", HTTP_POST, handleUpdateInstall);
  s_server->on("/favicon.ico", HTTP_GET, []() { s_server->send(204); });
  s_server->onNotFound([]() { s_server->send(404, "text/plain", "not found"); });
  s_server->begin();
}

void stopServer() {
  if (!s_server) return;
  s_server->stop();
  delete s_server;
  s_server = nullptr;
}

}  // namespace

namespace webcfg {

void begin() {
  // After Save or an update: a software restart. After an update that crashed
  // and was rolled back (fwupdate.*): a crash, and the phone should still
  // hear about it.
  const esp_reset_reason_t why = esp_reset_reason();
  const bool crashed = why == ESP_RST_PANIC || why == ESP_RST_INT_WDT || why == ESP_RST_TASK_WDT || why == ESP_RST_WDT;
  const bool carried = s_carry.magic == CARRY_MAGIC && (why == ESP_RST_SW || (crashed && fwupdate::rolledBack()[0])) &&
                       s_carry.leftMs > 0 && s_carry.leftMs <= SETTINGS_OPEN_MS;
  if (carried) {
    memcpy(s_key, s_carry.key, sizeof(s_key));
    s_key[sizeof(s_key) - 1] = '\0';
    s_open = true;
    s_openedAt = millis();
    s_openFor = s_carry.leftMs;
    LOGF("[web] settings page stays open after the restart\n");
  }
  s_carry.magic = 0;   // used once
}

void unlock() {
  if (!s_open) {
    newKey();
    s_addr[0] = '\0';
    s_addrIp = 0;
    s_badKeys = 0;
    s_lockSoon = false;
  }
  s_open = true;
  s_openedAt = millis();
  s_openFor = SETTINGS_OPEN_MS;
  if (net::connected()) makeAddress();
}

void lock() {
  if (!s_open) return;
  stopServer();
  s_open = false;
  s_lockSoon = false;
  s_badKeys = 0;
  s_key[0] = '\0';
  s_addr[0] = '\0';
  s_addrIp = 0;
  s_qr.n = 0;
  LOGF("[web] settings page closed\n");
}

void loop() {
  // A new firmware may still crash and be rolled back: keep the page's key
  // where the old firmware will find it. Until it is confirmed.
  if (s_open && fwupdate::onProbation()) {
    arm();
    s_armed = true;
  } else if (s_armed) {
    s_carry.magic = 0;
    s_armed = false;
  }
  if (!s_open) return;
  const uint32_t now = millis();
  if (s_restartAt && (int32_t)(now - s_restartAt) >= 0) restartKeepingPage();
  if (now - s_openedAt >= s_openFor) {
    lock();
    return;
  }
  if (net::connected()) {
    if ((uint32_t)WiFi.localIP() != s_addrIp) makeAddress();   // first connect, or a new DHCP lease
    if (!s_server) startServer();
  }
  if (s_server) s_server->handleClient();
  if (s_lockSoon) lock();
}

void restartKeepingPage() {
  fwupdate::beforeRestart();
  if (s_open) arm();
  LOGF("[web] restarting\n");
  delay(100);
  ESP.restart();
}

bool isOpen() { return s_open; }

uint32_t openForMs() {
  if (!s_open) return 0;
  const uint32_t t = millis() - s_openedAt;
  return t >= s_openFor ? 0 : s_openFor - t;
}

const char* address() { return net::connected() ? s_addr : ""; }
int qrSize() { return net::connected() ? s_qr.n : 0; }
bool qrModule(int x, int y) { return s_qr.module(x, y); }

}  // namespace webcfg
