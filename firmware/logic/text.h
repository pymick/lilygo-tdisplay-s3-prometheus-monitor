// Pure logic: no Arduino, no ESP-IDF (mbedtls is fine), no globals. Everything in firmware/logic/
// also builds on the computer, where test/ checks it (pio test -e native).
#pragma once
#include <stddef.h>

namespace logic {

// Copy `src` (nullptr = "") into `dst`, cut to fit `size`, always terminated.
void copyText(char* dst, size_t size, const char* src);

// "1.10.0" > "1.9.2" > "1.9.2-beta.1". Returns <0, 0 or >0.
int compareVersions(const char* a, const char* b);

}  // namespace logic
