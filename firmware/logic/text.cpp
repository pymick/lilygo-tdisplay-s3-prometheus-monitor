#include "text.h"
#include <stdlib.h>
#include <string.h>

namespace logic {

void copyText(char* dst, size_t size, const char* src) {
  if (!size) return;
  if (!src) src = "";
  size_t n = strlen(src);
  if (n >= size) n = size - 1;
  memcpy(dst, src, n);
  dst[n] = '\0';
}

int compareVersions(const char* a, const char* b) {
  for (int i = 0; i < 3; i++) {
    char* ea;
    char* eb;
    const long na = strtol(a, &ea, 10), nb = strtol(b, &eb, 10);
    if (na != nb) return na < nb ? -1 : 1;
    a = *ea == '.' ? ea + 1 : ea;
    b = *eb == '.' ? eb + 1 : eb;
  }
  const bool preA = *a == '-', preB = *b == '-';
  if (preA != preB) return preA ? -1 : 1;
  const int c = strcmp(a, b);
  return c < 0 ? -1 : c > 0 ? 1 : 0;
}

}  // namespace logic
