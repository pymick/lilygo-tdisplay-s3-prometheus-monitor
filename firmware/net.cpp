#include "net.h"
#include <WiFi.h>
#include "settings.h"
#if ENABLE_ARDUINO_OTA
#include <ArduinoOTA.h>
#endif
#include "cfg.h"
#include "prometheus.h"
#include "ui.h"
#include "portal.h"
#include "improv.h"
#include "fwupdate.h"

namespace {

bool s_wasConnected = false;
bool s_otaWanted = false;     // (re)start the OTA listener once the firmware is kept
bool s_everConnected = false;
volatile bool s_otaActive = false;
uint32_t s_lostAt = 0;        // millis() when the connection was lost (or boot)
uint32_t s_lastAttempt = 0;

void startWifi() {
  if (!cfg.wifiSsid[0]) return;                    // not set up yet
  WiFi.begin(cfg.wifiSsid, cfg.wifiPass);
}

#if ENABLE_ARDUINO_OTA
bool s_otaStarted = false;

// (Re)start the OTA listener. Restarted after every reconnect because mDNS
// stops answering when the interface goes down. Never without a password:
// ArduinoOTA would otherwise accept firmware from anyone on the network.
void startOta() {
  if (s_otaStarted) {
    ArduinoOTA.end();
    s_otaStarted = false;
  }
  if (strlen(cfg.otaPass) < OTA_PASS_MIN) {
    LOGF("[ota] ota_pass not set (at least %d characters), ArduinoOTA stays off\n", OTA_PASS_MIN);
    return;
  }
  ArduinoOTA.setHostname(cfg.hostname);
  ArduinoOTA.setPassword(cfg.otaPass);

  ArduinoOTA
      .onStart([]() {
        s_otaActive = true;
        prom::pause(true);            // free the network and CPU for the upload
        LOGF("[ota] start\n");
        ui::otaScreen(0, "Receiving firmware");
      })
      .onProgress([](unsigned int done, unsigned int total) {
        ui::otaScreen(total ? (int)((uint64_t)done * 100 / total) : 0, "Receiving firmware");
      })
      .onEnd([]() {
        fwupdate::recordWhatWorks();  // what the new firmware's trial asks for
        LOGF("[ota] done, rebooting\n");
        ui::otaScreen(100, "Done - rebooting");
      })
      .onError([](ota_error_t err) {
        LOGF("[ota] error %u\n", (unsigned)err);
        ui::otaScreen(-1, "Update failed");
        delay(2000);
        s_otaActive = false;
        prom::pause(false);
      });
  ArduinoOTA.begin();
  s_otaStarted = true;
  LOGF("[ota] listening as %s.local\n", cfg.hostname);
}
#else
void startOta() {}             // not in this build: nothing listens (ENABLE_ARDUINO_OTA)
#endif

void onConnected() {
  LOGF("[wifi] connected: ip %s  rssi %d dBm  channel %d  bssid %s\n",
       WiFi.localIP().toString().c_str(), WiFi.RSSI(), WiFi.channel(),
       WiFi.BSSIDstr().c_str());
  if (!s_everConnected) {
    s_everConnected = true;
    // Clock: NTP if the internet is reachable; Prometheus' timestamps otherwise
    // (the core keeps these pointers; cfg never changes while running)
    configTzTime(cfg.tz, cfg.ntp1, cfg.ntp2[0] ? cfg.ntp2 : nullptr);
  }
  s_otaWanted = true;              // see net::loop()
  prom::requestRefresh();          // fetch fresh data right away
}

}  // namespace

namespace net {

void begin() {
  WiFi.persistent(false);                          // don't wear flash with credentials
  WiFi.mode(WIFI_MODE_NULL);
  WiFi.setHostname(cfg.hostname);                  // must be set before STA starts (core 2.0.x)
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);                            // USB powered: favour low latency
  WiFi.setAutoReconnect(true);
  // Scan all channels and pick the strongest AP with our SSID (mesh/repeaters).
  // Only 2.4 GHz APs are visible to the ESP32, so a shared 2.4/5 GHz SSID works.
  WiFi.setScanMethod(WIFI_ALL_CHANNEL_SCAN);
  WiFi.setSortMethod(WIFI_CONNECT_AP_BY_SIGNAL);

  // Static IP only if address, gateway and subnet are all valid; else DHCP
  IPAddress ip, gw, sn, dns;
  if (cfg.staticIp[0] && ip.fromString(cfg.staticIp) && gw.fromString(cfg.gateway) &&
      sn.fromString(cfg.subnet)) {
    if (!dns.fromString(cfg.dns)) dns = gw;
    WiFi.config(ip, gw, sn, dns);
    LOGF("[wifi] static ip %s\n", cfg.staticIp);
  } else if (cfg.staticIp[0]) {
    LOGF("[wifi] static_ip needs gateway and subnet too, using DHCP\n");
  }

  s_lostAt = s_lastAttempt = millis();
  if (!cfg.wifiSsid[0]) {                          // first start: set up from a phone
    LOGF("[wifi] not set up yet, opening the setup hotspot\n");
    portal::start(false);
    return;
  }
  LOGF("[wifi] connecting to \"%s\" as %s\n", cfg.wifiSsid, cfg.hostname);
  startWifi();
}

void loop() {
  if (portal::active()) {                          // setup hotspot: it owns the Wi-Fi
    portal::loop();
    return;
  }
  if (improv::busy()) {                            // joining a network set over USB:
    s_wasConnected = false;                        // no retries now, and afterwards
    return;                                        // treat it as a fresh connection (OTA, mDNS)
  }
  const uint32_t now = millis();
  const bool up = WiFi.status() == WL_CONNECTED;

  if (up && !s_wasConnected) {
    s_wasConnected = true;
    onConnected();
  } else if (!up && s_wasConnected) {
    s_wasConnected = false;
    s_lostAt = s_lastAttempt = now;
    LOGF("[wifi] connection lost, reconnecting\n");
  }

  if (up) {
    // Not while a new firmware is on trial: an upload on top of it would
    // leave the bootloader no good firmware to go back to
    if (s_otaWanted && !fwupdate::onProbation()) {
      s_otaWanted = false;
      startOta();
    }
#if ENABLE_ARDUINO_OTA
    if (s_otaStarted) ArduinoOTA.handle();
#endif
    return;
  }
  if (!cfg.wifiSsid[0]) return;                    // not set up: nothing to retry

  // Watchdog on top of the driver's auto-reconnect: restart the attempt
  // periodically, and reboot as a last resort if Wi-Fi stays gone.
  if (now - s_lastAttempt >= WIFI_RETRY_INTERVAL_MS) {
    s_lastAttempt = now;
    LOGF("[wifi] retrying (status %d)\n", (int)WiFi.status());
    WiFi.disconnect();
    startWifi();
  }
  if (WIFI_REBOOT_AFTER_MS > 0 && now - s_lostAt >= WIFI_REBOOT_AFTER_MS) {
    LOGF("[wifi] no connection for too long, rebooting\n");
    delay(100);
    ESP.restart();
  }
}

bool connected() { return !portal::active() && WiFi.status() == WL_CONNECTED; }
bool everConnected() { return s_everConnected; }
uint32_t disconnectedForMs() { return connected() ? 0 : millis() - s_lostAt; }
bool otaActive() { return s_otaActive; }

}  // namespace net
