#include "improv.h"
#include <WiFi.h>
#include "settings.h"
#include "cfg.h"
#include "net.h"
#include "portal.h"
#include "webcfg.h"
#include "logic/improv_proto.h"

namespace {

// Packets are found and checked in logic/improv_proto.*. Outgoing ones end
// with '\n' (as ESPHome does: keeps the serial log readable).
using namespace improv_proto;
enum : uint8_t { STATE_READY = 0x02, STATE_PROVISIONING = 0x03, STATE_PROVISIONED = 0x04 };
enum : uint8_t { ERR_NONE = 0x00, ERR_INVALID = 0x01, ERR_UNKNOWN_CMD = 0x02, ERR_NO_CONNECT = 0x03 };

const char HEADER[] = "IMPROV";
const uint32_t JOIN_TIMEOUT_MS = 20000;   // ESP Web Tools waits longer than this

Framer s_frame;                           // the incoming packet

bool s_joining = false;
uint32_t s_joinAt = 0;
char s_ssid[33];
char s_pass[65];
bool s_scanning = false;

// ---- sending -------------------------------------------------------------------

void send(uint8_t type, const uint8_t* data, uint8_t len) {
  uint8_t p[9 + 255 + 2];
  memcpy(p, HEADER, 6);
  p[6] = VERSION;
  p[7] = type;
  p[8] = len;
  memcpy(p + 9, data, len);
  uint8_t sum = 0;
  for (size_t i = 0; i < 9u + len; i++) sum += p[i];
  p[9 + len] = sum;
  p[10 + len] = '\n';
  Serial.write(p, 11 + len);   // one write: log lines from the other task can't cut into it
}

void sendState(uint8_t s) { send(TYPE_STATE, &s, 1); }
void sendError(uint8_t e) { send(TYPE_ERROR, &e, 1); }

// RPC result: the command it answers, data length, then strings (length + bytes)
void sendResult(uint8_t cmd, const char* const* strs, int count) {
  uint8_t d[255];
  size_t p = 2;
  for (int i = 0; i < count; i++) {
    const size_t l = strlen(strs[i]);
    if (l > 255 || p + 1 + l > sizeof(d)) break;
    d[p++] = (uint8_t)l;
    memcpy(d + p, strs[i], l);
    p += l;
  }
  d[0] = cmd;
  d[1] = (uint8_t)(p - 2);
  send(TYPE_RESULT, d, (uint8_t)p);
}

// The settings page, opened for this: being plugged in by USB is as good as
// a button press on the display
void sendPageAddress(uint8_t cmd) {
  webcfg::unlock();
  char url[64];
  snprintf(url, sizeof(url), "http://%s", webcfg::address());
  const char* s[] = {url};
  sendResult(cmd, s, webcfg::address()[0] ? 1 : 0);
}

uint8_t currentState() {
  if (s_joining) return STATE_PROVISIONING;
  return net::connected() ? STATE_PROVISIONED : STATE_READY;
}

// ---- Wi-Fi -------------------------------------------------------------------

void startJoin() {
  LOGF("[improv] joining \"%s\"\n", s_ssid);
  sendState(STATE_PROVISIONING);
  portal::usbJoining(s_ssid);   // shown on the display, if the hotspot is open
  WiFi.disconnect();
  WiFi.begin(s_ssid, s_pass);
  s_joining = true;
  s_joinAt = millis();
}

void joined() {
  s_joining = false;
  String err;
  if (!cfg_store::set("wifi_ssid", s_ssid, err) || !cfg_store::set("wifi_pass", s_pass, err))
    LOGF("[improv] Wi-Fi not saved: %s\n", err.c_str());
  // cfg is otherwise fixed while running, but the Wi-Fi watchdog in net.cpp
  // must reconnect to the new network, not the old (or no) one
  strlcpy(cfg.wifiSsid, s_ssid, sizeof(cfg.wifiSsid));
  strlcpy(cfg.wifiPass, s_pass, sizeof(cfg.wifiPass));
  memset(s_pass, 0, sizeof(s_pass));
  LOGF("[improv] joined \"%s\", ip %s, saved\n", s_ssid, WiFi.localIP().toString().c_str());
  portal::close();              // first setup: the hotspot is no longer needed
  sendState(STATE_PROVISIONED);
  sendPageAddress(CMD_WIFI);
}

void joinFailed() {
  s_joining = false;
  memset(s_pass, 0, sizeof(s_pass));
  LOGF("[improv] could not join \"%s\"\n", s_ssid);
  WiFi.disconnect();
  if (portal::active()) portal::usbJoinFailed();            // the hotspot stays open
  else if (cfg.wifiSsid[0]) WiFi.begin(cfg.wifiSsid, cfg.wifiPass);   // back to the old network
  sendState(STATE_READY);
  sendError(ERR_NO_CONNECT);
}

// Networks in range, each name once (mesh systems and repeaters repeat it):
// only its strongest access point is listed
void sendScan(int n) {
  int sent = 0;
  for (int i = 0; i < n && sent < 20; i++) {
    const String ssid = WiFi.SSID(i);
    if (!ssid.length()) continue;
    bool stronger = false;
    for (int j = 0; j < n && !stronger; j++) {
      if (j == i || WiFi.SSID(j) != ssid) continue;
      stronger = WiFi.RSSI(j) > WiFi.RSSI(i) || (WiFi.RSSI(j) == WiFi.RSSI(i) && j < i);
    }
    if (stronger) continue;
    char rssi[8];
    snprintf(rssi, sizeof(rssi), "%d", (int)WiFi.RSSI(i));
    const char* s[] = {ssid.c_str(), rssi, WiFi.encryptionType(i) == WIFI_AUTH_OPEN ? "NO" : "YES"};
    sendResult(CMD_SCAN, s, 3);
    sent++;
  }
  sendResult(CMD_SCAN, nullptr, 0);   // empty result: end of the list
}

// ---- receiving -------------------------------------------------------------------

void handle(const uint8_t* p, size_t total) {
  uint8_t cmd = 0;
  const Result r = parse(p, total, cmd, s_ssid, s_pass);
  if (r == Result::Ignore) return;
  if (r == Result::Invalid) {
    sendError(ERR_INVALID);
    return;
  }
  sendError(ERR_NONE);
  if (r == Result::BadWifi) {
    sendError(ERR_INVALID);
    return;
  }

  switch (cmd) {
    case CMD_WIFI:                                  // s_ssid and s_pass are set
      startJoin();
      return;
    case CMD_STATE:
      sendState(currentState());
      if (currentState() == STATE_PROVISIONED) sendPageAddress(CMD_STATE);
      return;
    case CMD_INFO: {                                // firmware, version, chip, device name
      const char* s[] = {"Homelab Display", FW_VERSION, "ESP32-S3", cfg.hostname};
      sendResult(CMD_INFO, s, 4);
      return;
    }
    case CMD_SCAN: {
      const int r = WiFi.scanComplete();
      if (r == WIFI_SCAN_RUNNING || WiFi.scanNetworks(true) == WIFI_SCAN_RUNNING) {
        s_scanning = true;                          // results arrive in loop()
      } else {
        sendResult(CMD_SCAN, nullptr, 0);
      }
      return;
    }
    default:
      sendError(ERR_UNKNOWN_CMD);
  }
}

}  // namespace

namespace improv {

size_t feed(uint8_t c, uint8_t* pass) {
  size_t packet = 0;
  const size_t n = improv_proto::feed(s_frame, c, millis(), pass, packet);
  if (packet) handle(s_frame.rx, packet);
  return n;
}

void loop() {
  if (s_joining) {
    // the new network, not the old connection before it has dropped
    if (WiFi.status() == WL_CONNECTED && WiFi.SSID() == s_ssid && millis() - s_joinAt >= 500) joined();
    else if (millis() - s_joinAt >= JOIN_TIMEOUT_MS) joinFailed();
  }
  if (s_scanning) {
    const int n = WiFi.scanComplete();
    if (n >= 0) {
      s_scanning = false;
      sendScan(n);
    } else if (n == WIFI_SCAN_FAILED) {
      s_scanning = false;
      sendResult(CMD_SCAN, nullptr, 0);
    }
  }
}

bool busy() { return s_joining; }

}  // namespace improv
