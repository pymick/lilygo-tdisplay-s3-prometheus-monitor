// Prometheus client + fallback TCP checks. Runs in its own FreeRTOS task on
// core 0, so slow or failing HTTP requests never block the buttons or the UI.
#pragma once
#include <Arduino.h>

namespace prom {
void begin();                 // build the queries and start the background task
void requestRefresh();        // poll now (e.g. after Wi-Fi reconnect)
void pause(bool paused);      // stop polling (during OTA)
uint32_t largestResponse();   // largest answer since boot, bytes
bool online();                // Prometheus answers (any task)
}
