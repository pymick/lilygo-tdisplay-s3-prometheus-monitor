// =============================================================================
//  Prometheus queries
//
//  Every query below is an *instant* query against /api/v1/query that returns
//  ONE value per machine (one series per `instance` label). All machines are
//  fetched with a single request per metric, so the number of requests does
//  not grow with the number of machines.
//
//  Placeholders, filled in from the settings (cfg) when the firmware starts:
//    $JOB    prom_job             job label of the node_exporter scrape job
//    $WIN    rate_window          rate() window, >= 4x the scrape interval
//    $NET    net_regex            interfaces counted for rx/tx
//    $ROOT   root_mount           filesystem shown as "disk"
//    $CHIPS  temp_chips           hwmon chips that are the CPU temperature
//
//  Adding a machine: install node_exporter on it and add it to the `node`
//  job in prometheus.yml. It shows up on the display within one refresh,
//  named after its hostname. Add it to the `nodes` setting for another name
//  and a fixed position.
//
//  Paste any of these queries (with the placeholders replaced) into the
//  Prometheus web UI (http://<prometheus>:9090/graph) to see what the display
//  sees.
// =============================================================================
#include "prometheus.h"
#include <WiFi.h>
#include <ArduinoJson.h>
#include <sys/time.h>
#include <math.h>
#include <esp_heap_caps.h>
#include "settings.h"
#include "cfg.h"
#include "model.h"
#include "net.h"
#include "logic/names.h"

namespace {

// --- discovery ---------------------------------------------------------------
// `up` is written by Prometheus itself for every scrape target: 1 if the last
// scrape worked, 0 if it failed. Its `instance` labels are the list of
// machines, and its value is the up/down state.
const char* const Q_UP = R"Q(up{job="$JOB"})Q";

// --- names -------------------------------------------------------------------
// node_uname_info is always 1; its `nodename` label is the machine's hostname
// (`uname -n`). Machines without a name in the `nodes` setting are shown with
// it. Asked at start, when a machine appears, and every NAMES_EVERY_MS.
const char* const Q_NAMES = R"Q(node_uname_info{job="$JOB"})Q";
const uint32_t NAMES_EVERY_MS = 10UL * 60UL * 1000UL;

// --- per-node metrics ----------------------------------------------------------
struct MetricDef {
  const char* name;      // for log messages
  float Node::*field;    // where the value goes
  const char* promql;
};

const MetricDef METRICS[] = {
  // CPU %: node_cpu_seconds_total counts seconds spent per CPU core and mode.
  // rate() of the "idle" mode is the idle fraction of each core; average it
  // over all cores of a machine and subtract from 1 to get the busy share.
  {"cpu", &Node::cpu,
   R"Q(100 * (1 - avg by (instance) (rate(node_cpu_seconds_total{job="$JOB",mode="idle"}[$WIN]))))Q"},

  // RAM %: memory that is NOT available (MemAvailable already counts caches
  // the kernel can reclaim as free, so this matches `free -h`'s "available").
  {"mem", &Node::mem,
   R"Q(100 * (1 - node_memory_MemAvailable_bytes{job="$JOB"} / node_memory_MemTotal_bytes{job="$JOB"}))Q"},

  // Disk %: used share of the root filesystem. max by (instance) removes
  // duplicates if the same mountpoint is reported twice (e.g. bind mounts).
  {"disk", &Node::disk,
   R"Q(100 * (1 - max by (instance) (node_filesystem_avail_bytes{job="$JOB",mountpoint="$ROOT",fstype!="rootfs"}) / max by (instance) (node_filesystem_size_bytes{job="$JOB",mountpoint="$ROOT",fstype!="rootfs"})))Q"},

  // Temperature, first source that exists for a machine wins (`or`):
  //  1. hwmon sensors of a CPU chip (coretemp = Intel, k10temp = AMD, ...);
  //     node_hwmon_chip_names maps the chip id to its driver name.
  //  2. the hottest thermal zone (/sys/class/thermal; ARM boards, some laptops)
  //  3. the hottest hwmon sensor of any chip
  {"temp", &Node::temp,
   R"Q(max by (instance) (node_hwmon_temp_celsius{job="$JOB"} * on (instance, chip) group_left (chip_name) node_hwmon_chip_names{job="$JOB",chip_name=~"$CHIPS"}) or max by (instance) (node_thermal_zone_temp{job="$JOB"}) or max by (instance) (node_hwmon_temp_celsius{job="$JOB"}))Q"},

  // Load average (1, 5, 15 min) straight from /proc/loadavg
  {"load1", &Node::load1, R"Q(node_load1{job="$JOB"})Q"},
  {"load5", &Node::load5, R"Q(node_load5{job="$JOB"})Q"},
  {"load15", &Node::load15, R"Q(node_load15{job="$JOB"})Q"},

  // Number of CPU threads, to put the load average into context
  {"cores", &Node::cores, R"Q(count by (instance) (node_cpu_seconds_total{job="$JOB",mode="idle"}))Q"},

  // Uptime in seconds: the machine's clock minus its boot time
  {"uptime", &Node::uptimeS, R"Q(node_time_seconds{job="$JOB"} - node_boot_time_seconds{job="$JOB"})Q"},

  // Network throughput in bytes/s, summed over the physical interfaces
  {"rx", &Node::rxBps,
   R"Q(sum by (instance) (rate(node_network_receive_bytes_total{job="$JOB",device=~"$NET"}[$WIN])))Q"},
  {"tx", &Node::txBps,
   R"Q(sum by (instance) (rate(node_network_transmit_bytes_total{job="$JOB",device=~"$NET"}[$WIN])))Q"},
};
const size_t METRIC_COUNT = sizeof(METRICS) / sizeof(METRICS[0]);

// Sparkline: the CPU query above, evaluated once per SPARKLINE_STEP_S over the
// last SPARKLINE_MINUTES with /api/v1/query_range (one request, all nodes).
// It reuses METRICS[0]. One query_range result is ~1 KB per machine.

// -----------------------------------------------------------------------------

// Request paths, built and URL-encoded once in prom::begin()
String s_upPath;
String s_namesPath;
String s_metricPaths[METRIC_COUNT];
String s_sparkPath;                // without &start=...&end=...&step=...

bool s_namesNow = true;
uint32_t s_namesAt = 0;

volatile bool s_refreshNow = true;
volatile bool s_sparkNow = true;
volatile bool s_probeNow = false;
volatile bool s_paused = false;

uint8_t s_promFails = 0;
volatile bool s_promOnline = false;   // also read by the loop task (online())
double s_promTime = 0;         // server timestamp of the last result
uint32_t s_promTimeMs = 0;     // millis() when it was received
volatile uint32_t s_largest = 0;   // largest answer so far, bytes (settings page)

// Server timestamps outside this range are not believed: a broken or hostile
// server could otherwise set the clock to 1970, or past what time_t holds.
const double TS_MIN = 1700000000.0;                                    // Nov 2023
const double TS_MAX = sizeof(time_t) > 4 ? 4102444800.0 : 2147483000.0;  // 2100, or 2038

// ArduinoJson allocator: the 8 MB PSRAM only. Should a response still be too
// big, parsing fails with NoMemory instead of taking the internal RAM that
// Wi-Fi and the web server need.
struct SpiRamAllocator : ArduinoJson::Allocator {
  void* allocate(size_t n) override { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
  void deallocate(void* p) override { heap_caps_free(p); }
  void* reallocate(void* p, size_t n) override {
    return heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  }
};
SpiRamAllocator s_alloc;

// One value per instance from the last instant query
struct Sample {
  char instance[64];
  float value;
};
const int MAX_SAMPLES = MAX_NODES * 2;
Sample s_samples[MAX_SAMPLES];
int s_sampleCount = 0;

enum class QResult { Ok, Unreachable, BadQuery };

String expand(const char* tmpl) {
  String s(tmpl);
  s.replace("$JOB", cfg.promJob);
  s.replace("$WIN", cfg.rateWindow);
  s.replace("$NET", cfg.netRegex);
  s.replace("$ROOT", cfg.rootMount);
  s.replace("$CHIPS", cfg.tempChips);
  return s;
}

String urlEncode(const String& in) {
  static const char hex[] = "0123456789ABCDEF";
  String out;
  out.reserve(in.length() * 3);
  for (unsigned i = 0; i < in.length(); i++) {
    const uint8_t c = (uint8_t)in[i];
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out += (char)c;
    } else {
      out += '%';
      out += hex[c >> 4];
      out += hex[c & 0x0F];
    }
  }
  return out;
}

// A value from a response: NAN unless it is a finite number of a sane size
// (+Inf, NaN or 1e300 would turn into nonsense when rounded for the display).
float toValue(const char* s) {
  const double v = strtod(s, nullptr);
  return isfinite(v) && fabs(v) < 1e12 ? (float)v : NAN;
}

void notePromTime(double ts) {
  if (!(ts >= TS_MIN && ts < TS_MAX)) return;   // also false for NaN
  s_promTime = ts;
  s_promTimeMs = millis();
  // No NTP (e.g. no internet)? Take the wall clock from Prometheus.
  if (!model::timeValid()) {
    struct timeval tv;
    tv.tv_sec = (time_t)ts;
    tv.tv_usec = 0;
    settimeofday(&tv, nullptr);
    LOGF("[prom] clock set from Prometheus\n");
  }
}

double promNow() {
  if (s_promTimeMs) return s_promTime + (millis() - s_promTimeMs) / 1000.0;
  if (model::timeValid()) return (double)time(nullptr);
  return 0;
}

// The answer to one request as a Stream, with a budget: at most
// PROM_MAX_RESPONSE_BYTES, all within PROM_RESPONSE_MS of the start, and no
// pause longer than HTTP_TIMEOUT_MS. A server that sends too much or drips
// too slowly ends the request instead of holding the task or the memory.
class Budget : public Stream {
 public:
  Budget(WiFiClient& c, uint32_t startMs) : c_(c), start_(startMs) {}
  size_t used() const { return used_; }
  const char* exceeded() const { return why_; }   // nullptr while within budget

  // ArduinoJson asks for one byte at a time: serve them from a small buffer,
  // filled in blocks (a network call per byte made 256 KiB take 5 s).
  size_t readBytes(char* buf, size_t len) override {
    size_t got = 0;
    while (got < len) {
      if (pos_ == fill_ && !refill()) break;
      size_t n = fill_ - pos_;
      if (n > len - got) n = len - got;
      memcpy(buf + got, buf_ + pos_, n);
      pos_ += n;
      got += n;
    }
    return got;
  }
  int read() override {
    char ch;
    return readBytes(&ch, 1) == 1 ? (uint8_t)ch : -1;
  }
  int available() override { return (int)(fill_ - pos_) + c_.available(); }
  int peek() override { return pos_ < fill_ ? buf_[pos_] : c_.peek(); }
  size_t write(uint8_t) override { return 0; }

 private:
  // Next block from the socket, within the budget. false: nothing more.
  bool refill() {
    pos_ = fill_ = 0;
    const uint32_t lastData = millis();
    while (!why_) {
      const uint32_t now = millis();
      if (now - start_ >= PROM_RESPONSE_MS) {
        why_ = "too slow";
        break;
      }
      if (used_ >= PROM_MAX_RESPONSE_BYTES) {
        why_ = "too large";
        break;
      }
      size_t want = sizeof(buf_);
      if (want > PROM_MAX_RESPONSE_BYTES - used_) want = PROM_MAX_RESPONSE_BYTES - used_;
      const int n = c_.read(buf_, want);          // 0: nothing yet, -1: failed
      if (n > 0) {
        fill_ = n;
        used_ += n;
        return true;
      }
      if (n < 0 || !c_.connected()) break;        // closed: the answer ends here
      if (now - lastData >= HTTP_TIMEOUT_MS) {
        why_ = "stalled";
        break;
      }
      delay(1);
    }
    return false;
  }

  WiFiClient& c_;
  const uint32_t start_;
  uint8_t buf_[512];
  size_t pos_ = 0, fill_ = 0;
  size_t used_ = 0;
  const char* why_ = nullptr;
};

// One line of the HTTP header without its CRLF, cut to fit `out`.
// false if the answer ended or ran out of budget first.
bool readLine(Budget& in, char* out, size_t n) {
  size_t len = 0;
  for (;;) {
    char c;
    if (in.readBytes(&c, 1) != 1) return false;
    if (c == '\n') break;
    if (c != '\r' && len + 1 < n) out[len++] = c;
  }
  out[len] = '\0';
  return true;
}

// GET a Prometheus API path and parse the JSON body through `filter`
// (only the fields we need are kept, which keeps memory use small).
// Plain HTTP/1.0: no chunked encoding, the server closes when done.
QResult getJson(const char* what, const String& path, JsonDocument& filter, JsonDocument& doc) {
  const uint32_t start = millis();
  WiFiClient client;
  if (!client.connect(cfg.promHost, cfg.promPort, HTTP_CONNECT_TIMEOUT_MS)) {
    LOGF("[prom] %s: can't connect to %s:%u\n", what, cfg.promHost, (unsigned)cfg.promPort);
    return QResult::Unreachable;
  }
  String req;
  req.reserve(path.length() + 160);
  req = "GET ";
  req += path;
  req += " HTTP/1.0\r\nHost: ";
  req += cfg.promHost;
  req += ':';
  req += cfg.promPort;
  req += "\r\nUser-Agent: homelab-display/" FW_VERSION
         "\r\nAccept: application/json\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n";
  if (client.write((const uint8_t*)req.c_str(), req.length()) != req.length()) {
    LOGF("[prom] %s: sending the request failed\n", what);
    client.stop();
    return QResult::Unreachable;
  }

  Budget in(client, start);
  char line[128];
  int code = 0;
  bool ok = readLine(in, line, sizeof(line)) && sscanf(line, "HTTP/%*d.%*d %d", &code) == 1;
  while (ok) {                                    // skip the header
    if (!readLine(in, line, sizeof(line))) ok = false;
    else if (!line[0]) break;                     // empty line: the body follows
  }
  if (!ok) {
    if (in.exceeded()) LOGF("[prom] %s: header %s\n", what, in.exceeded());
    else LOGF("[prom] %s: no HTTP answer\n", what);
    client.stop();
    return QResult::Unreachable;
  }
  if (code != 200 && code != 400 && code != 422) {  // 400/422: a query error, as JSON
    LOGF("[prom] %s: HTTP %d\n", what, code);
    client.stop();
    return QResult::Unreachable;
  }
  const DeserializationError err = deserializeJson(doc, in, DeserializationOption::Filter(filter));
  client.stop();
  if (in.used() > s_largest) s_largest = in.used();
  if (in.exceeded()) {
    LOGF("[prom] %s: answer %s (limits: %lu KiB, %u s)\n", what, in.exceeded(),
         (unsigned long)(PROM_MAX_RESPONSE_BYTES / 1024), (unsigned)(PROM_RESPONSE_MS / 1000));
    return QResult::Unreachable;
  }
  if (err) {
    LOGF("[prom] %s: JSON error: %s\n", what, err.c_str());
    return QResult::Unreachable;
  }
  if (strcmp(doc["status"] | "", "success") != 0) {
    LOGF("[prom] %s: query error (HTTP %d): %s\n", what, code, doc["error"] | "?");
    return QResult::BadQuery;
  }
  return QResult::Ok;
}

int findSample(const char* instance) {
  for (int i = 0; i < s_sampleCount; i++) {
    if (strcmp(s_samples[i].instance, instance) == 0) return i;
  }
  return -1;
}

// Instant query -> s_samples (instance -> value)
QResult instantQuery(const char* what, const String& path) {
  s_sampleCount = 0;

  JsonDocument filter;
  filter["status"] = true;
  filter["error"] = true;
  filter["data"]["result"][0]["metric"]["instance"] = true;
  filter["data"]["result"][0]["value"] = true;

  JsonDocument doc(&s_alloc);
  const QResult r = getJson(what, path, filter, doc);
  if (r != QResult::Ok) return r;

  for (JsonObject res : doc["data"]["result"].as<JsonArray>()) {
    const char* inst = res["metric"]["instance"] | "";
    if (!inst[0]) continue;
    JsonArray v = res["value"];               // [ <unix time>, "<value>" ]
    notePromTime(v[0] | 0.0);
    const float val = toValue(v[1] | "NaN");
    int i = findSample(inst);
    if (i < 0) {
      if (s_sampleCount >= MAX_SAMPLES) continue;
      i = s_sampleCount++;
      strlcpy(s_samples[i].instance, inst, sizeof(s_samples[i].instance));
      s_samples[i].value = val;
    } else if (val > s_samples[i].value) {
      s_samples[i].value = val;               // several series per node: keep the max
    }
  }
  return QResult::Ok;
}

// Hostnames -> node names. Two machines with the same hostname (e.g. several
// "raspberrypi") both keep their IP, so they can be told apart.
// true if a shown name changed.
bool namesCycle() {
  JsonDocument filter;
  filter["status"] = true;
  filter["error"] = true;
  filter["data"]["result"][0]["metric"]["instance"] = true;
  filter["data"]["result"][0]["metric"]["nodename"] = true;

  JsonDocument doc(&s_alloc);
  if (getJson("names", s_namesPath, filter, doc) != QResult::Ok)
    return false;                             // logged; the metric queries notice an outage

  struct Name {
    char instance[64];
    char name[sizeof(Node::name)];
  };
  static Name names[MAX_SAMPLES];
  int count = 0;
  for (JsonObject res : doc["data"]["result"].as<JsonArray>()) {
    const char* inst = res["metric"]["instance"] | "";
    if (!inst[0] || count >= MAX_SAMPLES) continue;
    strlcpy(names[count].instance, inst, sizeof(names[count].instance));
    logic::shortHostname(res["metric"]["nodename"] | "", names[count].name, sizeof(names[count].name));
    count++;
  }

  bool changed = false;
  ModelLock lock;
  for (int i = 0; i < count; i++) {
    bool shared = false;
    for (int j = 0; j < count && !shared; j++)
      shared = j != i && strcmp(names[i].name, names[j].name) == 0 &&
               strcmp(names[i].instance, names[j].instance) != 0;
    if (model::setHostname(names[i].instance, shared ? "" : names[i].name)) changed = true;
  }
  return changed;
}

void onPromFailure() {
  if (s_promFails < 255) s_promFails++;
  if (s_promFails < PROM_FAILS_BEFORE_OFFLINE) return;
  if (!s_promOnline && s_promFails > PROM_FAILS_BEFORE_OFFLINE) return;
  s_promOnline = false;
  ModelLock lock;
  Model& m = model::m();
  if (m.prom != PromState::Offline) LOGF("[prom] monitoring OFFLINE, falling back to TCP checks\n");
  m.prom = PromState::Offline;
  for (int i = 0; i < m.count; i++) m.nodes[i].promCovered = false;
  m.version++;
  s_probeNow = true;                          // check the machines directly, now
}

// 1. `up` -> node list + up/down state, 2. all metrics
void instantCycle() {
  const QResult r = instantQuery("up", s_upPath);
  if (r != QResult::Ok) {
    onPromFailure();
    return;
  }
  const bool wasOnline = s_promOnline;
  s_promFails = 0;
  s_promOnline = true;
  if (!wasOnline) s_sparkNow = s_namesNow = true;   // fill in again after an outage

  bool listChanged = false;
  {
    ModelLock lock;
    Model& m = model::m();
    const uint32_t now = millis();
    for (int i = 0; i < m.count; i++) m.nodes[i].promCovered = false;

    for (int s = 0; s < s_sampleCount; s++) {
      int idx = model::find(s_samples[s].instance);
      if (idx < 0) {
        idx = model::ensure(s_samples[s].instance);   // newly discovered machine
        if (idx < 0) continue;
        listChanged = true;
      }
      Node& n = m.nodes[idx];
      n.promCovered = true;
      n.missingSinceMs = 0;
      model::observe(n, s_samples[s].value >= 1.0f, now);
    }

    // Auto-discovered machines that were removed from prometheus.yml are
    // forgotten after a while. Node map machines stay (TCP-checked instead).
    for (int i = m.count - 1; i >= 0; i--) {
      Node& n = m.nodes[i];
      if (n.promCovered) continue;
      if (n.missingSinceMs == 0) {
        n.missingSinceMs = now ? now : 1;
      } else if (n.rackPos < 0 && now - n.missingSinceMs > FORGET_NODE_AFTER_MS) {
        model::removeAt(i);
        listChanged = true;
      }
    }

    if (m.prom != PromState::Online) LOGF("[prom] monitoring online\n");
    m.prom = PromState::Online;
    m.promLastOkMs = now;
    m.promLastOkEpoch = model::timeValid() ? time(nullptr) : 0;
    m.version++;
  }
  if (listChanged || s_namesNow || millis() - s_namesAt >= NAMES_EVERY_MS) {
    s_namesNow = false;
    s_namesAt = millis();
    if (namesCycle()) listChanged = true;     // saved with the list
  }
  if (listChanged) model::saveDiscovered();

  for (size_t q = 0; q < METRIC_COUNT; q++) {
    if (s_paused || !net::connected()) return;
    const QResult qr = instantQuery(METRICS[q].name, s_metricPaths[q]);
    if (qr == QResult::Unreachable) {         // Prometheus went away mid-cycle
      onPromFailure();
      return;
    }
    if (qr != QResult::Ok) continue;          // bad query (logged), skip this metric

    ModelLock lock;
    Model& m = model::m();
    for (int i = 0; i < m.count; i++) {
      Node& n = m.nodes[i];
      if (!n.promCovered) continue;
      const int s = findSample(n.instance);
      if (s >= 0) {
        n.*(METRICS[q].field) = s_samples[s].value;
      } else if (n.state == NodeState::Up) {
        n.*(METRICS[q].field) = NAN;          // machine doesn't export it (e.g. no sensor)
      }                                       // down machines keep their last values
    }
    m.version++;
  }

  ModelLock lock;
  Model& m = model::m();
  const uint32_t now = millis();
  for (int i = 0; i < m.count; i++) {
    Node& n = m.nodes[i];
    if (n.promCovered && n.state == NodeState::Up) n.metricsMs = now;
  }
  m.version++;
}

// CPU history for the sparklines, one query_range request for all nodes
void sparkCycle() {
  const double nowTs = promNow();
  if (nowTs <= 0) return;
  const int64_t step = SPARKLINE_STEP_S;
  const int64_t end = (int64_t)(nowTs / step) * step;       // aligned to the step
  const int64_t start = end - (int64_t)(SPARK_POINTS - 1) * step;

  char range[72];
  snprintf(range, sizeof(range), "&start=%lld&end=%lld&step=%lld", (long long)start, (long long)end,
           (long long)step);
  const String path = s_sparkPath + range;

  JsonDocument filter;
  filter["status"] = true;
  filter["error"] = true;
  filter["data"]["result"][0]["metric"]["instance"] = true;
  filter["data"]["result"][0]["values"] = true;

  JsonDocument doc(&s_alloc);
  const QResult r = getJson("spark", path, filter, doc);
  if (r == QResult::Unreachable) {
    onPromFailure();
    return;
  }
  if (r != QResult::Ok) return;

  ModelLock lock;
  Model& m = model::m();
  for (JsonObject res : doc["data"]["result"].as<JsonArray>()) {
    const int idx = model::find(res["metric"]["instance"] | "");
    if (idx < 0) continue;
    Node& n = m.nodes[idx];
    for (int k = 0; k < SPARK_POINTS; k++) n.spark[k] = NAN;
    for (JsonArray pt : res["values"].as<JsonArray>()) {    // [ [ts, "v"], ... ]
      const double k = ((pt[0] | 0.0) - (double)start) / (double)step;
      if (!(k > -0.5 && k < SPARK_POINTS - 0.5)) continue;   // also false for NaN
      n.spark[lround(k)] = toValue(pt[1] | "NaN");
    }
  }
  m.version++;
}

// Fallback: TCP connect to node_exporter's port on machines Prometheus
// can't tell us about (Prometheus offline, or machine not scraped by it).
bool tcpProbe(const char* instance) {
  char host[64];
  strlcpy(host, instance, sizeof(host));
  if (host[0] == '[') return false;           // IPv6 literals: not supported here
  uint16_t port = cfg.exporterPort;
  char* colon = strrchr(host, ':');
  if (colon) {
    port = (uint16_t)atoi(colon + 1);
    *colon = '\0';
  }
  IPAddress ip;
  if (!ip.fromString(host) && !WiFi.hostByName(host, ip)) return false;
  WiFiClient c;
  const bool ok = c.connect(ip, port, PROBE_TIMEOUT_MS) == 1;
  c.stop();
  return ok;
}

void probeCycle() {
  static char targets[MAX_NODES][64];
  int count = 0;
  {
    ModelLock lock;
    Model& m = model::m();
    for (int i = 0; i < m.count; i++) {
      if (!m.nodes[i].promCovered) strlcpy(targets[count++], m.nodes[i].instance, 64);
    }
  }
  for (int t = 0; t < count; t++) {
    if (s_paused || !net::connected()) return;
    const bool ok = tcpProbe(targets[t]);
    ModelLock lock;
    Model& m = model::m();
    const int idx = model::find(targets[t]);
    if (idx < 0 || m.nodes[idx].promCovered) continue;   // Prometheus took over meanwhile
    model::observe(m.nodes[idx], ok, millis());
    m.version++;
  }
}

void taskMain(void*) {
  uint32_t lastInstant = 0, lastSpark = 0, lastProbe = 0;
  for (;;) {
    if (s_paused || !net::connected()) {
      vTaskDelay(pdMS_TO_TICKS(200));
      continue;
    }
    uint32_t now = millis();
    if (s_refreshNow || now - lastInstant >= REFRESH_INTERVAL_MS) {
      s_refreshNow = false;
      lastInstant = now;
      if (cfg.promHost[0]) instantCycle();   // not set up yet: only TCP checks
    }
    now = millis();
    if (s_promOnline && (s_sparkNow || now - lastSpark >= SPARKLINE_INTERVAL_MS)) {
      s_sparkNow = false;
      lastSpark = now;
      sparkCycle();
    }
    now = millis();
    if (s_probeNow || now - lastProbe >= PROBE_INTERVAL_MS) {
      s_probeNow = false;
      lastProbe = now;
      probeCycle();
    }
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}

}  // namespace

namespace prom {

void begin() {
  const String query = "/api/v1/query?query=";
  s_upPath = query + urlEncode(expand(Q_UP));
  s_namesPath = query + urlEncode(expand(Q_NAMES));
  for (size_t i = 0; i < METRIC_COUNT; i++) s_metricPaths[i] = query + urlEncode(expand(METRICS[i].promql));
  s_sparkPath = "/api/v1/query_range?query=" + urlEncode(expand(METRICS[0].promql));
  LOGF("[prom] %s:%d, job \"%s\", %u metric queries\n", cfg.promHost, cfg.promPort, cfg.promJob,
       (unsigned)METRIC_COUNT);
  // Core 0 (next to the Wi-Fi stack); the Arduino loop() runs on core 1.
  xTaskCreatePinnedToCore(taskMain, "prom", 12288, nullptr, 1, nullptr, 0);
}

void requestRefresh() { s_refreshNow = true; }
uint32_t largestResponse() { return s_largest; }
bool online() { return s_promOnline; }
void pause(bool paused) { s_paused = paused; }

}  // namespace prom
