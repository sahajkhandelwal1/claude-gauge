/*
 * claude_gauge.ino
 * ─────────────────────────────────────────────────────────────────
 * ESP32 + GC9A01 240×240 circular display
 * Polls your Mac's local server for Claude usage and draws a gauge.
 *
 * Display layout (circular, 240×240):
 *   - Outer ring: usage arc (green → yellow → red)
 *   - Center:     large remaining count  OR  "–" if unknown
 *   - Below:      "/ 45 left" in small text
 *   - Bottom:     countdown to reset  OR  plan name
 *   - Top arc:    status dot (pulsing)
 *
 * Libraries needed (install via Arduino Library Manager):
 *   - TFT_eSPI     (Bodmer)         — display driver
 *   - ArduinoJson  (Benoit Blanchon) — parse /usage JSON
 *   - HTTPClient   — built into ESP32 Arduino core
 *
 * TFT_eSPI User_Setup.h settings for GC9A01:
 *   #define GC9A01_DRIVER
 *   #define TFT_MOSI 23
 *   #define TFT_SCLK 18
 *   #define TFT_CS   15
 *   #define TFT_DC    2
 *   #define TFT_RST   4
 *   #define TFT_BL   32   // optional backlight PWM
 *   #define SPI_FREQUENCY  40000000
 * ─────────────────────────────────────────────────────────────────
 */

#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <TFT_eSPI.h>
#include <math.h>

// ── Config ────────────────────────────────────────────────────────────────────
const char* WIFI_SSID     = "YOUR_WIFI_SSID";
const char* WIFI_PASSWORD = "YOUR_WIFI_PASSWORD";
const char* SERVER_IP     = "192.168.1.X";   // ← your Mac's LAN IP (run: ifconfig | grep "inet ")
const int   SERVER_PORT   = 5001;
const int   POLL_INTERVAL = 30000;           // ms between polls

// ── Display ───────────────────────────────────────────────────────────────────
TFT_eSPI    tft   = TFT_eSPI();
TFT_eSprite sprite = TFT_eSprite(&tft);     // full-screen sprite to avoid flicker

#define W 240
#define H 240
#define CX 120
#define CY 120

// ── Colors (RGB565) ───────────────────────────────────────────────────────────
#define COL_BG        0x0841   // very dark blue-grey
#define COL_RING_BG   0x2104   // dim ring track
#define COL_OK        0x07E0   // green
#define COL_WARN      0xFFE0   // yellow
#define COL_CRIT      0xF800   // red
#define COL_WHITE     0xFFFF
#define COL_DIM       0x8410
#define COL_CLAUDE    0xD75B   // anthropic orange-ish (#E8826B → 565)

// ── State ─────────────────────────────────────────────────────────────────────
struct UsageState {
  int  remaining       = -1;
  int  limit           = -1;
  int  used_pct        = 0;
  long seconds_reset   = -1;
  char status[12]      = "waiting";
  char plan[16]        = "pro";
  bool fresh           = false;
};

UsageState current;
unsigned long last_poll  = 0;
unsigned long last_draw  = 0;
int pulse_phase          = 0;   // for status dot animation

// ── Helpers ───────────────────────────────────────────────────────────────────

// Draw an arc from start_deg to end_deg (clockwise from top = 0°)
void drawArc(TFT_eSprite &spr, int cx, int cy,
             int r_outer, int r_inner,
             float start_deg, float end_deg,
             uint16_t color)
{
  float step = 0.5f;  // degrees per step — smooth enough
  for (float a = start_deg; a <= end_deg; a += step) {
    float rad = (a - 90.0f) * DEG_TO_RAD;  // 0° = top
    float cosA = cos(rad), sinA = sin(rad);
    for (int r = r_inner; r <= r_outer; r++) {
      int x = cx + (int)(r * cosA);
      int y = cy + (int)(r * sinA);
      spr.drawPixel(x, y, color);
    }
  }
}

uint16_t statusColor() {
  if (strcmp(current.status, "ok")       == 0) return COL_OK;
  if (strcmp(current.status, "warning")  == 0) return COL_WARN;
  if (strcmp(current.status, "critical") == 0) return COL_CRIT;
  return COL_DIM;  // waiting
}

// Format seconds as "3h 22m" or "45m" or "< 1m"
void formatCountdown(long secs, char* out, size_t len) {
  if (secs <= 0)         { snprintf(out, len, "--:--"); return; }
  if (secs < 60)         { snprintf(out, len, "< 1m");  return; }
  long m = secs / 60;
  long h = m / 60;
  m = m % 60;
  if (h > 0) snprintf(out, len, "%ldh %02ldm", h, m);
  else        snprintf(out, len, "%ldm",        m);
}

// ── Draw frame ────────────────────────────────────────────────────────────────
void drawFrame() {
  sprite.fillSprite(COL_BG);

  // ── Background ring track ──
  drawArc(sprite, CX, CY, 112, 98, 0, 360, COL_RING_BG);

  // ── Usage arc ──
  if (current.used_pct > 0) {
    float sweep = (current.used_pct / 100.0f) * 360.0f;
    uint16_t arcColor = statusColor();
    drawArc(sprite, CX, CY, 112, 98, 0, sweep, arcColor);
  }

  // ── Pulse dot at arc tip ──
  {
    float tip_deg = (current.used_pct / 100.0f) * 360.0f;
    float rad = (tip_deg - 90.0f) * DEG_TO_RAD;
    int tx = CX + (int)(105 * cos(rad));
    int ty = CY + (int)(105 * sin(rad));
    int pulse_r = 4 + (pulse_phase % 2);  // subtle 1px pulse
    uint16_t dotCol = (current.used_pct == 0) ? COL_DIM : statusColor();
    sprite.fillCircle(tx, ty, pulse_r, dotCol);
  }

  // ── Claude "C" logo mark (small, top-center above number) ──
  sprite.setTextColor(COL_CLAUDE, COL_BG);
  sprite.setTextDatum(TC_DATUM);
  sprite.setTextSize(1);
  sprite.drawString("CLAUDE", CX, 70, 2);

  // ── Main number ──
  sprite.setTextColor(COL_WHITE, COL_BG);
  sprite.setTextDatum(MC_DATUM);

  if (current.remaining >= 0) {
    char buf[8];
    snprintf(buf, sizeof(buf), "%d", current.remaining);
    sprite.drawString(buf, CX, CY - 8, 6);     // large font
  } else {
    sprite.drawString("--", CX, CY - 8, 6);
  }

  // ── "/ N messages" sub-label ──
  sprite.setTextColor(COL_DIM, COL_BG);
  sprite.setTextDatum(TC_DATUM);
  if (current.limit > 0) {
    char sub[24];
    snprintf(sub, sizeof(sub), "/ %d messages", current.limit);
    sprite.drawString(sub, CX, CY + 22, 2);
  } else {
    sprite.drawString("messages left", CX, CY + 22, 2);
  }

  // ── Countdown or status ──
  sprite.setTextColor(COL_DIM, COL_BG);
  sprite.setTextDatum(BC_DATUM);

  if (current.seconds_reset > 0) {
    char countdown[16];
    formatCountdown(current.seconds_reset, countdown, sizeof(countdown));
    char resetLine[24];
    snprintf(resetLine, sizeof(resetLine), "resets in %s", countdown);
    sprite.drawString(resetLine, CX, 185, 2);
  } else if (strcmp(current.status, "waiting") == 0) {
    sprite.setTextColor(COL_WARN, COL_BG);
    sprite.drawString("open claude.ai", CX, 185, 2);
  }

  // ── Plan badge (bottom) ──
  sprite.setTextColor(COL_CLAUDE, COL_BG);
  sprite.setTextDatum(BC_DATUM);
  char planStr[24];
  snprintf(planStr, sizeof(planStr), "claude %s", current.plan);
  sprite.drawString(planStr, CX, 205, 2);

  // ── Push sprite to display ──
  sprite.pushSprite(0, 0);
}

// ── Poll server ───────────────────────────────────────────────────────────────
bool pollServer() {
  if (WiFi.status() != WL_CONNECTED) return false;

  HTTPClient http;
  char url[64];
  snprintf(url, sizeof(url), "http://%s:%d/usage", SERVER_IP, SERVER_PORT);
  http.begin(url);
  http.setTimeout(5000);

  int code = http.GET();
  if (code != 200) {
    http.end();
    return false;
  }

  String payload = http.getString();
  http.end();

  StaticJsonDocument<512> doc;
  DeserializationError err = deserializeJson(doc, payload);
  if (err) return false;

  current.remaining     = doc["remaining"]           | -1;
  current.limit         = doc["limit"]               | -1;
  current.used_pct      = doc["used_pct"]            | 0;
  current.seconds_reset = doc["seconds_until_reset"] | -1L;
  current.fresh         = true;

  const char* st = doc["status"] | "waiting";
  strlcpy(current.status, st, sizeof(current.status));

  const char* pl = doc["plan"] | "pro";
  strlcpy(current.plan, pl, sizeof(current.plan));

  // Tick down the reset counter locally between polls
  // (updated precisely on next poll)
  return true;
}

// ── WiFi connect ──────────────────────────────────────────────────────────────
void connectWiFi() {
  tft.fillScreen(COL_BG);
  tft.setTextColor(COL_DIM, COL_BG);
  tft.setTextDatum(MC_DATUM);
  tft.drawString("connecting...", CX, CY, 2);

  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  int tries = 0;
  while (WiFi.status() != WL_CONNECTED && tries < 30) {
    delay(500);
    tries++;
  }

  if (WiFi.status() == WL_CONNECTED) {
    tft.fillScreen(COL_BG);
    tft.setTextColor(COL_OK, COL_BG);
    tft.drawString("wifi ok", CX, CY, 2);
    delay(800);
  } else {
    tft.fillScreen(COL_BG);
    tft.setTextColor(COL_CRIT, COL_BG);
    tft.drawString("no wifi", CX, CY, 2);
    delay(2000);
  }
}

// ── Setup ─────────────────────────────────────────────────────────────────────
void setup() {
  Serial.begin(115200);

  tft.init();
  tft.setRotation(0);
  tft.fillScreen(COL_BG);

  // Full-screen sprite for flicker-free drawing
  sprite.createSprite(W, H);
  sprite.setColorDepth(16);

  connectWiFi();

  // Initial poll
  pollServer();
  drawFrame();
}

// ── Loop ──────────────────────────────────────────────────────────────────────
void loop() {
  unsigned long now = millis();

  // Poll every POLL_INTERVAL ms
  if (now - last_poll >= (unsigned long)POLL_INTERVAL) {
    last_poll = now;
    pollServer();
  }

  // Tick down reset counter every second
  if (now - last_draw >= 1000) {
    last_draw = now;
    pulse_phase++;
    if (current.seconds_reset > 0) current.seconds_reset--;
    drawFrame();
  }
}
