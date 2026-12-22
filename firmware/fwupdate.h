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
// A new firmware has to prove itself: it counts as good once it has been on
// Wi-Fi for UPDATE_CONFIRM_MS. If it crashes before that, or does not get on
// Wi-Fi within UPDATE_GIVE_UP_MS, the bootloader starts the old one again.
#pragma once
#include <Arduino.h>

namespace fwupdate {
void begin();          // early in setup(): is this a new firmware on probation?
void loop();           // call every loop(): confirms a new firmware, runs an install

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
void markGood();       // before a restart someone asked for: a new firmware that got
                       // this far works (else that restart would undo the update)

bool enabled();        // UPDATE_URL set
bool onProbation();    // new firmware, not confirmed yet
const char* lastError();    // last install that failed before the restart, "" = none
const char* rolledBack();   // version that was installed but did not work out, "" = none
}
