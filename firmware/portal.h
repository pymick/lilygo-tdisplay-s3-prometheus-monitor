// Setup hotspot ("captive portal") for the first setup and for moving to a
// new network. Uses WiFiManager (github.com/tzapu/WiFiManager).
//
// The display opens its own Wi-Fi network (WPA2, a new random password each
// time) and shows a QR code. Scanning it with a phone joins that network, and the phone opens the setup page by
// itself: pick your Wi-Fi, enter the Prometheus address and time zone,
// save. The values are stored in the settings (cfg) and the display restarts.
// Once a phone is on the hotspot, the QR code changes to the address of the
// setup page, for phones that do not open it by themselves.
//
// Opens automatically when no Wi-Fi is set up. Otherwise: hold the upper
// button for SETUP_HOLD_MS and pick "Hotspot" in the menu, or type
// "wifi-setup" in the serial console.
#pragma once
#include <Arduino.h>

namespace portal {

enum class Stage : uint8_t {
  Waiting,   // hotspot open, no phone on it: the QR code joins the hotspot
  Joined,    // a phone is on the hotspot: the QR code opens the setup page
  Joining,   // Save pressed: trying the chosen Wi-Fi (blocks up to 20 s)
  Failed,    // that did not work; the hotspot stays open for another try
  Saved,     // joined and saved, restarting in a moment
};

void start(bool withTimeout);   // open the hotspot; withTimeout: close after a while if unused
void loop();                    // call every loop() while active()
bool active();
bool openedByUser();            // from the menu or the console; not because Wi-Fi isn't set up
// Wi-Fi set over USB instead (Improv, improv.*): the display shows the
// attempt, and on success the hotspot closes without a restart.
void usbJoining(const char* ssid);
void usbJoinFailed();
void close();
Stage stage();
bool phoneOn();                 // a phone is connected to the hotspot
const char* apName();           // e.g. "HomelabDisplay-1A2B"
const char* apPass();           // its WPA2 password, new each time it opens
const char* ssid();             // the Wi-Fi chosen on the setup page (Joining, Failed)
uint32_t closesInMs();          // 0 = stays open until setup is done (first setup)

int qrSize();                   // the QR code to show now, width in modules (0 = none)
bool qrModule(int x, int y);    // true = dark module
}
