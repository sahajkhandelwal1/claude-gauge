/*
 * display_test.ino
 * ─────────────────────────────────────────────────────────────────
 * Minimal GC9A01 240×240 display sanity check.
 * No WiFi, no server — just draws shapes and text to confirm wiring
 * and TFT_eSPI config are correct.
 *
 * TFT_eSPI User_Setup.h must match your wiring (see claude_gauge.ino
 * header for the full pin list).
 * ─────────────────────────────────────────────────────────────────
 */

#include <TFT_eSPI.h>

TFT_eSPI tft = TFT_eSPI();

#define CX 120
#define CY 120

void setup() {
  Serial.begin(115200);
  tft.init();
  tft.setRotation(0);
  tft.fillScreen(TFT_BLACK);
  Serial.println("Display init OK");

  // ── Step 1: solid color wipe (confirms backlight + basic SPI) ────
  tft.fillScreen(TFT_RED);   delay(400);
  tft.fillScreen(TFT_GREEN); delay(400);
  tft.fillScreen(TFT_BLUE);  delay(400);
  tft.fillScreen(TFT_BLACK);

  // ── Step 2: concentric rings ──────────────────────────────────────
  for (int r = 110; r > 0; r -= 18) {
    uint16_t col = tft.color565(
      (r * 2) % 256,
      (255 - r * 2) % 256,
      128
    );
    tft.drawCircle(CX, CY, r, col);
  }

  // ── Step 3: crosshair ─────────────────────────────────────────────
  tft.drawLine(0, CY, 239, CY, TFT_DARKGREY);
  tft.drawLine(CX, 0, CX, 239, TFT_DARKGREY);

  // ── Step 4: center text ───────────────────────────────────────────
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.drawString("display OK", CX, CY - 10, 4);
  tft.setTextColor(TFT_DARKGREY, TFT_BLACK);
  tft.drawString("GC9A01 240x240", CX, CY + 18, 2);
}

void loop() {
  // Cycle the center dot color so you can confirm the loop is alive
  static uint8_t phase = 0;
  uint16_t dot = tft.color565(
    (phase < 85)  ? phase * 3       : (phase < 170) ? 255 - (phase - 85) * 3 : 0,
    (phase < 85)  ? 0               : (phase < 170) ? (phase - 85) * 3       : 255 - (phase - 170) * 3,
    (phase < 170) ? 0               : (phase - 170) * 3
  );
  tft.fillCircle(CX, CY - 40, 6, dot);
  phase++;
  delay(20);
}
