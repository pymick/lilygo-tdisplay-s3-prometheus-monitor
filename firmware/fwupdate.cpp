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
#include "net.h"
#include "portal.h"
#include "improv.h"
#include "ui.h"
#include "webcfg.h"
#include "update_roots.h"
#include "update_keys.h"
#include "logic/sig.h"
#include "logic/text.h"

// The core marks a new firmware as good right at boot unless this says
// "later". Then fwupdate::loop() decides (see fwupdate.h).
extern "C" bool verifyRollbackLater() { return true; }

namespace {

bool s_probation = false;          // new firmware, not confirmed yet
uint32_t s_onWifiSince = 0;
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

// The NVS key "try" holds the version being installed, from the download
// until the new firmware is confirmed. Still there at boot, but the firmware
// running is a different one: the new one did not work out.
void setTry(const char* v) {
  Preferences p;
  if (!p.begin("fwupd", false)) return;
  if (v && *v) p.putString("try", v);
  else if (p.isKey("try")) p.remove("try");
  p.end();
}

String getTry() {
  Preferences p;
  if (!p.begin("fwupd", false)) return "";
  const String v = p.isKey("try") ? p.getString("try", "") : "";
  p.end();
  return v;
}

void confirm(const char* why) {
  if (!s_probation) return;
  s_probation = false;
  esp_ota_mark_app_valid_cancel_rollback();
  setTry(nullptr);
  LOGF("[update] firmware %s confirmed (%s)\n", FW_VERSION, why);
}

bool isHttps(const char* url) { return strncmp(url, "https://", 8) == 0; }

// A client for UPDATE_URL: HTTPS checked against update_roots.h. (Plain http
// only if a test build points UPDATE_URL at a local server.)
std::unique_ptr<WiFiClient> makeClient() {
  if (isHttps(UPDATE_URL)) {
    auto* c = new WiFiClientSecure();
    c->setCACert(UPDATE_ROOTS);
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
  setTry(nullptr);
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
  setTry(s_found.version);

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
  const String tried = getTry();
  if (s_probation) {
    LOGF("[update] new firmware: counts as good after %lu s on Wi-Fi\n", (unsigned long)(UPDATE_CONFIRM_MS / 1000));
  } else if (tried.length()) {
    if (tried != FW_VERSION) {
      strlcpy(s_rolledBack, tried.c_str(), sizeof(s_rolledBack));
      LOGF("[update] %s did not work out, back on %s\n", s_rolledBack, FW_VERSION);
    }
    setTry(nullptr);
  }
}

void loop() {
  const uint32_t now = millis();
  if (s_installAt && (int32_t)(now - s_installAt) >= 0) {
    s_installAt = 0;
    runInstall();
  }
  if (!s_probation) return;
  if (net::connected()) {
    if (!s_onWifiSince) s_onWifiSince = now ? now : 1;
    if (now - s_onWifiSince >= UPDATE_CONFIRM_MS) confirm("on Wi-Fi");
  } else {
    s_onWifiSince = 0;
  }
  // No Wi-Fi for minutes after an update over Wi-Fi: most likely the new
  // firmware's fault. (Not while someone is setting Wi-Fi up.)
  if (s_probation && now >= UPDATE_GIVE_UP_MS && !portal::active() && !improv::busy()) {
    LOGF("[update] new firmware did not get on Wi-Fi, going back to the old one\n");
    delay(100);
    esp_ota_mark_app_invalid_rollback_and_reboot();
  }
}

void markGood() { confirm("restart by hand"); }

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
  LOGF("[update] check: latest %s (signature good), this is %s\n", version, FW_VERSION);
  return r;
}

bool install(String& err) {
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
