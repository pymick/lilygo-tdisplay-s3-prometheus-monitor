// Improv Serial packets (improv-wifi.com/serial), without the serial port or
// Wi-Fi: finding packets in the byte stream and checking them (pure logic,
// see text.h). improv.cpp does the rest.
//
// Packet: "IMPROV", version 1, type, length, data, checksum (sum of all
// bytes before it).
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace improv_proto {

const uint8_t VERSION = 1;
enum : uint8_t { TYPE_STATE = 0x01, TYPE_ERROR = 0x02, TYPE_RPC = 0x03, TYPE_RESULT = 0x04 };
enum : uint8_t { CMD_WIFI = 0x01, CMD_STATE = 0x02, CMD_INFO = 0x03, CMD_SCAN = 0x04 };

const size_t MAX_PACKET = 9 + 255 + 1;
const uint32_t PACKET_GAP_MS = 1000;   // half a packet, then this long silence: dropped

struct Framer {
  uint8_t rx[MAX_PACKET];
  size_t pos = 0;
  uint32_t at = 0;
};

// Feed one received byte. Returns how many bytes are not Improv and go to
// the console (written to `pass`, at most 7). When a whole packet has
// arrived, `packetLen` is set to its length and the packet is in f.rx until
// the next call; otherwise `packetLen` is 0.
size_t feed(Framer& f, uint8_t c, uint32_t nowMs, uint8_t* pass, size_t& packetLen);

enum class Result : uint8_t {
  Ignore,    // valid, but not a command: no answer
  Invalid,   // bad checksum, version or command framing: answer "invalid"
  BadWifi,   // CMD_WIFI with bad lengths: answer "no error" (the command was read), then "invalid"
  Command,   // `cmd` set; for CMD_WIFI also `ssid` and `pass`
};

// Check a packet as feed() delivers it. `ssid` and `pass` are written only
// for a valid CMD_WIFI.
Result parse(const uint8_t* p, size_t total, uint8_t& cmd, char (&ssid)[33], char (&pass)[65]);

}  // namespace improv_proto
