// Firmware updates from GitHub, started from the settings page (webcfg.*).
//
// The release workflow puts update.json next to the browser installer on
// GitHub Pages: the latest official release, its size, MD5 and SHA-256, and a
// signature over version, file name, size and SHA-256 (logic/sig.h), made
// offline with a key from update_keys.h. check() accepts it only with a valid
// signature; install() downloads firmware.bin from the same place into the
// other app slot, and switches to it only if it hashes to the signed SHA-256.
// Only HTTPS with the roots in update_roots.h, only the file update.json
// names, only from UPDATE_URL's folder: the page can ask for "the latest
// release", nothing else.
//
// A new firmware is on trial and has to show that it works (logic/trial.h):
// on Wi-Fi for UPDATE_CONFIRM_MS, Prometheus answered (if it did before the
// update), and an update check worked (if it came from GitHub: else it might
// never get another update). It runs that check itself. The bootloader starts
// the old firmware again if the new one crashes, hasn't shown all of it after
// UPDATE_GIVE_UP_MS (a hotspot the user opened stops that clock), or if its
// loop() stands still for UPDATE_HANG_MS (a task of its own watches). A
// restart during the trial also goes back: restarting proves nothing.
#pragma once
#include <Arduino.h>

namespace fwupdate {
void begin();          // early in setup(): is this a new firmware on trial?
void loop();           // call every loop(): runs the trial, runs an install

struct Latest {
  bool ok = false;     // false: err says why
  String version;      // "1.9.0"
  String notes;        // release notes URL, may be empty
  uint32_t size = 0;
  bool newer = false;  // newer than this firmware
  String err;
};
Latest check();        // asks GitHub (blocks 1-5 s)
bool install(String& err);  // after check() found a newer one: install it shortly
                            // (not during a trial)
void beforeRestart();  // logs that a restart during the trial goes back to the old firmware
void recordWhatWorks();     // before switching some other way (ArduinoOTA): what the
                            // new firmware's trial will ask for

bool enabled();        // UPDATE_URL set
bool onProbation();    // new firmware on trial, not kept yet
const char* lastError();    // last install that failed before the restart, "" = none
const char* rolledBack();   // version that was installed but did not work out, "" = none
}
