#include "ui.h"
#include <TFT_eSPI.h>
#include <WiFi.h>
#include "settings.h"
#include "cfg.h"
#include "portal.h"
#include "webcfg.h"
#include "model.h"
#include "net.h"
#include "night_savers.h"    // cube grid, square tunnel, infinite zoom

// "Glass terminal" look: a monospace CLI layout on black, with frosted-glass
// panels floating over two soft colour blobs. The glass, glow and blob effects
// write straight into the 16-bit sprite buffer; with an 8-bit sprite (no PSRAM)
// they fall back to flat panels.

// Fail early if TFT_eSPI is not configured for this board
#if !defined(TFT_PARALLEL_8_BIT) || TFT_BL != PIN_LCD_BL || TFT_WIDTH != 170 || TFT_HEIGHT != 320
#error "Select User_Setups/Setup206_LilyGo_T_Display_S3.h in libraries/TFT_eSPI/User_Setup_Select.h"
#endif

namespace {

TFT_eSPI tft;
TFT_eSprite spr(&tft);
bool s_sprOk = false;
bool s_fx = false;                 // 16-bit buffer available: glass, glow, blobs
uint16_t* s_fb = nullptr;          // sprite pixels, RGB565 byte-swapped (TFT_eSPI layout)
uint16_t* s_bg = nullptr;          // pre-rendered background, same layout
uint16_t colorOk = RGB565(0xC0, 0xFF, 0x00);   // accent + healthy, from cfg.accent in begin()

const int W = 320;
const int H = 170;
const int CW = 6;                  // GLCD cell: 6 x 8 px, glyphs 5 x 7
const int TOP_H = 22;              // prompt strip
const int MAIN_Y = 24, MAIN_B = 156;   // main area between the strips
const int HINT_Y = 159;            // text row of the bottom hint line

enum class Screen : uint8_t { Boot, Overview, Detail, Menu, Settings };
Screen s_screen = Screen::Boot;
char s_sel[64] = "";                          // instance shown on the detail screen
uint32_t s_bootStart = 0, s_lastInput = 0, s_lastRender = 0, s_pageAt = 0;
uint32_t s_seenVersion = 0;
bool s_dirty = true;
uint8_t s_page = 0;
uint8_t s_bootKey = 0;                        // boot screen: 1 = upper, 2 = lower pressed
uint32_t s_lastPress = 0;                     // last real button press, 0 = none yet (night screen)
bool s_nightOn = false;                       // night animation shown in the last frame
uint8_t s_saver = 0;                          // night saver running now (2..4, see "night")
uint32_t s_saverT0 = 0, s_saverSeed = 1;      // when it started, its random pattern
uint8_t* s_gray = nullptr;                    // W x H grey buffer for savers 2-4
int s_backlight = -1;                         // level last written to the backlight PWM
uint8_t s_menuSel = 0;                        // menu: 0 = settings, 1 = hotspot
uint32_t s_menuAt = 0;                        // menu opened or last pressed (countdown start)
uint32_t s_settingsAt = 0;                    // settings screen shown since

// LilyGO's init sequence for the newer LCD revision of the T-Display-S3
// (LCD_MODULE_CMD_1 in their examples/tft/tft.ino). Harmless on older panels.
struct LcdCmd {
  uint8_t cmd;
  uint8_t data[14];
  uint8_t len;   // bit 7: wait 120 ms afterwards
};
const LcdCmd LCD_INIT[] = {
    {0x11, {0}, 0 | 0x80},
    {0x3A, {0x05}, 1},
    {0xB2, {0x0B, 0x0B, 0x00, 0x33, 0x33}, 5},
    {0xB7, {0x75}, 1},
    {0xBB, {0x28}, 1},
    {0xC0, {0x2C}, 1},
    {0xC2, {0x01}, 1},
    {0xC3, {0x1F}, 1},
    {0xC6, {0x13}, 1},
    {0xD0, {0xA7}, 1},
    {0xD0, {0xA4, 0xA1}, 2},
    {0xD6, {0xA1}, 1},
    {0xE0, {0xF0, 0x05, 0x0A, 0x06, 0x06, 0x03, 0x2B, 0x32, 0x43, 0x36, 0x11, 0x10, 0x2B, 0x32}, 14},
    {0xE1, {0xF0, 0x08, 0x0C, 0x0B, 0x09, 0x24, 0x2B, 0x22, 0x43, 0x38, 0x15, 0x16, 0x2F, 0x37}, 14},
};

// ------------------------------------------------------------ pixel layer ----

inline uint16_t swap16(uint16_t c) { return (uint16_t)((c >> 8) | (c << 8)); }
inline float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

struct Rgb { float r, g, b; };
Rgb rgbOf(uint32_t hex) { return {(float)((hex >> 16) & 0xFF), (float)((hex >> 8) & 0xFF), (float)(hex & 0xFF)}; }
Rgb rgbOf565(uint16_t c) {
  return {((c >> 11) & 31) * (255.0f / 31), ((c >> 5) & 63) * (255.0f / 63), (c & 31) * (255.0f / 31)};
}
const Rgb WHITE = {255, 255, 255};
const Rgb BLACK = {0, 0, 0};

// 4x4 ordered dither: hides RGB565 banding in the soft gradients
const uint8_t BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};

uint16_t pack(float r, float g, float b, int x, int y) {
  const float t = (BAYER[y & 3][x & 3] + 0.5f) / 16.0f;
  int R = (int)(r * (31.0f / 255) + t), G = (int)(g * (63.0f / 255) + t), B = (int)(b * (31.0f / 255) + t);
  R = R < 0 ? 0 : (R > 31 ? 31 : R);
  G = G < 0 ? 0 : (G > 63 ? 63 : G);
  B = B < 0 ? 0 : (B > 31 ? 31 : B);
  return (uint16_t)((R << 11) | (G << 5) | B);
}

// Mix colour c over pixel (x, y) with opacity a (0..1)
void blend(int x, int y, const Rgb& c, float a) {
  if (a <= 0.004f || x < 0 || y < 0 || x >= W || y >= H) return;
  if (a > 1) a = 1;
  uint16_t& p = s_fb[y * W + x];
  const Rgb d = rgbOf565(swap16(p));
  p = swap16(pack(d.r + (c.r - d.r) * a, d.g + (c.g - d.g) * a, d.b + (c.b - d.b) * a, x, y));
}

// Black with one or two very soft colour blobs, rendered once at boot
void renderBackground() {
  struct Blob { float x, y, sigma, k; Rgb c; };
  const Blob blobs[] = {
      {50, 150, 75, 1.00f, rgbOf(GLOW_COLOR_1)},
      {285, 25, 65, 0.85f, rgbOf(GLOW_COLOR_2)},
  };
  for (int y = 0; y < H; y++)
    for (int x = 0; x < W; x++) {
      float r = 0, g = 0, b = 0;
      for (const Blob& bl : blobs) {
        const float dx = x - bl.x, dy = y - bl.y;
        const float f = bl.k * expf(-(dx * dx + dy * dy) / (2 * bl.sigma * bl.sigma));
        r += bl.c.r * f; g += bl.c.g * f; b += bl.c.b * f;
      }
      s_bg[y * W + x] = swap16(pack(r, g, b, x, y));
    }
}

// Signed distance from (px, py) to a rounded rectangle (negative inside)
float rrDist(float px, float py, float cx, float cy, float hw, float hh, float r) {
  const float qx = fabsf(px - cx) - (hw - r), qy = fabsf(py - cy) - (hh - r);
  const float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
  const float out = (ox > 0 || oy > 0) ? sqrtf(ox * ox + oy * oy) : 0;
  const float in = qx > qy ? (qx < 0 ? qx : 0) : (qy < 0 ? qy : 0);
  return out + in - r;
}

// Anti-aliased rounded panel: a tint whose opacity runs from fillTop to fillBot,
// and a 1 px hairline that is brighter along the top edge
void panel(int x, int y, int w, int h, int r, const Rgb& fill, float fillTop, float fillBot,
           const Rgb& edge, float edgeA, float topA, uint16_t flatFill, uint16_t flatEdge) {
  if (!s_fx) {
    spr.fillRoundRect(x, y, w, h, r, flatEdge);
    spr.fillRoundRect(x + 1, y + 1, w - 2, h - 2, r > 1 ? r - 1 : r, flatFill);
    return;
  }
  const float cx = x + w * 0.5f, cy = y + h * 0.5f, hw = w * 0.5f, hh = h * 0.5f;
  for (int j = y; j < y + h; j++) {
    const float t = h > 1 ? (float)(j - y) / (h - 1) : 0;
    const float fa = fillTop + (fillBot - fillTop) * t;
    const float ea = edgeA + (topA - edgeA) * clamp01(1.0f - (float)(j - y) / (r + 1));
    for (int i = x; i < x + w; i++) {
      const float d = rrDist(i + 0.5f, j + 0.5f, cx, cy, hw, hh, (float)r);
      if (d > 0.5f) continue;
      blend(i, j, fill, fa * clamp01(0.5f - d));
      const float ring = clamp01(1.0f - fabsf(d + 0.5f));
      if (ring > 0) blend(i, j, edge, ea * ring);
    }
  }
}

const uint16_t FLAT_GLASS = RGB565(11, 11, 11), FLAT_EDGE = RGB565(24, 24, 24);

// Glass opacities: fill gradient top -> bottom, hairline sides -> top edge
const float GLASS_FILL_TOP = 0.0475f, GLASS_FILL_BOT = 0.025f;
const float GLASS_EDGE = 0.075f, GLASS_EDGE_TOP = 0.15f;

void glass(int x, int y, int w, int h, int r = 9, uint16_t edge = 0, float edgeBoost = 1.0f) {
  const Rgb e = edge ? rgbOf565(edge) : WHITE;
  panel(x, y, w, h, r, WHITE, GLASS_FILL_TOP, GLASS_FILL_BOT, e, GLASS_EDGE * edgeBoost,
        GLASS_EDGE_TOP * edgeBoost, FLAT_GLASS, edge ? edge : FLAT_EDGE);
}

// Darker chip inside a glass panel (the shell prompt pill)
void chip(int x, int y, int w, int h) {
  panel(x, y, w, h, h / 2, BLACK, 0.55f, 0.55f, WHITE, 0.10f, 0.16f, RGB565(10, 10, 10), RGB565(40, 40, 40));
}

// Status dot with a soft outer glow in its own colour
void glowDot(int cx, int cy, uint16_t col, float r = 2.6f, float glowR = 8.0f, float glowA = 0.42f) {
  if (!s_fx) {
    spr.fillCircle(cx, cy, (int)r, col);
    return;
  }
  const Rgb c = rgbOf565(col);
  const float fx = cx + 0.5f, fy = cy + 0.5f;
  const int R = (int)glowR + 1;
  for (int j = cy - R; j <= cy + R; j++)
    for (int i = cx - R; i <= cx + R; i++) {
      const float dx = i + 0.5f - fx, dy = j + 0.5f - fy;
      const float d = sqrtf(dx * dx + dy * dy);
      if (d < glowR) {
        const float g = 1.0f - d / glowR;
        blend(i, j, c, glowA * g * g);
      }
      blend(i, j, c, clamp01(r + 0.5f - d));
    }
}

// ---------------------------------------------------------------- helpers ----

void fMono() { spr.setTextFont(1); spr.setTextSize(1); }   // GLCD 6x8, the terminal grid
void fMono2() { spr.setTextFont(1); spr.setTextSize(2); }  // same grid at 12x16, for reading from afar
// Free fonts are scaled by the text size too, so reset it first
void fName() { spr.setTextSize(1); spr.setFreeFont(&FreeMonoBold9pt7b); }    // host names (detail)
void fBig() { spr.setTextSize(1); spr.setFreeFont(&FreeMonoBold12pt7b); }    // card names, detail CPU
void fHuge() { spr.setTextSize(1); spr.setFreeFont(&FreeMonoBold18pt7b); }   // glance values, digits 23 px

void text(const char* s, int x, int y, uint16_t col, uint8_t datum = TL_DATUM) {
  spr.setTextColor(col);           // transparent background
  spr.setTextDatum(datum);
  spr.drawString(s, x, y);
}

// Draw s at (x, y) and return the x just after it
int textAt(const char* s, int x, int y, uint16_t col) {
  text(s, x, y, col);
  return x + spr.textWidth(s);
}

// Copy s into out, shortened with ".." so it fits maxW pixels in the current font
void fit(char* out, size_t n, const char* s, int maxW) {
  strlcpy(out, s, n);
  if (spr.textWidth(out) <= maxW) return;
  char tmp[48];
  size_t len = strlen(out);
  while (len > 0) {
    out[--len] = '\0';
    snprintf(tmp, sizeof(tmp), "%s..", out);
    if (spr.textWidth(tmp) <= maxW || len == 0) break;
  }
  strlcpy(out, tmp, n);
}

uint16_t levelColor(float v, float warn, float crit) {
  if (isnan(v)) return COLOR_DIM;
  if (v >= crit) return COLOR_CRIT;
  if (v >= warn) return COLOR_WARN;
  return colorOk;
}

uint16_t stateColor(NodeState s) {
  switch (s) {
    case NodeState::Up: return colorOk;
    case NodeState::Down: return COLOR_CRIT;
    default: return COLOR_DIM;
  }
}

// CLI separator: "- - - -"
void dashes(int x0, int x1, int y, uint16_t col = COLOR_TRACK) {
  for (int x = x0; x < x1; x += 5) spr.drawFastHLine(x, y, x + 2 < x1 ? 2 : x1 - x, col);
}

const uint16_t STALE = RGB565(0x52, 0x52, 0x52);   // filled bar cells of old data

// "[#####.....]" bar on the text grid: full cells like CP437's block, empty
// cells as a dim checker like its light shade. Returns the x after the "]".
int asciiBar(int x, int y, int cells, float pct, uint16_t col) {
  x = textAt("[", x, y, COLOR_MUTED);
  int filled = 0;
  if (!isnan(pct) && pct > 0) {
    filled = (int)lroundf((pct > 100 ? 100 : pct) * cells / 100.0f);
    if (filled < 1) filled = 1;                  // anything above zero shows
  }
  for (int k = 0; k < cells; k++) {
    const int cx = x + k * CW;
    if (k < filled) {
      spr.fillRect(cx, y, CW - 1, 7, col);
    } else {
      for (int yy = 0; yy < 7; yy++)
        for (int xx = 0; xx < CW - 1; xx++)
          if (((xx + yy) & 1) == 0) spr.drawPixel(cx + xx, y + yy, COLOR_DIM);
    }
  }
  return textAt("]", x + cells * CW, y, COLOR_MUTED);
}

void pctStr(char* b, size_t n, float v) {
  if (isnan(v)) strlcpy(b, "--", n);
  else snprintf(b, n, "%d%%", (int)lroundf(v));
}

void rateStr(char* b, size_t n, float bps) {
  if (isnan(bps)) { strlcpy(b, "--", n); return; }
  static const char* const units[] = {"B/s", "kB/s", "MB/s", "GB/s"};
  int u = 0;
  while (bps >= 1000.0f && u < 3) { bps /= 1000.0f; u++; }
  snprintf(b, n, (u > 0 && bps < 10.0f) ? "%.1f %s" : "%.0f %s", bps, units[u]);
}

void uptimeStr(char* b, size_t n, float s) {
  if (isnan(s) || s < 0 || s >= 4.0e9f) { strlcpy(b, "--", n); return; }   // 4e9: past unsigned long
  const unsigned long t = (unsigned long)s;
  const unsigned long d = t / 86400, h = (t % 86400) / 3600, m = (t % 3600) / 60;
  if (d > 0) snprintf(b, n, "%lud %luh", d, h);
  else if (h > 0) snprintf(b, n, "%luh %lum", h, m);
  else snprintf(b, n, "%lum", m);
}

void durationStr(char* b, size_t n, uint32_t ms) {
  const unsigned long s = ms / 1000;
  if (s < 60) snprintf(b, n, "%lus", s);
  else if (s < 3600) snprintf(b, n, "%lum", s / 60);
  else if (s < 86400) snprintf(b, n, "%luh %lum", s / 3600, (s % 3600) / 60);
  else snprintf(b, n, "%lud %luh", s / 86400, (s % 86400) / 3600);
}

void clockAt(char* b, size_t n, time_t t) {
  if (t <= 0) { strlcpy(b, "--:--", n); return; }
  struct tm tm;
  localtime_r(&t, &tm);
  strftime(b, n, "%H:%M", &tm);
}

void clockNow(char* b, size_t n) { clockAt(b, n, model::timeValid() ? time(nullptr) : 0); }

// "since 14:32" if the clock was set when it went down, else "for 12m"
void downStr(char* b, size_t n, const Node& node, uint32_t now, bool withDuration) {
  char dur[16];
  durationStr(dur, sizeof(dur), node.firstDownMs ? now - node.firstDownMs : 0);
  if (node.firstDownEpoch > 0) {
    char c[16];
    clockAt(c, sizeof(c), node.firstDownEpoch);
    if (withDuration) snprintf(b, n, "since %s (%s)", c, dur);
    else snprintf(b, n, "down since %s", c);
  } else {
    snprintf(b, n, withDuration ? "for %s" : "down for %s", dur);
  }
}

bool isStale(const Node& n, const Model& m, uint32_t now) {
  return n.state != NodeState::Up || m.prom != PromState::Online || !net::connected() ||
         n.metricsMs == 0 || now - n.metricsMs > STALE_AFTER_MS;
}

// Temperature right-aligned at xr in the GLCD font at size s (1 or 2):
// "52°C", the degree sign drawn as a ring. Leaves the text size at s.
void tempAt(float t, int xr, int y, uint16_t col, int s = 1) {
  spr.setTextSize(s);
  if (isnan(t)) { text("--", xr, y, col, TR_DATUM); return; }
  char b[8];
  snprintf(b, sizeof(b), "%d", (int)lroundf(t));
  text("C", xr, y, col, TR_DATUM);
  spr.drawCircle(xr - CW * s - 2 * s, y + s, s, col);
  text(b, xr - CW * s - 4 * s, y, col, TR_DATUM);
}

// Same in the 18 pt font, y is the baseline
void hugeTempAt(float t, int xr, int yb, uint16_t col) {
  fHuge();
  if (isnan(t)) { text("--", xr, yb, col, R_BASELINE); return; }
  char b[8];
  snprintf(b, sizeof(b), "%d", (int)lroundf(t));
  text("C", xr, yb, col, R_BASELINE);
  spr.drawCircle(xr - 25, yb - 19, 3, col);
  spr.drawCircle(xr - 25, yb - 19, 2, col);
  text(b, xr - 30, yb, col, R_BASELINE);
}

// Value colour for the glance views: white while fine, amber / red when not
uint16_t valueColor(float v, float warn, float crit, bool stale) {
  if (stale) return COLOR_MUTED;
  const uint16_t c = levelColor(v, warn, crit);
  return c == colorOk ? COLOR_TEXT : c;
}

// Thick version of asciiBar for the glance views: thin brackets, cells of
// 5 x h px. Spans exactly w px.
void thickBar(int x, int y, int w, int h, float pct, uint16_t col) {
  const int xr = x + w - 1;
  spr.drawFastVLine(x, y - 1, h + 2, COLOR_MUTED);
  spr.drawFastHLine(x, y - 1, 3, COLOR_MUTED);
  spr.drawFastHLine(x, y + h, 3, COLOR_MUTED);
  spr.drawFastVLine(xr, y - 1, h + 2, COLOR_MUTED);
  spr.drawFastHLine(xr - 2, y - 1, 3, COLOR_MUTED);
  spr.drawFastHLine(xr - 2, y + h, 3, COLOR_MUTED);
  const int pitch = 6, x0 = x + 4;
  const int cells = (w - 7) / pitch;
  int filled = 0;
  if (!isnan(pct) && pct > 0) {
    filled = (int)lroundf((pct > 100 ? 100 : pct) * cells / 100.0f);
    if (filled < 1) filled = 1;
  }
  for (int k = 0; k < cells; k++) {
    const int cx = x0 + k * pitch;
    if (k < filled) {
      spr.fillRect(cx, y, pitch - 1, h, col);
    } else {
      for (int yy = 0; yy < h; yy++)
        for (int xx = 0; xx < pitch - 1; xx++)
          if (((xx + yy) & 1) == 0) spr.drawPixel(cx + xx, y + yy, COLOR_DIM);
    }
  }
}

// --------------------------------------------------------------- the strips --

// Top strip: traffic lights, "user@host ~ path" pill, then status text on the right
void drawTop(const char* path, const char* right, uint16_t dotCol) {
  glass(2, 1, W - 4, TOP_H - 1, 9);

  fMono();
  char user[34];
  snprintf(user, sizeof(user), "%s@%s", cfg.promptUser, cfg.promptHost);
  char p[24];
  fit(p, sizeof(p), path, 120);
  const int pw = spr.textWidth(user) + spr.textWidth(" ~ ") + spr.textWidth(p) + 14;
  chip(6, 4, pw, 15);
  int x = textAt(user, 13, 8, COLOR_TEXT);
  x = textAt(" ~ ", x, 8, COLOR_WARN);
  textAt(p, x, 8, COLOR_MUTED);

  text(right, W - 10, 8, COLOR_MUTED, TR_DATUM);
  if (dotCol) glowDot(W - 16 - spr.textWidth(right), 11, dotCol);
}

// One key in the hint line: an arrow (1 = up, 2 = down) or a word, then a label
int hintKey(int x, uint8_t arrow, const char* key, const char* label) {
  const int y = HINT_Y;
  if (arrow == 1) spr.fillTriangle(x, y + 5, x + 6, y + 5, x + 3, y + 1, COLOR_TEXT);
  if (arrow == 2) spr.fillTriangle(x, y + 1, x + 6, y + 1, x + 3, y + 5, COLOR_TEXT);
  if (arrow) x += 10;
  if (key) x = textAt(key, x, y, COLOR_TEXT) + CW;
  return textAt(label, x, y, COLOR_MUTED) + 2 * CW;
}

// Block cursor after the hint, blinking with the 1 s refresh
void cursor(int x, uint32_t now) {
  if ((now / 1000) & 1) spr.fillRect(x, HINT_Y, CW - 1, 7, COLOR_MUTED);
}

bool troubleActive(const Model& m) { return !net::connected() || m.prom == PromState::Offline; }

// Wi-Fi or Prometheus trouble replaces the hint line. Returns true if shown.
bool drawTrouble(const Model& m) {
  char b[64];
  uint16_t col;
  if (!net::connected()) {
    if (net::everConnected()) {
      const unsigned long s = net::disconnectedForMs() / 1000;
      snprintf(b, sizeof(b), "wifi lost - reconnecting %lu:%02lu", s / 60, s % 60);
    } else {
      if (cfg.wifiSsid[0]) snprintf(b, sizeof(b), "connecting to wifi \"%s\"", cfg.wifiSsid);
      else strlcpy(b, "wifi not set up - serial: help", sizeof(b));
    }
    col = COLOR_WARN;
  } else if (m.prom == PromState::Offline) {
    char when[32];                       // "last " + 15 + " ago"
    if (m.promLastOkMs == 0) {
      strlcpy(when, "no data yet", sizeof(when));
    } else if (m.promLastOkEpoch > 0) {
      char c[16];
      clockAt(c, sizeof(c), m.promLastOkEpoch);
      snprintf(when, sizeof(when), "last %s", c);
    } else {
      char d[16];
      durationStr(d, sizeof(d), millis() - m.promLastOkMs);
      snprintf(when, sizeof(when), "last %s ago", d);
    }
    snprintf(b, sizeof(b), "prometheus offline - %s", when);
    col = COLOR_CRIT;
  } else {
    return false;
  }
  fMono();
  glowDot(7, HINT_Y + 3, col, 2.2f, 6.0f, 0.4f);
  int x = textAt("! ", 15, HINT_Y, col);
  char f[64];
  fit(f, sizeof(f), b, W - 8 - x);
  text(f, x, HINT_Y, col);
  return true;
}

// Right side of the top strip: "4/5 up  14:37", dot colour = overall health
uint16_t healthStr(char* b, size_t n, const Model& m) {
  const int up = model::upCount();
  bool anyDown = false;
  for (int i = 0; i < m.count; i++) anyDown |= m.nodes[i].state == NodeState::Down;
  char c[16];
  clockNow(c, sizeof(c));
  snprintf(b, n, "%d/%d up  %s", up, m.count, c);
  return anyDown ? COLOR_CRIT : (m.count > 0 && up == m.count ? colorOk : COLOR_DIM);
}

// --------------------------------------------------------------- overview ----

const int CARD_GAP = 4;
void nodePanel(const Node& n, const Model& m, uint32_t now);   // detail section

// The overview is meant to be read from across the room (~1 m): host names,
// up/down and CPU / RAM / DSK / TMP only, at 16 px and more. Everything else
// is on the detail screen, one button press away.

struct Metric {
  const char* label;
  float v;        // shown value (% or °C)
  float bar;      // bar fill in %
  uint16_t col;   // bar colour
  uint16_t vcol;  // value colour
  bool temp;
};

void metricsOf(const Node& n, bool stale, Metric out[4]) {
  const float tBar = isnan(n.temp) ? NAN : n.temp * 100.0f / cfg.tempBarMaxC;
  out[0] = {"cpu", n.cpu, n.cpu, levelColor(n.cpu, cfg.warnPct, cfg.critPct), valueColor(n.cpu, cfg.warnPct, cfg.critPct, stale), false};
  out[1] = {"ram", n.mem, n.mem, levelColor(n.mem, cfg.warnPct, cfg.critPct), valueColor(n.mem, cfg.warnPct, cfg.critPct, stale), false};
  out[2] = {"dsk", n.disk, n.disk, levelColor(n.disk, cfg.warnPct, cfg.critPct), valueColor(n.disk, cfg.warnPct, cfg.critPct, stale), false};
  out[3] = {"tmp", n.temp, tBar, levelColor(n.temp, cfg.tempWarnC, cfg.tempCritC),
            valueColor(n.temp, cfg.tempWarnC, cfg.tempCritC, stale), true};
  if (stale)
    for (int k = 0; k < 4; k++) out[k].col = STALE;
}

const char* stateWord(const Node& n, bool stale) {
  if (n.state == NodeState::Down) return "down";
  if (n.state == NodeState::Up) return stale ? "stale" : "online";
  return "wait";
}

// One node on the whole screen: name and state, then a 2 x 2 grid of big
// values with thick bars
void glancePanel(const Node& n, const Model& m, int y0, int y1, uint32_t now) {
  const bool stale = isStale(n, m, now);
  const bool down = n.state == NodeState::Down;
  char b[48];
  glass(4, y0, W - 8, y1 - y0, 10, down ? COLOR_CRIT : 0, down ? 1.6f : 1.0f);
  const int lx = 14, rx = W - 14;

  // dot, name (18 pt), state word on the right
  const int nb = y0 + 27;                        // name baseline
  glowDot(lx + 4, nb - 9, stateColor(n.state), 3.4f, 11.0f, 0.5f);
  fMono2();
  const char* st = stateWord(n, stale);
  const int sw = spr.textWidth(st);
  text(st, rx, nb - 14, down ? COLOR_CRIT : (n.state == NodeState::Up && !stale ? colorOk : COLOR_MUTED), TR_DATUM);
  fHuge();
  char name[24];
  fit(name, sizeof(name), n.name, rx - sw - 12 - (lx + 16));
  text(name, lx + 16, nb, n.state == NodeState::Unknown ? COLOR_MUTED : COLOR_TEXT, L_BASELINE);
  const int dy = y0 + 36;
  dashes(lx, rx, dy);

  const int gy = dy + 6;
  if (down) {
    fHuge();
    text("DOWN", lx, gy + 30, COLOR_CRIT, L_BASELINE);
    fMono2();
    downStr(b, sizeof(b), n, now, false);
    text(b + 5, lx, gy + 44, COLOR_CRIT);          // "since 14:32" / "for 12m"
    if (n.firstDownEpoch > 0) {
      char d[16];
      durationStr(d, sizeof(d), n.firstDownMs ? now - n.firstDownMs : 0);
      snprintf(b, sizeof(b), "(%s)", d);
      text(b, rx, gy + 44, COLOR_MUTED, TR_DATUM);
    }
    return;
  }
  if (n.state == NodeState::Unknown) {
    fMono2();
    text("waiting for data...", lx, gy + 20, COLOR_MUTED);
    return;
  }

  Metric mt[4];
  metricsOf(n, stale, mt);
  const int gap = 20, colW = (rx - lx - gap) / 2;
  const int pitchY = (y1 - 6 - gy) / 2;
  for (int k = 0; k < 4; k++) {
    const int cx = lx + (k % 2) * (colW + gap), cy = gy + (k / 2) * pitchY;
    const int xr = cx + colW, vb = cy + 24;        // value baseline
    fMono2();
    text(mt[k].label, cx, vb - 14, COLOR_MUTED);
    if (mt[k].temp) {
      hugeTempAt(mt[k].v, xr, vb, mt[k].vcol);
    } else {
      pctStr(b, sizeof(b), mt[k].v);
      fHuge();
      text(b, xr, vb, mt[k].vcol, R_BASELINE);
    }
    thickBar(cx, vb + 6, colW, 8, mt[k].bar, mt[k].col);
  }
}

// One node of two or three: name, then the four values in a row. The bars
// only fit when the card is tall enough (two nodes).
void nodeCard(const Node& n, const Model& m, int x, int y, int w, int h, uint32_t now) {
  const bool stale = isStale(n, m, now);
  const bool down = n.state == NodeState::Down;
  char b[48];
  glass(x, y, w, h, 9, down ? COLOR_CRIT : 0, down ? 1.6f : 1.0f);
  const int lx = x + 9, rx = x + w - 9;
  const bool bars = h >= 60;

  const int nb = y + (bars ? 21 : 19);           // name baseline
  glowDot(lx + 3, nb - 6, stateColor(n.state), 3.0f, 9.0f, 0.45f);
  fMono();
  const char* st = stateWord(n, stale);
  // "online" is implied by the values, "down" by the line below
  const bool showSt = (n.state != NodeState::Up && !down) || (n.state == NodeState::Up && stale);
  if (showSt)
    text(st, rx, nb - 8, down ? COLOR_CRIT : COLOR_MUTED, TR_DATUM);
  fBig();
  char name[24];
  fit(name, sizeof(name), n.name, rx - (lx + 13) - (showSt ? spr.textWidth(st) + 30 : 0));
  text(name, lx + 13, nb, n.state == NodeState::Unknown ? COLOR_MUTED : COLOR_TEXT, L_BASELINE);

  const int vy = y + h - (bars ? 30 : 20);       // top of the 16 px values
  if (down) {
    fMono2();
    downStr(b, sizeof(b), n, now, false);
    text(b, lx, vy, COLOR_CRIT);
    return;
  }
  if (n.state == NodeState::Unknown) {
    fMono2();
    text("waiting...", lx, vy, COLOR_MUTED);
    return;
  }

  Metric mt[4];
  metricsOf(n, stale, mt);
  const int colW = (rx - lx + 8) / 4;
  for (int k = 0; k < 4; k++) {
    const int cx = lx + k * colW, xr = cx + colW - 8;
    fMono();
    text(mt[k].label, cx, vy + 7, COLOR_MUTED);
    if (mt[k].temp) {
      tempAt(mt[k].v, xr, vy, mt[k].vcol, 2);
    } else {
      fMono2();
      pctStr(b, sizeof(b), mt[k].v);
      text(b, xr, vy, mt[k].vcol, TR_DATUM);
    }
    if (bars) thickBar(cx, vy + 20, colW - 8, 5, mt[k].bar, mt[k].col);
  }
}

void drawOverview(const Model& m, uint32_t now) {
  char b[40];
  const uint16_t dot = healthStr(b, sizeof(b), m);
  drawTop("status", b, dot);

  const int perPage = 3;
  const int pages = m.count == 0 ? 1 : (m.count + perPage - 1) / perPage;
  if (pages <= 1) {
    s_page = 0;
  } else if (now - s_pageAt >= OVERVIEW_PAGE_MS) {
    s_page = (s_page + 1) % pages;
    s_pageAt = now;
  }
  if (s_page >= pages) s_page = 0;

  // The hint line only shows for trouble or paging; otherwise the cards get it
  const bool hintLine = troubleActive(m) || pages > 1;
  const int y1 = hintLine ? MAIN_B : H - 4;

  // One node gets the glance panel, two or three get stacked cards
  if (m.count == 0) {
    glass(4, MAIN_Y + 20, W - 8, 70, 10);
    fMono();
    char q[96];
    const char* l1;
    const char* l2;
    if (!cfg.promHost[0]) {                      // generic build, not set up yet
      l1 = "$ prometheus not set up yet";
      l2 = "hold the upper button 5 s: settings";
    } else if (m.prom == PromState::Online) {
      snprintf(q, sizeof(q), "$ query up{job=\"%s\"}", cfg.promJob);
      l1 = q;
      l2 = "no nodes found - check prom_job";
    } else {
      l1 = "$ connect prometheus";
      l2 = "waiting for prometheus...";
    }
    text(l1, 16, MAIN_Y + 36, COLOR_MUTED);
    text(l2, 16, MAIN_Y + 52, COLOR_TEXT);
  } else if (m.count == 1) {
    glancePanel(m.nodes[0], m, MAIN_Y, y1, now);
  } else {
    const int rows = m.count < perPage ? m.count : perPage;   // same card size on every page
    const int cardH = (y1 - MAIN_Y - (rows - 1) * CARD_GAP) / rows;
    for (int k = 0; k < rows; k++) {
      const int i = s_page * perPage + k;
      if (i >= m.count) break;
      nodeCard(m.nodes[i], m, 4, MAIN_Y + k * (cardH + CARD_GAP), W - 8, cardH, now);
    }
  }

  if (drawTrouble(m)) return;
  if (pages > 1) {
    fMono();
    int x = textAt("> ", 4, HINT_Y, colorOk);
    x = hintKey(x, 1, nullptr, "last");
    x = hintKey(x, 2, nullptr, "first node");
    snprintf(b, sizeof(b), "pg %d/%d", s_page + 1, pages);
    text(b, W - 6, HINT_Y, COLOR_MUTED, TR_DATUM);
  }
}

// ----------------------------------------------------------------- detail ----

// CPU history as block columns, like the ▁▂▃▅▇ characters: 8 levels,
// right-aligned so the newest value sits at the edge
int sparkPitch(int w) { return w / SPARK_POINTS > 1 ? w / SPARK_POINTS : 2; }

void blockSpark(const Node& n, int x, int y, int w, int h, bool stale) {
  const int pitch = sparkPitch(w);
  const int x0 = x + w - pitch * SPARK_POINTS;
  const int base = y + h;
  bool any = false;
  for (int k = 0; k < SPARK_POINTS; k++) {
    const int cx = x0 + k * pitch;
    float v = n.spark[k];
    if (isnan(v)) {
      spr.drawPixel(cx + pitch / 2, base - 1, COLOR_DIM);
      continue;
    }
    any = true;
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    int lvl = (int)ceilf(v * 8 / 100.0f);
    if (lvl < 1) lvl = 1;
    const int bh = lvl * h / 8;
    spr.fillRect(cx, base - bh, pitch - 1, bh, stale ? STALE : levelColor(v, cfg.warnPct, cfg.critPct));
  }
  if (!any) text("no history yet", x + w / 2, y + h / 2 - 4, COLOR_MUTED, TC_DATUM);
}

void detailBar(int x, int y, const char* label, float v, float barPct, uint16_t col, bool stale, bool temp) {
  textAt(label, x, y, COLOR_MUTED);
  const int end = asciiBar(x + 4 * CW, y, 12, barPct, stale ? STALE : col);
  const uint16_t vc = stale ? COLOR_MUTED : COLOR_TEXT;
  if (temp) {
    tempAt(v, end + 5 * CW, y, vc);
  } else {
    char b[8];
    pctStr(b, sizeof(b), v);
    text(b, end + 5 * CW, y, vc, TR_DATUM);
  }
}

// The big glass panel with everything about one node (detail screen, and the
// overview when there is only one node)
void nodePanel(const Node& n, const Model& m, uint32_t now) {
  const bool stale = isStale(n, m, now);
  const bool down = n.state == NodeState::Down;
  const uint16_t vc = stale ? COLOR_MUTED : COLOR_TEXT;
  char b[48];

  glass(4, MAIN_Y, W - 8, MAIN_B - MAIN_Y, 10, down ? COLOR_CRIT : 0, down ? 1.6f : 1.0f);
  const int lx = 14, rx = W - 14;

  // "> hostname" and its state
  fName();
  const int nx = textAt(">", lx, MAIN_Y + 6, colorOk) + 4;
  char name[24];
  fit(name, sizeof(name), n.name, 150);
  text(name, nx, MAIN_Y + 6, COLOR_TEXT);
  fMono();
  const char* st = down ? "down" : (n.state == NodeState::Up ? (stale ? "stale" : "online") : "unknown");
  text(st, rx, MAIN_Y + 9, down ? COLOR_CRIT : (stale ? COLOR_MUTED : colorOk), TR_DATUM);
  glowDot(rx - spr.textWidth(st) - 7, MAIN_Y + 12, stateColor(n.state));
  dashes(lx, rx, MAIN_Y + 24);

  // CPU now + history
  const int sy = MAIN_Y + 31;
  text("cpu", lx, sy, COLOR_MUTED);
  if (down) {
    fBig();
    text("DOWN", lx, sy + 11, COLOR_CRIT);
  } else {
    if (isnan(n.cpu)) strlcpy(b, "--", sizeof(b));
    else snprintf(b, sizeof(b), "%d%%", (int)lroundf(n.cpu));
    fBig();
    text(b, lx, sy + 11, stale ? COLOR_MUTED : levelColor(n.cpu, cfg.warnPct, cfg.critPct));
  }
  fMono();
  const int spX = 96, spW = rx - spX;
  snprintf(b, sizeof(b), "-%dm", SPARKLINE_MINUTES);
  text(b, spX + spW - sparkPitch(spW) * SPARK_POINTS, sy, COLOR_MUTED);
  text("now", rx, sy, COLOR_MUTED, TR_DATUM);
  blockSpark(n, spX, sy + 10, spW, 24, stale);
  dashes(lx, rx, sy + 40);

  // RAM / DISK / TEMP bars, load and network beside them
  const int ry = sy + 47;
  if (down) {
    downStr(b, sizeof(b), n, now, false);
    text(b, lx, ry, COLOR_CRIT);
  } else {
    detailBar(lx, ry, "ram", n.mem, n.mem, levelColor(n.mem, cfg.warnPct, cfg.critPct), stale, false);
  }
  detailBar(lx, ry + 11, "dsk", n.disk, n.disk, levelColor(n.disk, cfg.warnPct, cfg.critPct), stale, false);
  detailBar(lx, ry + 22, "tmp", n.temp, n.temp * 100.0f / cfg.tempBarMaxC,
            levelColor(n.temp, cfg.tempWarnC, cfg.tempCritC), stale, true);

  const int cx = 196;
  text("ld", cx, ry, COLOR_MUTED);
  if (isnan(n.load1)) strlcpy(b, "--", sizeof(b));
  else snprintf(b, sizeof(b), "%.2f %.2f", n.load1, n.load5);
  int x = textAt(b, cx + 3 * CW, ry, vc);
  if (!isnan(n.cores) && !isnan(n.load1)) {
    snprintf(b, sizeof(b), "/%d", (int)n.cores);
    text(b, x, ry, COLOR_MUTED);
  }
  text("rx", cx, ry + 11, COLOR_MUTED);
  rateStr(b, sizeof(b), n.rxBps);
  text(b, cx + 3 * CW, ry + 11, vc);
  text("tx", cx, ry + 22, COLOR_MUTED);
  rateStr(b, sizeof(b), n.txBps);
  text(b, cx + 3 * CW, ry + 22, vc);

  // uptime, data age
  dashes(lx, rx, ry + 35);
  char u[16];
  uptimeStr(u, sizeof(u), n.uptimeS);
  snprintf(b, sizeof(b), "uptime %s", u);
  text(b, lx, ry + 41, COLOR_MUTED);
  if (n.metricsMs) {
    durationStr(u, sizeof(u), now - n.metricsMs);
    snprintf(b, sizeof(b), "updated %s ago", u);
  } else {
    strlcpy(b, "no data yet", sizeof(b));
  }
  text(b, rx, ry + 41, stale ? COLOR_WARN : COLOR_MUTED, TR_DATUM);
}

void drawDetail(const Model& m, int idx, uint32_t now) {
  char b[32], c[16];
  clockNow(c, sizeof(c));
  snprintf(b, sizeof(b), "%d/%d  %s", idx + 1, m.count, c);
  drawTop(m.nodes[idx].name, b, 0);
  nodePanel(m.nodes[idx], m, now);

  if (drawTrouble(m)) return;
  fMono();
  int x = textAt("> ", 4, HINT_Y, colorOk);
  x = hintKey(x, 1, nullptr, "prev");
  x = hintKey(x, 2, nullptr, "next");
  x = hintKey(x, 0, "hold", "back");
  cursor(x - CW, now);
}

// ------------------------------------------------------------------ alert ----

void drawAlert(const Model& m, uint32_t now) {
  int down = 0;
  for (int i = 0; i < m.count; i++) down += m.nodes[i].state == NodeState::Down;
  char b[48], c[16];
  clockNow(c, sizeof(c));
  drawTop("alerts", c, COLOR_CRIT);

  // Big enough to read from across the room: 18 pt header, names at 16 px
  const int lx = 14, rx = W - 14;
  const int rowH = 24, top = MAIN_Y + 45;
  const int maxRows = (MAIN_B - 4 - top) / rowH;
  const int rows = down > maxRows ? maxRows - 1 : down;   // leave room for "+N more"
  const int lines = rows + (down > rows ? 1 : 0);
  glass(4, MAIN_Y, W - 8, top - MAIN_Y + lines * rowH + 2, 10, COLOR_CRIT, 2.0f);   // fits the list
  glowDot(lx + 4, MAIN_Y + 18, COLOR_CRIT, 3.4f, 12.0f, 0.5f);
  if (down == 1) strlcpy(b, "node down", sizeof(b));
  else snprintf(b, sizeof(b), "%d nodes down", down);
  fHuge();
  text(b, lx + 16, MAIN_Y + 27, COLOR_CRIT, L_BASELINE);
  dashes(lx, rx, MAIN_Y + 36);

  int shown = 0;
  for (int i = 0; i < m.count && shown < rows; i++) {
    const Node& n = m.nodes[i];
    if (n.state != NodeState::Down) continue;
    const int y = top + shown * rowH;
    fMono();
    downStr(b, sizeof(b), n, now, true);
    const int dw = spr.textWidth(b);
    text(b, rx, y + 5, COLOR_MUTED, TR_DATUM);
    fMono2();
    text(">", lx, y, COLOR_CRIT);
    char name[24];
    fit(name, sizeof(name), n.name, rx - dw - 8 - (lx + 2 * 12));
    text(name, lx + 2 * 12, y, COLOR_TEXT);
    shown++;
  }
  if (down > shown) {
    fMono2();
    snprintf(b, sizeof(b), "+%d more", down - shown);
    text(b, lx + 2 * 12, top + shown * rowH, COLOR_MUTED);
  }

  if (drawTrouble(m)) return;
  fMono();
  int x = textAt("> ", 4, HINT_Y, COLOR_CRIT);
  x = hintKey(x, 0, "any key", "acknowledge");
  cursor(x - CW, now);
}

// ------------------------------------------------------------------- boot ----

// 5x5 letters, drawn as characters on the text grid
struct Letter { char c; const char* rows[5]; };
const Letter LOGO_FONT[] = {
    {'H', {"#...#", "#...#", "#####", "#...#", "#...#"}},
    {'O', {".###.", "#...#", "#...#", "#...#", ".###."}},
    {'M', {"#...#", "##.##", "#.#.#", "#...#", "#...#"}},
    {'E', {"#####", "#....", "####.", "#....", "#####"}},
    {'L', {"#....", "#....", "#....", "#....", "#####"}},
    {'A', {".###.", "#...#", "#####", "#...#", "#...#"}},
    {'B', {"####.", "#...#", "####.", "#...#", "####."}},
};

bool logoCell(const char* word, int col, int row) {
  if (col < 0 || row < 0 || row > 4) return false;
  const int li = col / 6, k = col % 6;
  if (k == 5 || li >= (int)strlen(word)) return false;
  for (const Letter& f : LOGO_FONT)
    if (f.c == word[li]) return f.rows[row][k] == '#';
  return false;
}

// Splash banner: rows fade from white to dark grey and to lighter characters,
// like a terminal splash screen; a '.' floor line underneath
void asciiLogo(const char* word, int x, int y) {
  static const char shade[5] = {'#', '#', '#', '%', '%'};
  static const uint16_t tone[5] = {RGB565(0xE6, 0xE6, 0xE6), RGB565(0xC4, 0xC4, 0xC4),
                                   RGB565(0xA0, 0xA0, 0xA0), RGB565(0x7C, 0x7C, 0x7C),
                                   RGB565(0x5A, 0x5A, 0x5A)};
  fMono();
  const int cols = (int)strlen(word) * 6 - 1;
  char s[2] = {0, 0};
  for (int r = 0; r < 5; r++)
    for (int c = 0; c < cols; c++) {
      if (!logoCell(word, c, r)) continue;
      s[0] = shade[r];
      text(s, x + c * CW, y + r * 8, tone[r]);
    }
  for (int c = 0; c < cols; c += 2) text(".", x + c * CW, y + 5 * 8, COLOR_DIM);
}

// Also an orientation check: the labels on the right must point at the two
// buttons and the USB-C port. Pressing a button highlights its label.
void edgeLabel(const char* s, int y, bool hot) {
  const uint16_t col = hot ? colorOk : COLOR_MUTED;
  fMono();
  text(s, W - 12, y, col, MR_DATUM);
  spr.fillTriangle(W - 8, y - 4, W - 8, y + 4, W - 3, y, col);
  if (hot) glowDot(W - 6, y, colorOk, 0.1f, 9.0f, 0.35f);
}

void drawBoot(uint32_t now) {
  char b[72];
  asciiLogo("HOMELAB", 8, 16);
  fMono();
  int x = textAt("display ", 8, 66, COLOR_MUTED);
  text("v" FW_VERSION, x, 66, colorOk);

  const int ty = 84;
  x = textAt("$ ", 8, ty, colorOk);
  x = textAt("wifi ", x, ty, COLOR_TEXT);
  if (net::connected()) text(WiFi.localIP().toString().c_str(), x + CW, ty, colorOk);
  else text("connecting...", x + CW, ty, COLOR_WARN);
  snprintf(b, sizeof(b), "  ssid  %s", cfg.wifiSsid[0] ? cfg.wifiSsid : "not set");
  text(b, 8, ty + 10, COLOR_MUTED);
  x = textAt("$ ", 8, ty + 22, colorOk);
  x = textAt("prom ", x, ty + 22, COLOR_TEXT);
  if (cfg.promHost[0]) snprintf(b, sizeof(b), "%s:%d", cfg.promHost, cfg.promPort);
  else strlcpy(b, "not set", sizeof(b));
  text(b, x + CW, ty + 22, COLOR_MUTED);
  x = textAt("$ ", 8, ty + 32, colorOk);
#if ENABLE_ARDUINO_OTA
  x = textAt("ota  ", x, ty + 32, COLOR_TEXT);
  if (strlen(cfg.otaPass) >= OTA_PASS_MIN) snprintf(b, sizeof(b), "%s.local", cfg.hostname);
  else strlcpy(b, "off - set ota_pass", sizeof(b));
#else
  x = textAt("name ", x, ty + 32, COLOR_TEXT);
  strlcpy(b, cfg.hostname, sizeof(b));
#endif
  text(b, x + CW, ty + 32, COLOR_MUTED);

  dashes(8, 230, ty + 44);
  text("# arrows should point at the buttons", 8, ty + 50, COLOR_MUTED);
  text("# and usb-c. upside down? set rotation", 8, ty + 60, COLOR_MUTED);
  text("# hold prev 5 s: wi-fi setup", 8, ty + 70, COLOR_MUTED);
  cursor(8 + 24 * CW, now);

  snprintf(b, sizeof(b), "prev  GPIO%d", cfg_store::upperButtonPin());
  edgeLabel(b, 8, s_bootKey == 1);
  edgeLabel("USB-C", H / 2, false);
  snprintf(b, sizeof(b), "next  GPIO%d", cfg_store::lowerButtonPin());
  edgeLabel(b, H - 9, s_bootKey == 2);
}

// ------------------------------------------------------------------ night ----

// From night_start to night_end (local time) a looping animation
// replaces the stats. A button press shows the stats for night_wake minutes.
// night_saver picks the animation; 0 = a random one each time it starts.
//   2  cube grid      (night_savers.h)
//   3  square tunnel
//   4  infinite zoom
// 1 was a pixel-art runner until 1.9.0: a saved 1 now means random too.

const uint8_t NIGHT_SAVER_FIRST = 2, NIGHT_SAVER_LAST = 4;

bool nightHours() {
  if (!cfg.nightMode || cfg.nightStart == cfg.nightEnd || !model::timeValid()) return false;
  const time_t t = time(nullptr);
  struct tm tm;
  localtime_r(&t, &tm);
  const int h = tm.tm_hour;
  if (cfg.nightStart > cfg.nightEnd) return h >= cfg.nightStart || h < cfg.nightEnd;   // over midnight
  return h >= cfg.nightStart && h < cfg.nightEnd;
}

// Night hours and no button press within night_wake minutes (alerts are checked in render)
bool nightAnim(uint32_t now) {
  return nightHours() && (s_lastPress == 0 || now - s_lastPress >= cfg.nightWakeMin * 60000UL);
}

// The savers draw into a grey buffer (night_savers.h), which is then tinted
// from COLOR_BG to white and copied into the frame
void drawGraySaver(uint32_t now) {
  const size_t n = (size_t)W * H;
  if (!s_gray) s_gray = (uint8_t*)(psramFound() ? ps_malloc(n) : malloc(n));
  if (!s_gray) return;                             // no memory: just the clock on black
  memset(s_gray, 0, n);
  saver::Gray g = {s_gray, W, H};
  const float sec = (now - s_saverT0) / 1000.0f;
  if (s_saver == 2) saver::cubeGrid(g, sec);
  else if (s_saver == 3) saver::squareTunnel(g, sec);
  else saver::infiniteZoom(g, sec, s_saverSeed);

  static uint16_t lut[256];                        // grey -> RGB565, byte-swapped like the sprite
  static bool lutOk = false;
  if (!lutOk) {
    const uint16_t bg = COLOR_BG;
    const int r = (bg >> 11) & 31, gr = (bg >> 5) & 63, b = bg & 31;
    for (int v = 0; v < 256; v++) {
      const uint16_t c = (uint16_t)(((r + (31 - r) * v / 255) << 11) | ((gr + (63 - gr) * v / 255) << 5) |
                                    (b + (31 - b) * v / 255));
      lut[v] = (uint16_t)((c >> 8) | (c << 8));
    }
    lutOk = true;
  }
  uint16_t* fb = spr.getColorDepth() == 16 ? (uint16_t*)spr.getPointer() : nullptr;
  if (fb) {
    for (size_t i = 0; i < n; i++) fb[i] = lut[s_gray[i]];
  } else {                                         // 8-bit sprite: pixel by pixel
    for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++) {
        const uint8_t v = s_gray[y * W + x];
        if (v) spr.drawPixel(x, y, (uint16_t)((lut[v] >> 8) | (lut[v] << 8)));
      }
  }
}

// The night animation starts fresh (night begins, or it returns after a
// button press or an alert): pick the saver
void nightStart(uint32_t now) {
  s_saverT0 = now;
  s_saverSeed = (uint32_t)random(0x7FFFFFFF) | 1;
  if (cfg.nightSaver >= NIGHT_SAVER_FIRST && cfg.nightSaver <= NIGHT_SAVER_LAST) {
    s_saver = cfg.nightSaver;
  } else {                                         // random, but never the same one twice in a row
    uint8_t k;
    do k = (uint8_t)(NIGHT_SAVER_FIRST + random(NIGHT_SAVER_LAST - NIGHT_SAVER_FIRST + 1));
    while (k == s_saver);
    s_saver = k;
  }
  LOGF("[ui] night saver %d\n", s_saver);
}

void drawNight(const Model& m, uint32_t now) {
  spr.fillSprite(COLOR_BG);
  drawGraySaver(now);

  // Clock and overall health in the corner, hint in the other one
  char b[40], c[16];
  const uint16_t dot = healthStr(b, sizeof(b), m);
  clockNow(c, sizeof(c));
  snprintf(b, sizeof(b), "%d/%d up", model::upCount(), m.count);
  const char* hint = "any key: stats";
  fMono2();                                        // keep the text readable over the lines
  const int cw = spr.textWidth(c);
  fMono();
  spr.fillRect(0, 0, 22 + cw + 8 + spr.textWidth(b) + 6, 28, COLOR_BG);
  const int hw = spr.textWidth(hint);
  spr.fillRect(W - 6 - hw - 6, H - 14, hw + 12, 14, COLOR_BG);
  glowDot(12, 15, dot ? dot : COLOR_DIM);
  fMono2();
  int x = textAt(c, 22, 8, COLOR_MUTED);
  fMono();
  text(b, x + 8, 15, COLOR_DIM);
  text(hint, W - 6, H - 10, COLOR_DIM, TR_DATUM);
}

// ------------------------------------------------------------------ setup ----

// QR code at the left of the main area: dark modules on a light square, with
// 2 modules of quiet zone. The box fits a 29-module code (version 3), and a
// smaller one is centred in it, so the text next to it never moves.
// n = 0 draws nothing. Returns the x where the text column starts.
int qrLeft(int n, bool (*module)(int, int)) {
  const int quiet = 2;
  const int avail = H - MAIN_Y - 4;
  const int box = (avail / (29 + 2 * quiet)) * (29 + 2 * quiet);
  if (n) {
    const int sc = avail / (n + 2 * quiet);
    const int side = (n + 2 * quiet) * sc;
    const int qx = 8 + (box - side) / 2, qy = MAIN_Y + (avail - side) / 2 + 2;
    spr.fillRect(qx, qy, side, side, COLOR_TEXT);
    for (int y = 0; y < n; y++)
      for (int x = 0; x < n; x++)
        if (module(x, y)) spr.fillRect(qx + (quiet + x) * sc, qy + (quiet + y) * sc, sc, sc, COLOR_BG);
  }
  return 8 + box + 14;
}

// Setup hotspot: a QR code and the steps next to it. The code joins the
// display's own Wi-Fi network; once a phone is on it, it changes to the
// setup page's address (for phones that don't open the page by themselves).
void drawSetup(uint32_t now) {
  using portal::Stage;
  char b[48];
  const Stage st = portal::stage();
  const char* state = "hotspot on";
  uint16_t stateCol = COLOR_WARN;
  switch (st) {
    case Stage::Waiting: break;
    case Stage::Joined: state = "phone connected"; stateCol = colorOk; break;
    case Stage::Joining: state = "joining"; break;
    case Stage::Failed: state = "not joined"; stateCol = COLOR_CRIT; break;
    case Stage::Saved: state = "saved"; stateCol = colorOk; break;
  }
  drawTop("wifi-setup", state, stateCol);

  const bool showQr = st != Stage::Joining && st != Stage::Saved;
  const int tx = qrLeft(showQr ? portal::qrSize() : 0, portal::qrModule);
  glass(tx - 6, MAIN_Y + 2, W - tx + 2, H - MAIN_Y - 6, 9);
  fMono();
  int y = MAIN_Y + 10;
  int x = textAt("$ ", tx, y, colorOk);
  textAt("wifi-setup", x, y, COLOR_TEXT);
  y += 16;

  // the chosen network, quoted and cut to the column
  char net[32];
  snprintf(net, sizeof(net), "  \"%.20s%s\"", portal::ssid(), strlen(portal::ssid()) > 20 ? "~" : "");

  switch (st) {
    case Stage::Saved:
      text("saved", tx, y, colorOk);
      text("restarting and joining", tx, y + 16, COLOR_TEXT);
      text("your wi-fi...", tx, y + 26, COLOR_TEXT);
      return;
    case Stage::Joining:
      text("joining your wi-fi", tx, y, COLOR_TEXT);
      text(net, tx, y + 10, colorOk);
      text("# takes up to 20 s", tx, y + 26, COLOR_MUTED);
      text("# the phone may drop off", tx, y + 42, COLOR_MUTED);
      text("# the hotspot: that's ok", tx, y + 52, COLOR_MUTED);
      return;
    case Stage::Failed:
      if (portal::ssid()[0]) {
        text("x could not join", tx, y, COLOR_CRIT);
        text(net, tx, y + 10, COLOR_TEXT);
        text("  wrong password?", tx, y + 20, COLOR_MUTED);
      } else {
        text("x no wi-fi was picked", tx, y, COLOR_CRIT);
      }
      y += 36;
      text("try again:", tx, y, COLOR_TEXT);
      if (portal::phoneOn()) {
        text("  scan this code or", tx, y + 10, COLOR_TEXT);
        text("  open 192.168.4.1", tx, y + 20, colorOk);
      } else {
        text("  join the hotspot", tx, y + 10, COLOR_TEXT);
        snprintf(b, sizeof(b), "  %s", portal::apName());
        text(b, tx, y + 20, colorOk);
        snprintf(b, sizeof(b), "  password %s", portal::apPass());
        text(b, tx, y + 30, colorOk);
        y += 10;
      }
      y += 36;
      break;
    case Stage::Joined:
      text("v phone connected", tx, y, colorOk);
      y += 16;
      text("2 page did not open?", tx, y, COLOR_TEXT);
      text("  scan this code or", tx, y + 10, COLOR_TEXT);
      text("  open 192.168.4.1", tx, y + 20, colorOk);
      y += 34;
      text("3 pick your wi-fi, add", tx, y, COLOR_TEXT);
      text("  prometheus, save", tx, y + 10, COLOR_TEXT);
      y += 26;
      break;
    case Stage::Waiting:
      text("1 scan with the phone", tx, y, COLOR_TEXT);
      text("  camera to join", tx, y + 10, COLOR_TEXT);
      snprintf(b, sizeof(b), "  %s", portal::apName());
      text(b, tx, y + 20, colorOk);
      snprintf(b, sizeof(b), "  password %s", portal::apPass());
      text(b, tx, y + 30, colorOk);
      text("  # or type both in the", tx, y + 40, COLOR_MUTED);
      text("  # wi-fi settings", tx, y + 50, COLOR_MUTED);
      y += 64;
      text("2 the setup page opens", tx, y, COLOR_TEXT);
      y += 16;
      text("3 pick your wi-fi, save", tx, y, COLOR_TEXT);
      y += 16;
      break;
  }
  const uint32_t left = portal::closesInMs();
  if (left) {
    const unsigned long s = left / 1000;
    snprintf(b, sizeof(b), "# closes in %lu:%02lu", s / 60, s % 60);
    text(b, tx, y, COLOR_MUTED);
  }
  (void)now;
}

// ------------------------------------------------------------------- menu ----

bool menuScreen() { return s_screen == Screen::Menu || s_screen == Screen::Settings; }

void timeLeft(char* b, size_t n, uint32_t ms) {
  const unsigned long s = (ms + 999) / 1000;
  snprintf(b, n, "%lu:%02lu", s / 60, s % 60);
}

// Hold the upper button: two items, the buttons move between them, and the
// selected one opens after MENU_PICK_MS without a press.
void drawMenu(uint32_t now) {
  char b[40];
  const uint32_t idle = now - s_menuAt;
  const unsigned left = (unsigned)((MENU_PICK_MS - (idle < MENU_PICK_MS ? idle : MENU_PICK_MS) + 999) / 1000);
  snprintf(b, sizeof(b), "opens in %u s", left);
  drawTop("menu", b, COLOR_WARN);

  const bool online = net::connected();
  struct Item { const char* title; const char* desc; uint16_t descCol; };
  const Item items[2] = {
      {"settings", online ? "change them from your phone" : "needs wi-fi: pick hotspot", online ? COLOR_MUTED : COLOR_CRIT},
      {"hotspot", "new wi-fi? set it up again", COLOR_MUTED},
  };
  const int h = 58, gap = 6;
  for (int i = 0; i < 2; i++) {
    const bool sel = i == s_menuSel;
    const int y = MAIN_Y + 4 + i * (h + gap);
    glass(6, y, W - 12, h, 10, sel ? colorOk : 0, sel ? 1.6f : 1.0f);
    fMono2();
    text(sel ? ">" : " ", 18, y + 12, colorOk);
    text(items[i].title, 42, y + 12, sel ? COLOR_TEXT : COLOR_MUTED);
    fMono();
    text(items[i].desc, 42, y + 36, items[i].descCol);
    if (i == 0 && webcfg::isOpen()) {           // already open: how long still
      char t[16], o[24];
      timeLeft(t, sizeof(t), webcfg::openForMs());
      snprintf(o, sizeof(o), "open %s", t);
      text(o, W - 18, y + 12, colorOk, TR_DATUM);
    }
  }
  fMono();
  int x = textAt("> ", 4, HINT_Y, colorOk);
  x = hintKey(x, 1, nullptr, "up");
  x = hintKey(x, 2, nullptr, "down");
  x = hintKey(x, 0, "wait", "open");
  cursor(x, now);
}

// Settings picked: the address of the settings page as a QR code, with the key
// that unlocks it. Without Wi-Fi there is no page, so the screen says so.
void drawSettings(uint32_t now) {
  char b[48];
  const char* addr = webcfg::address();
  const bool online = addr[0] != '\0';
  drawTop("settings", online ? "page open" : "no wi-fi", online ? colorOk : COLOR_CRIT);

  const int tx = online ? qrLeft(webcfg::qrSize(), webcfg::qrModule) : 14;
  glass(tx - 6, MAIN_Y + 2, W - tx + 2, H - MAIN_Y - 6, 9);
  fMono();
  int y = MAIN_Y + 10;
  int x = textAt("$ ", tx, y, colorOk);
  textAt("settings", x, y, COLOR_TEXT);
  y += 16;
  if (!online) {
    text("x not on your wi-fi", tx, y, COLOR_CRIT);
    text("the settings page only works while the", tx, y + 16, COLOR_TEXT);
    text("display is on your wi-fi.", tx, y + 26, COLOR_TEXT);
    text("new wi-fi or password? hold the upper", tx, y + 42, COLOR_TEXT);
    text("button 5 s again and pick hotspot.", tx, y + 52, COLOR_TEXT);
    text("# any button: back", tx, y + 76, COLOR_MUTED);
    return;
  }
  text("1 scan with the phone", tx, y, COLOR_TEXT);
  text("  camera (same wi-fi)", tx, y + 10, COLOR_TEXT);
  y += 26;
  text("2 change and save", tx, y, COLOR_TEXT);
  y += 16;
  text("# or type in a browser:", tx, y, COLOR_MUTED);
  char a[32];
  fit(a, sizeof(a), addr, W - tx - 8);
  text(a, tx, y + 10, colorOk);
  y += 26;
  char t[16];
  timeLeft(t, sizeof(t), webcfg::openForMs());
  snprintf(b, sizeof(b), "# page closes in %s", t);
  text(b, tx, y, COLOR_MUTED);
  text("# any button: back", tx, y + 10, COLOR_MUTED);
  (void)now;
}

// While the upper button is held towards SETUP_HOLD_MS: countdown in the
// bottom line, so the long hold doesn't feel like nothing happens.
void drawHoldHint(uint32_t held) {
  if (held < 1000 || portal::active() || menuScreen()) return;
  char b[48];
  const unsigned s = (unsigned)((SETUP_HOLD_MS - (held < SETUP_HOLD_MS ? held : SETUP_HOLD_MS) + 999) / 1000);
  snprintf(b, sizeof(b), "keep holding: menu in %u s", s);
  spr.fillRect(0, HINT_Y - 4, W, H - HINT_Y + 4, COLOR_BG);
  fMono();
  text(b, 8, HINT_Y, COLOR_WARN);
}

void setBacklight(int level) {
  if (level == s_backlight) return;
  ledcWrite(0, level);
  s_backlight = level;
}

// ------------------------------------------------------------------ frame ----

void beginFrame() {
  if (s_fx && s_bg) memcpy(s_fb, s_bg, (size_t)W * H * sizeof(uint16_t));
  else spr.fillSprite(COLOR_BG);
}

void render(uint32_t now) {
  beginFrame();
  {
    ModelLock lock;
    const Model& m = model::m();
    s_seenVersion = m.version;
    bool night = false;
    if (portal::active()) {
      drawSetup(now);
    } else if (s_screen == Screen::Menu) {
      drawMenu(now);
    } else if (s_screen == Screen::Settings) {
      drawSettings(now);
    } else if (s_screen == Screen::Boot) {
      drawBoot(now);
    } else if (model::anyUnackedDown()) {
      drawAlert(m, now);
    } else if (nightAnim(now)) {
      night = true;
      s_screen = Screen::Overview;               // waking up shows the overview
      if (!s_nightOn) nightStart(now);           // fresh start: pick the saver
      drawNight(m, now);
    } else if (s_screen == Screen::Detail) {
      const int idx = model::find(s_sel);
      if (idx >= 0) {
        drawDetail(m, idx, now);
      } else {                                   // node disappeared
        s_screen = Screen::Overview;
        drawOverview(m, now);
      }
    } else {
      drawOverview(m, now);
    }
    setBacklight(night ? cfg.nightBacklight : cfg.backlight);
    s_nightOn = night;
  }
  drawHoldHint(buttons::upperHeldMs());
  spr.pushSprite(0, 0);                          // whole frame in one go
  s_lastRender = now;
  s_dirty = false;
}

}  // namespace

namespace ui {

void begin() {
  pinMode(PIN_POWER_ON, OUTPUT);                 // LCD power (needed on USB too)
  digitalWrite(PIN_POWER_ON, HIGH);

  tft.begin();
  for (size_t i = 0; i < sizeof(LCD_INIT) / sizeof(LCD_INIT[0]); i++) {
    tft.writecommand(LCD_INIT[i].cmd);
    for (int j = 0; j < (LCD_INIT[i].len & 0x7F); j++) tft.writedata(LCD_INIT[i].data[j]);
    if (LCD_INIT[i].len & 0x80) delay(120);
  }
  const uint32_t accent = strtoul(cfg.accent + 1, nullptr, 16);   // "#rrggbb"
  colorOk = RGB565((accent >> 16) & 0xFF, (accent >> 8) & 0xFF, accent & 0xFF);

  tft.setRotation(cfg.rotation);
  tft.fillScreen(TFT_BLACK);

  // Backlight via PWM (TFT_eSPI only switches it on)
  ledcSetup(0, 10000, 8);
  ledcAttachPin(PIN_LCD_BL, 0);
  setBacklight(cfg.backlight);

  spr.setAttribute(PSRAM_ENABLE, true);          // 320x170x2 = 106 KB frame buffer in PSRAM
  spr.setColorDepth(16);
  s_sprOk = spr.createSprite(W, H) != nullptr;
  if (!s_sprOk) {                                // no PSRAM? fall back to 8-bit colour
    spr.setColorDepth(8);
    s_sprOk = spr.createSprite(W, H) != nullptr;
  }
  // Glass effects need direct access to a 16-bit buffer, plus a second one
  // for the pre-rendered background
  if (GLASS_EFFECTS && s_sprOk && spr.getColorDepth() == 16) {
    s_fb = (uint16_t*)spr.getPointer();
    s_bg = (uint16_t*)ps_malloc((size_t)W * H * sizeof(uint16_t));
    s_fx = s_fb != nullptr;
    if (s_fx && s_bg) renderBackground();
  }
  LOGF("[ui] sprite %s (%s, %d bpp), glass %s\n", s_sprOk ? "ok" : "FAILED",
       psramFound() ? "PSRAM" : "no PSRAM", spr.getColorDepth(), s_fx ? (s_bg ? "on" : "on, no bg") : "off");
  s_bootStart = s_lastInput = millis();
}

void handle(Btn e) {
  if (e == Btn::None || portal::active()) return;   // setup screen: buttons do nothing
  const uint32_t now = millis();
  s_lastInput = now;
  s_dirty = true;
  const bool upper = e == Btn::UpperShort || e == Btn::UpperLong;
  const bool isLong = e == Btn::UpperLong || e == Btn::LowerLong;

  if (s_screen == Screen::Menu) {                // upper = up, lower = down; the countdown restarts
    s_menuSel = upper ? 0 : 1;
    s_menuAt = s_lastPress = now;
    return;
  }
  if (s_screen == Screen::Settings) {            // any button: back (the page stays open)
    s_screen = Screen::Overview;
    s_lastPress = now;
    return;
  }
  if (s_screen == Screen::Boot) {                // orientation check only
    s_bootKey = upper ? 1 : 2;
    return;
  }

  ModelLock lock;
  Model& m = model::m();
  const bool wasNight = !model::anyUnackedDown() && nightAnim(now);
  s_lastPress = now;                             // stats stay up for night_wake minutes
  if (model::anyUnackedDown()) {                 // any press dismisses the alert
    model::ackAllDown();
    return;
  }
  if (wasNight) {                                // first press only wakes the screen
    s_screen = Screen::Overview;
    return;
  }
  if (isLong) {
    s_screen = Screen::Overview;
    return;
  }
  if (m.count == 0) return;
  const int dir = upper ? -1 : +1;               // upper = previous, lower = next
  int idx = s_screen == Screen::Detail ? model::find(s_sel) : -1;
  if (idx < 0) idx = dir > 0 ? 0 : m.count - 1;  // from the overview: first / last node
  else idx = (idx + dir + m.count) % m.count;
  strlcpy(s_sel, m.nodes[idx].instance, sizeof(s_sel));
  s_screen = Screen::Detail;
}

void openMenu() {
  if (portal::active() || menuScreen()) return;
  s_screen = Screen::Menu;
  s_menuSel = net::connected() ? 0 : 1;          // no Wi-Fi: the hotspot is the likely reason
  s_menuAt = s_lastPress = millis();
  s_dirty = true;
  LOGF("[ui] menu\n");
}

void loop() {
  if (!s_sprOk || net::otaActive()) return;
  const uint32_t now = millis();

  if (s_screen == Screen::Menu && now - s_menuAt >= MENU_PICK_MS) {
    s_dirty = true;
    if (s_menuSel == 1) {
      LOGF("[ui] menu: hotspot\n");
      s_screen = Screen::Overview;               // shown again if the hotspot closes unused
      portal::start(true);
    } else {
      LOGF("[ui] menu: settings\n");
      webcfg::unlock();                          // without Wi-Fi yet: the code appears once it is back
      s_screen = Screen::Settings;
      s_settingsAt = now;
    }
  } else if (s_screen == Screen::Settings && (now - s_settingsAt >= SETTINGS_SCREEN_MS || !webcfg::isOpen())) {
    s_screen = Screen::Overview;
    s_dirty = true;
  }

  if (s_screen == Screen::Boot) {
    const uint32_t t = now - s_bootStart;
    if ((net::everConnected() && t >= BOOT_SCREEN_MS) || t >= BOOT_SCREEN_MAX_MS) {
      s_screen = Screen::Overview;
      s_dirty = true;
    }
  } else if (s_screen == Screen::Detail && now - s_lastInput >= IDLE_RETURN_MS) {
    s_screen = Screen::Overview;
    s_dirty = true;
  }

  const bool changed = s_dirty || model::m().version != s_seenVersion;   // volatile read
  const bool anim = s_screen != Screen::Boot && nightAnim(now);
  if (anim && now - s_lastRender >= 40) render(now);                     // night animation, 25 fps
  else if (changed && now - s_lastRender >= 50) render(now);             // max ~20 fps
  else if (buttons::upperHeldMs() >= 1000 && now - s_lastRender >= 200) render(now);   // hold countdown
  else if (s_screen == Screen::Menu && now - s_lastRender >= 250) render(now);         // menu countdown
  else if (now - s_lastRender >= 1000) render(now);                      // clock, timers, cursor
}

void redrawNow() {
  if (s_sprOk) render(millis());
}

void otaScreen(int pct, const char* msg, const char* cmd) {
  static int lastPct = -100;
  if (!s_sprOk) return;
  if (pct == lastPct && pct > 0 && pct < 100) return;
  lastPct = pct;
  beginFrame();
  glass(4, 30, W - 8, 100, 10, pct < 0 ? COLOR_CRIT : 0, pct < 0 ? 1.6f : 1.0f);
  fMono();
  int x = textAt("$ ", 14, 42, colorOk);
  textAt(cmd, x, 42, COLOR_TEXT);
  dashes(14, W - 14, 56);
  text(msg, 14, 64, pct < 0 ? COLOR_CRIT : COLOR_MUTED);
  if (pct >= 0) {
    asciiBar(14, 84, 40, (float)pct, colorOk);
    char b[16];
    snprintf(b, sizeof(b), "%d%%", pct);
    text(b, W - 14, 84, COLOR_TEXT, TR_DATUM);
    text("do not power off", 14, 104, COLOR_WARN);
  }
  spr.pushSprite(0, 0);
  s_dirty = true;
}

}  // namespace ui
