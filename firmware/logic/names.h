// Machine names and the node map (pure logic, see text.h).
#pragma once
#include <stddef.h>
#include <stdint.h>

struct NodeAliasEntry {
  char instance[64];   // Prometheus `instance` label ("ip:port" or "ip")
  char name[24];       // friendly name shown on screen
};

namespace logic {

// "192.168.1.10" in the node map matches instance "192.168.1.10:9100"
bool aliasMatches(const char* alias, const char* instance);

// Hostname cut at the first dot ("worker-01.lan" -> "worker-01"). An IPv4
// address stays whole.
void shortHostname(const char* host, char* out, size_t size);

// Name without a node map entry or hostname: the host part of the instance
// ("192.168.1.10:9100" -> "192.168.1.10"). Bracketed IPv6 stays whole.
void defaultName(const char* instance, char* out, size_t size);

// "192.168.1.10:9100=router, 192.168.1.21:9100=pve-01" into `out` (room for
// `max` entries), `count` = entries filled. Empty items are skipped. On an
// error returns false with the reason in `err` (`count` then says how far
// it got).
bool parseNodeMap(const char* text, NodeAliasEntry* out, uint8_t max, uint8_t& count,
                  char* err, size_t errSize);

// "#c0ff00", "C0FF00" or "0xc0ff00" -> "#c0ff00". false (and `out`
// untouched) for anything else.
bool parseColor(const char* text, char* out, size_t size);

}  // namespace logic
