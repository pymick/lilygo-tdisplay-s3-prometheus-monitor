// Data model: one Node per machine, shared between the network task (writer,
// core 0) and the UI (reader, core 1). Always access it through ModelLock.
#pragma once
#include <Arduino.h>
#include <time.h>
#include "settings.h"

// Points in the CPU sparkline, e.g. 30 min at 60 s steps -> 31 points
#define SPARK_POINTS ((SPARKLINE_MINUTES * 60) / SPARKLINE_STEP_S + 1)
static_assert(SPARK_POINTS >= 2 && SPARK_POINTS <= 181, "check SPARKLINE_MINUTES / SPARKLINE_STEP_S");

enum class NodeState : uint8_t { Unknown, Up, Down };
enum class PromState : uint8_t { Unknown, Online, Offline };

struct Node {
  char instance[64];          // Prometheus `instance` label, the node's key
  char name[24];              // node map name, else hostname, else host part of instance
  int16_t rackPos;            // index in the node map, -1 = auto-discovered

  NodeState state;            // confirmed state (debounced)
  uint8_t downVotes;          // consecutive failed checks
  bool alertAck;              // alert for the current outage dismissed by the user
  bool promCovered;           // present in the latest successful `up` query
  uint32_t firstDownMs;       // millis() of the first failed check of this outage
  time_t firstDownEpoch;      // same as wall-clock time (0 if clock not set yet)
  uint32_t missingSinceMs;    // Prometheus OK, but instance absent from `up`

  // Latest metrics. NAN = unknown / not exported by this machine.
  float cpu, mem, disk, temp;  // %, %, %, degC
  float load1, load5, load15, cores;
  float uptimeS, rxBps, txBps;
  uint32_t metricsMs;          // millis() of the last metric refresh, 0 = never

  float spark[SPARK_POINTS];   // CPU % history, oldest first, NAN = gap
};

struct Model {
  Node nodes[MAX_NODES];      // sorted: node map order first, then by name
  uint8_t count;
  PromState prom;
  uint32_t promLastOkMs;      // millis() of the last successful poll
  time_t promLastOkEpoch;     // same as wall-clock time (0 if clock not set)
  volatile uint32_t version;  // bumped on every change; the UI redraws when it moves
};

namespace model {
void begin();                      // create mutex, add node map + remembered nodes
void lock();
void unlock();
Model& m();                        // only while holding the lock

int find(const char* instance);    // index or -1
int ensure(const char* instance);  // find or add (keeps list sorted); -1 if full
void removeAt(int idx);
// Name a discovered machine after its hostname, cut at the first dot
// ("worker-01.lan" -> "worker-01"). Empty = back to the IP. Machines in the
// node map keep their name. true if the shown name changed (list re-sorted).
bool setHostname(const char* instance, const char* host);
void observe(Node& n, bool reachable, uint32_t nowMs);  // feed one up/down check

bool anyUnackedDown();             // should the alert screen be shown?
void ackAllDown();                 // user dismissed the alert
int upCount();

void saveDiscovered();             // remember auto-discovered nodes across reboots (NVS)
bool timeValid();                  // wall clock set (NTP or Prometheus)?
}

// RAII lock guard
class ModelLock {
 public:
  ModelLock() { model::lock(); }
  ~ModelLock() { model::unlock(); }
  ModelLock(const ModelLock&) = delete;
  ModelLock& operator=(const ModelLock&) = delete;
};
