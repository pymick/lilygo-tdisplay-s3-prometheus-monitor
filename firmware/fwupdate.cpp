#include "fwupdate.h"
#include <memory>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Update.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <esp_ota_ops.h>
#include "settings.h"
#include "cfg.h"
#include "net.h"
#include "portal.h"
#include "improv.h"
#include "prometheus.h"
#include "ui.h"
#include "webcfg.h"
#include "update_roots.h"
#include "update_keys.h"
#include "logic/sig.h"
#include "logic/text.h"
#include "logic/trial.h"

// The core marks a new firmware as good right at boot unless this says
// "later". Then fwupdate::loop() decides (see fwupdate.h).
extern "C" bool verifyRollbackLater() { return true; }

namespace {

using Step = logic::Trial::Step;

volatile bool s_probation = false; // new firmware, not confirmed yet (read by watchTask too)
volatile uint32_t s_beat = 0;      // millis() of the last loop(), for watchTask
logic::Trial s_trial;              // what the new firmware still has to show
char s_rolledBack[24] = "";
char s_lastErr[96] = "";

// What the last check() found; install() only ever uses this
struct Found {
  bool newer = false;
  char version[24] = "";
  char file[48] = "";
  char md5[33] = "";
  char sha256[65] = "";            // signed: the download must hash to this
  uint32_t size = 0;
  uint32_t at = 0;
} s_found;
uint32_t s_installAt = 0;          // install at this millis() (0 = no)

const uint32_t FOUND_VALID_MS = 15UL * 60UL * 1000UL;
const char* const CMD = "update --from github";   // the progress screen's command line

// NVS "fwupd", from just before the switch until the new firmware is kept or
// given up:
//   "try"  the version being installed from GitHub (only that path writes
//          it). Still there at boot, but this firmware is a different one:
//          the new one did not work out.
//   "prom" Prometheus answered when the switch was made. Only then does the
//          new firmware have to get an answer too: a Prometheus that was down
//          anyway is not its fault.
void saveState(const char* tryVersion) {
  Preferences p;
  if (!p.begin("fwupd", false)) return;
  if (tryVersion && *tryVersion) p.putString("try", tryVersion);
  else if (p.isKey("try")) p.remove("try");
  p.putBool("prom", prom::online());
  p.end();
}

void clearState() {
  Preferences p;
  if (!p.begin("fwupd", false)) return;
  if (p.isKey("try")) p.remove("try");
  if (p.isKey("prom")) p.remove("prom");
  p.end();
}

struct State {
  String tried;        // "" = not installed from GitHub
  bool hasProm = false;
  bool prom = false;
};

State loadState() {
  State s;
  Preferences p;
  if (!p.begin("fwupd", false)) return s;
  if (p.isKey("try")) s.tried = p.getString("try", "");
  s.hasProm = p.isKey("prom");
  s.prom = s.hasProm && p.getBool("prom", false);
  p.end();
  return s;
}

void confirm() {
  if (!s_probation) return;
  s_probation = false;
  esp_ota_mark_app_valid_cancel_rollback();
  clearState();
  const logic::TrialRules& r = s_trial.rules();
  LOGF("[update] firmware %s kept: on Wi-Fi%s%s\n", FW_VERSION, r.needProm ? ", Prometheus answered" : "",
       r.needCheck ? ", update check worked" : "");
}

void giveUp() {
  char missing[64] = "";
  if (!s_trial.wifiShown()) strlcat(missing, ", Wi-Fi", sizeof(missing));
  if (!s_trial.promShown()) strlcat(missing, ", an answer from Prometheus", sizeof(missing));
  if (!s_trial.checkShown()) strlcat(missing, ", a working update check", sizeof(missing));
  LOGF("[update] new firmware still without %s after %lu s: going back to the old one\n",
       missing[0] ? missing + 2 : "steady Wi-Fi", (unsigned long)(UPDATE_GIVE_UP_MS / 1000));
  delay(100);
  esp_ota_mark_app_invalid_rollback_and_reboot();
}

// While on trial: if loop() stands still (a hang, a deadlock), nothing in
// loop() can give up, so this task does. The settings page and the update
// check bump s_beat while they block. Ends once the firmware is kept.
void watchTask(void*) {
  while (s_probation) {
    const uint32_t beat = s_beat;
    if (millis() - beat >= UPDATE_HANG_MS) {
      LOGF("[update] new firmware stood still for %lu s: going back to the old one\n",
           (unsigned long)(UPDATE_HANG_MS / 1000));
      delay(100);
      esp_ota_mark_app_invalid_rollback_and_reboot();
    }
    vTaskDelay(pdMS_TO_TICKS(1000));
  }
  vTaskDelete(nullptr);
}

bool isHttps(const char* url) { return strncmp(url, "https://", 8) == 0; }

// A client for UPDATE_URL: HTTPS checked against update_roots.h. (Plain http
// only if a test build points UPDATE_URL at a local server.)
std::unique_ptr<WiFiClient> makeClient() {
  if (isHttps(UPDATE_URL)) {
    auto* c = new WiFiClientSecure();
    c->setCACert(UPDATE_ROOTS);
    c->setHandshakeTimeout(15);    // seconds (default 120): a check stays well under UPDATE_HANG_MS
    return std::unique_ptr<WiFiClient>(c);
  }
  return std::unique_ptr<WiFiClient>(new WiFiClient());
}

void prepare(HTTPClient& http) {
  http.setConnectTimeout(10000);
  http.setTimeout(15000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setUserAgent("homelab-display/" FW_VERSION);
}

// firmware.bin lives next to update.json
String fileUrl(const char* file) {
  String base = UPDATE_URL;
  return base.substring(0, base.lastIndexOf('/') + 1) + file;
}

bool plainName(const char* s) {
  if (!*s) return false;
  for (; *s; s++)
    if (!isalnum((unsigned char)*s) && *s != '.' && *s != '-' && *s != '_') return false;
  return true;
}

bool isMd5(const char* s) {
  if (strlen(s) != 32) return false;
  for (; *s; s++)
    if (!isxdigit((unsigned char)*s)) return false;
  return true;
}

void fail(const char* msg) {
  strlcpy(s_lastErr, msg, sizeof(s_lastErr));
  clearState();
  LOGF("[update] failed: %s\n", msg);
  ui::otaScreen(-1, msg, CMD);
  delay(4000);                     // long enough to read; the loop redraws afterwards
}

// Blocks for the download (about a minute): the screen shows the progress,
// nothing else needs the loop meanwhile. Restarts on success.
void runInstall() {
  char msg[48];
  snprintf(msg, sizeof(msg), "Downloading %s", s_found.version);
  LOGF("[update] installing %s from %s\n", s_found.version, fileUrl(s_found.file).c_str());
  ui::otaScreen(0, msg, CMD);
  s_lastErr[0] = '\0';
  if (!logic::isSha256Hex(s_found.sha256)) return fail("Check for updates first");   // a check failed meanwhile

  auto client = makeClient();
  HTTPClient http;
  prepare(http);
  if (!http.begin(*client, fileUrl(s_found.file))) return fail("Bad update address");
  const int code = http.GET();
  if (code != 200) {
    char e[48];
    if (code < 0) snprintf(e, sizeof(e), "No connection to GitHub (%d)", code);
    else snprintf(e, sizeof(e), "GitHub answered %d", code);
    http.end();
    return fail(e);
  }
  const int len = http.getSize();
  if (len <= 0 || (uint32_t)len != s_found.size) {
    http.end();
    return fail("Download has the wrong size, try again later");
  }
  if (!Update.begin(len)) {
    http.end();
    return fail(Update.errorString());
  }
  Update.setMD5(s_found.md5);
  saveState(s_found.version);

  static uint8_t buf[4096];
  logic::Sha256 hash;
  WiFiClient* in = http.getStreamPtr();
  size_t done = 0;
  uint32_t lastData = millis();
  while (done < (size_t)len) {
    const size_t avail = in->available();
    if (!avail) {
      if (millis() - lastData > 20000) {
        Update.abort();
        http.end();
        return fail("Download stalled");
      }
      delay(2);
      continue;
    }
    const int n = in->readBytes(buf, avail < sizeof(buf) ? avail : sizeof(buf));
    if (n <= 0) continue;
    if (Update.write(buf, n) != (size_t)n) {
      Update.abort();
      http.end();
      return fail(Update.errorString());
    }
    hash.add(buf, n);
    done += n;
    lastData = millis();
    ui::otaScreen((int)((uint64_t)done * 100 / len), msg, CMD);
  }
  http.end();
  // The signed hash, checked before Update.end() switches to the new firmware:
  // on a mismatch the display stays on this one.
  char got[65];
  hash.hex(got);
  if (strcmp(got, s_found.sha256) != 0) {
    Update.abort();
    LOGF("[update] SHA-256 %s, expected %s\n", got, s_found.sha256);
    return fail("Download damaged (SHA-256), try again");
  }
  if (!Update.end()) {             // also checks the MD5
    const bool md5 = Update.getError() == UPDATE_ERROR_MD5;
    return fail(md5 ? "Download damaged (MD5), try again" : Update.errorString());
  }
  LOGF("[update] %s written, restarting\n", s_found.version);
  ui::otaScreen(100, "Done - restarting", CMD);
  webcfg::restartKeepingPage();    // the phone carries on with the new firmware
}

}  // namespace

namespace fwupdate {

void begin() {
  const esp_partition_t* run = esp_ota_get_running_partition();
  esp_ota_img_states_t st;
  s_probation = run && esp_ota_get_state_partition(run, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY;
  const State saved = loadState();
  if (s_probation) {
    // What worked before the switch has to work now. Installed from GitHub:
    // it must still reach GitHub, or it could never be updated again.
    logic::TrialRules r;
    r.needCheck = saved.tried.length() > 0 && enabled();
    r.needProm = cfg.promHost[0] && (!saved.hasProm || saved.prom);   // not known (older firmware): yes
    r.confirmMs = UPDATE_CONFIRM_MS;
    r.giveUpMs = UPDATE_GIVE_UP_MS;
    s_trial = logic::Trial(r);
    s_beat = millis();
    if (xTaskCreatePinnedToCore(watchTask, "trial", 4096, nullptr, 1, nullptr, 0) != pdPASS)
      LOGF("[update] no task to watch loop(): a hang is only caught by a power cycle\n");
    LOGF("[update] new firmware on trial: kept after %lu s on Wi-Fi%s%s; else back to the old one "
         "after %lu s, or when loop() stands still for %lu s\n",
         (unsigned long)(UPDATE_CONFIRM_MS / 1000), r.needProm ? ", an answer from Prometheus" : "",
         r.needCheck ? ", a working update check" : "", (unsigned long)(UPDATE_GIVE_UP_MS / 1000),
         (unsigned long)(UPDATE_HANG_MS / 1000));
    return;
  }
  if (saved.tried.length() && saved.tried != FW_VERSION) {
    strlcpy(s_rolledBack, saved.tried.c_str(), sizeof(s_rolledBack));
    LOGF("[update] %s did not work out, back on %s\n", s_rolledBack, FW_VERSION);
  }
  if (saved.tried.length() || saved.hasProm) clearState();
}

void loop() {
  const uint32_t now = millis();
  s_beat = now;
  if (s_installAt && (int32_t)(now - s_installAt) >= 0) {
    s_installAt = 0;
    runInstall();
  }
  if (!s_probation) return;
  // Someone setting up Wi-Fi (a hotspot they opened, or over USB) stops the
  // clock. A hotspot that opened because the Wi-Fi settings are gone doesn't.
  const bool paused = portal::openedByUser() || improv::busy();
  switch (s_trial.step(now, net::connected(), prom::online(), paused)) {
    case Step::Confirm:
      confirm();
      break;
    case Step::RunCheck: {
      LOGF("[update] trial: checking for updates\n");
      const Latest l = check();    // tells s_trial; blocks 1-5 s, at most once a minute
      if (!l.ok) LOGF("[update] trial: %s, trying again in a minute\n", l.err.c_str());
      break;
    }
    case Step::GiveUp:
      giveUp();
      break;
    case Step::Wait:
      break;
  }
}

void beforeRestart() {
  if (s_probation) LOGF("[update] restart before %s was kept: the old firmware starts again\n", FW_VERSION);
}

void recordWhatWorks() { saveState(nullptr); }

bool enabled() { return UPDATE_URL[0] != '\0'; }
bool onProbation() { return s_probation; }

Latest check() {
  Latest r;
  if (!enabled()) {
    r.err = "Updates are off in this build";
    return r;
  }
  if (!net::connected()) {
    r.err = "Not on Wi-Fi";
    return r;
  }
  s_found = Found();               // install() only after a check that worked
  s_beat = millis();               // blocks the loop: tell watchTask (also from the settings page)
  auto client = makeClient();
  HTTPClient http;
  prepare(http);
  if (!http.begin(*client, UPDATE_URL)) {
    r.err = "Bad update address";
    return r;
  }
  const int code = http.GET();
  if (code != 200) {
    if (code == 404) r.err = "No update information on GitHub yet";
    else if (code < 0) r.err = "Could not reach GitHub (" + String(code) + ")";
    else r.err = "GitHub answered " + String(code);
    http.end();
    LOGF("[update] check: %s\n", r.err.c_str());
    return r;
  }
  if (http.getSize() > 2048) {
    http.end();
    r.err = "Update information too large";
    return r;
  }
  s_beat = millis();               // connect + TLS + headers: up to 40 s, the body up to 15 s
  const String body = http.getString();
  http.end();

  JsonDocument doc;
  if (deserializeJson(doc, body)) {
    r.err = "Update information unreadable";
    return r;
  }
  const char* version = doc["version"] | "";
  const char* file = doc["file"] | "";
  const char* md5 = doc["md5"] | "";
  const char* sha256 = doc["sha256"] | "";
  const char* sig = doc["sig"] | "";
  const uint32_t size = doc["size"] | 0;
  char text[192];
  if (!*version || strlen(version) >= sizeof(s_found.version) || !plainName(file) ||
      strlen(file) >= sizeof(s_found.file) || !isMd5(md5) || size < 100000 || size > 3UL * 1024 * 1024 ||
      !logic::signedText(text, sizeof(text), version, file, size, sha256)) {
    r.err = *sig ? "Update information incomplete" : "Update information is not signed";
    return r;
  }
  // Signed offline with one of the keys in update_keys.h: whoever can change
  // the page still can't make this display install anything.
  if (!logic::sigValid(text, sig, UPDATE_KEYS, UPDATE_KEY_COUNT)) {
    r.err = *sig ? "Update information has a wrong signature" : "Update information is not signed";
    LOGF("[update] check: %s\n", r.err.c_str());
    return r;
  }
  r.ok = true;
  r.version = version;
  // not signed: only ever a link into GitHub
  const char* notes = doc["notes"] | "";
  if (strncmp(notes, "https://github.com/", 19) == 0) r.notes = notes;
  r.size = size;
  r.newer = logic::compareVersions(version, FW_VERSION) > 0;

  s_found.newer = r.newer;
  strlcpy(s_found.version, version, sizeof(s_found.version));
  strlcpy(s_found.file, file, sizeof(s_found.file));
  strlcpy(s_found.md5, md5, sizeof(s_found.md5));
  strlcpy(s_found.sha256, sha256, sizeof(s_found.sha256));
  s_found.size = size;
  s_found.at = millis();
  if (s_probation) s_trial.checkDone(true);   // this firmware can still be updated
  LOGF("[update] check: latest %s (signature good), this is %s\n", version, FW_VERSION);
  return r;
}

bool install(String& err) {
  // On top of a firmware that isn't kept yet, the bootloader would have no
  // good one left to go back to
  if (s_probation) {
    err = "The new firmware is still on trial, try again in a minute";
    return false;
  }
  if (!s_found.newer || !s_found.at || millis() - s_found.at > FOUND_VALID_MS) {
    err = "Check for updates first";
    return false;
  }
  if (s_installAt) {
    err = "Already installing";
    return false;
  }
  s_rolledBack[0] = '\0';          // old news once a new install starts
  s_installAt = millis() + 500;    // let the answer reach the phone first
  if (!s_installAt) s_installAt = 1;
  return true;
}

const char* lastError() { return s_lastErr; }
const char* rolledBack() { return s_rolledBack; }

}  // namespace fwupdate
