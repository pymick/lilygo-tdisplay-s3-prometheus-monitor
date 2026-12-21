#include "names.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "text.h"

namespace {

// Shrink [b, e) to drop leading and trailing white space (as String::trim)
void trim(const char*& b, const char*& e) {
  while (b < e && isspace((unsigned char)*b)) b++;
  while (e > b && isspace((unsigned char)e[-1])) e--;
}

const char* find(const char* b, const char* e, char c) {
  return static_cast<const char*>(memchr(b, c, (size_t)(e - b)));
}

}  // namespace

namespace logic {

bool aliasMatches(const char* alias, const char* instance) {
  if (!alias) return false;
  if (strcmp(alias, instance) == 0) return true;
  if (strchr(alias, ':')) return false;
  size_t n = strlen(alias);
  return strncmp(alias, instance, n) == 0 && instance[n] == ':';
}

void shortHostname(const char* host, char* out, size_t size) {
  copyText(out, size, host);
  bool ip = true;
  for (const char* p = out; *p; p++)
    if (!isdigit((unsigned char)*p) && *p != '.') ip = false;
  char* dot = strchr(out, '.');
  if (!ip && dot && dot != out) *dot = '\0';
}

void defaultName(const char* instance, char* out, size_t size) {
  copyText(out, size, instance);
  char* colon = strrchr(out, ':');
  if (colon && !strchr(out, ']')) *colon = '\0';
}

bool parseNodeMap(const char* text, NodeAliasEntry* out, uint8_t max, uint8_t& count,
                  char* err, size_t errSize) {
  count = 0;
  if (!text) text = "";
  const char* p = text;
  const char* const end = text + strlen(text);
  while (p < end) {
    const char* comma = find(p, end, ',');
    const char* b = p;
    const char* e = comma ? comma : end;
    p = e + 1;
    trim(b, e);
    if (b == e) continue;
    const int len = (int)(e - b);
    const char* eq = find(b, e, '=');
    if (!eq || eq == b) {
      snprintf(err, errSize, "expected instance=name, got \"%.*s\"", len, b);
      return false;
    }
    const char *ib = b, *ie = eq, *nb = eq + 1, *ne = e;
    trim(ib, ie);
    trim(nb, ne);
    if (nb == ne) {
      snprintf(err, errSize, "empty name for %.*s", (int)(ie - ib), ib);
      return false;
    }
    if ((size_t)(ie - ib) >= sizeof(NodeAliasEntry::instance) ||
        (size_t)(ne - nb) >= sizeof(NodeAliasEntry::name)) {
      snprintf(err, errSize, "too long: %.*s", len, b);
      return false;
    }
    if (count >= max) {
      snprintf(err, errSize, "more than %u nodes", (unsigned)max);
      return false;
    }
    NodeAliasEntry& entry = out[count++];
    memcpy(entry.instance, ib, (size_t)(ie - ib));
    entry.instance[ie - ib] = '\0';
    memcpy(entry.name, nb, (size_t)(ne - nb));
    entry.name[ne - nb] = '\0';
  }
  return true;
}

bool parseColor(const char* text, char* out, size_t size) {
  const char* v = text ? text : "";
  if (v[0] == '#') v += 1;
  else if (v[0] == '0' && (v[1] == 'x' || v[1] == 'X')) v += 2;
  if (strlen(v) != 6) return false;
  for (int i = 0; i < 6; i++)
    if (!isxdigit((unsigned char)v[i])) return false;
  char c[8] = "#";
  for (int i = 0; i < 6; i++) c[1 + i] = (char)tolower((unsigned char)v[i]);
  copyText(out, size, c);
  return true;
}

}  // namespace logic
