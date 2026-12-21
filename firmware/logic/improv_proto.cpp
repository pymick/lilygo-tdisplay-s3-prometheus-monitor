#include "improv_proto.h"
#include <string.h>

namespace improv_proto {

namespace {
const char HEADER[] = "IMPROV";
}

size_t feed(Framer& f, uint8_t c, uint32_t nowMs, uint8_t* pass, size_t& packetLen) {
  packetLen = 0;
  if (f.pos && nowMs - f.at > PACKET_GAP_MS) f.pos = 0;
  f.at = nowMs;

  if (f.pos < 6) {                                  // still matching "IMPROV"
    if (c == (uint8_t)HEADER[f.pos]) {
      f.rx[f.pos++] = c;
      return 0;
    }
    size_t n = f.pos;                               // not a packet: give the bytes back
    memcpy(pass, f.rx, n);
    f.pos = 0;
    if (c == (uint8_t)HEADER[0]) f.rx[f.pos++] = c;
    else pass[n++] = c;
    return n;
  }
  f.rx[f.pos++] = c;
  if (f.pos < 9) return 0;
  const size_t total = 9 + f.rx[8] + 1;
  if (f.pos == total) {
    f.pos = 0;
    packetLen = total;
  }
  return 0;
}

Result parse(const uint8_t* p, size_t total, uint8_t& cmd, char (&ssid)[33], char (&pass)[65]) {
  if (total < 10 || total > MAX_PACKET || total != 9u + p[8] + 1) return Result::Invalid;
  const uint8_t len = p[8];
  uint8_t sum = 0;
  for (size_t i = 0; i < total - 1; i++) sum += p[i];
  if (sum != p[total - 1] || p[6] != VERSION) return Result::Invalid;
  if (p[7] != TYPE_RPC) return Result::Ignore;      // only commands come this way
  const uint8_t* d = p + 9;
  if (len < 2 || d[1] + 2 > len) return Result::Invalid;
  cmd = d[0];
  const uint8_t dlen = d[1];
  const uint8_t* a = d + 2;
  if (cmd == CMD_WIFI) {                            // ssid length, ssid, password length, password
    if (dlen < 2 || a[0] == 0 || a[0] > 32 || 1 + a[0] + 1 > dlen) return Result::BadWifi;
    const uint8_t sl = a[0], pl = a[1 + sl];
    if (pl > 64 || 2 + sl + pl > dlen) return Result::BadWifi;
    memcpy(ssid, a + 1, sl);
    ssid[sl] = '\0';
    memcpy(pass, a + 2 + sl, pl);
    pass[pl] = '\0';
  }
  return Result::Command;
}

}  // namespace improv_proto
