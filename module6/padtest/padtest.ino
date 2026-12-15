// Pad test: touch a copper pad -> its LED lights up white and the Serial Monitor names it.
// Every second it also prints live readings for every touchable pad, so you can spot dead or flaky ones.
// Same pins as board.ino. Put pixel_map.h in this folder too.
// Monitor at 115200:  arduino-cli monitor -p <port> -c baudrate=115200
//
// Reading the numbers:
//   MPR121 pads (P0-P11): "drop" = how far the reading fell from its baseline. Touched ~ 15-100+, idle ~ 0-4.
//   ESP32 pads (P12-P18): "%" = reading vs. its idle value at boot. Touched ~ 150%+, idle ~ 100%.
//   A pad that never moves when touched = broken wire or tape not making contact.
//   A pad that's "touched" with nobody touching it = shorting to something, or a wire too close to another.

#include <Wire.h>
#include <FastLED.h>
#include "mpr.h"   // our MPR121 driver (the Adafruit library loses the bus on pins 39/40)
#include "pixel_map.h"

#define PIN_HUB 15
#define PIN_W   16
#define PIN_G   17
#define PIN_E   18
#define PIN_S   21
#define PIN_R   38
#define I2C_SDA 39
#define I2C_SCL 40
#define USE_MPR 1   // 0 = backup: no MPR121, 14 pads on ESP32 touch GPIO 1-14 (same as board.ino)
#if USE_MPR
const uint8_t TOUCH_GPIO[] = {1, 2, 3, 4, 5, 6, 7};
const uint8_t TOUCH_PAD[]  = {12, 13, 14, 15, 16, 17, 18};
#else
const uint8_t TOUCH_GPIO[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14};
const uint8_t TOUCH_PAD[]  = {12, 13, 14, 15, 16, 17, 18, 0, 1, 3, 4, 5, 7, 8};
#endif
const int NT = sizeof(TOUCH_GPIO);
int gpioIdx[19];   // pad number -> index in TOUCH_GPIO, or -1

CRGB ledsHUB[STRIP_HUB_LEN], ledsW[STRIP_W_LEN], ledsG[STRIP_G_LEN],
     ledsE[STRIP_E_LEN], ledsS[STRIP_S_LEN], ledsR[STRIP_R_LEN];

// pad number -> its LED (strip letter, 1-based pixel) and stop name
struct Pad { char strip; int pixel; const char* name; };
const Pad PADS[19] = {
  {'H', 1, "The Green"},
  {'W', 6, "Whalley 1"}, {'W', 10, "Whalley 2"}, {'W', 14, "Whalley 3"}, {'W', 21, "Whalley 4"},
  {'G', 5, "Grand 1 (James)"}, {'G', 7, "Grand 2 (Ferry)"}, {'G', 11, "Grand 3"}, {'G', 15, "Grand 4"},
  {'E', 5, "East Chapel 1"}, {'E', 7, "East Chapel 2"}, {'E', 11, "East Chapel 3"},
  {'E', 18, "Concord St"}, {'E', 19, "Tweed Airport"}, {'E', 23, "East Chapel 6"}, {'E', 27, "East Chapel 7"},
  {'S', 4, "Shelton 1"}, {'S', 7, "Shelton 2"}, {'S', 9, "Shelton 3"},
};

#define SWAP_W21_W22 1   // W21 and W22 sit in each other's holes on the board (same fix as board.ino)
CRGB* led(char s, int p) {
  if (SWAP_W21_W22 && s == 'W' && (p == 21 || p == 22)) p = 43 - p;
  int len = 0; CRGB* a = nullptr;
  switch (s) {
    case 'H': a = ledsHUB; len = STRIP_HUB_LEN; break;
    case 'W': a = ledsW; len = STRIP_W_LEN; break;
    case 'G': a = ledsG; len = STRIP_G_LEN; break;
    case 'E': a = ledsE; len = STRIP_E_LEN; break;
    case 'S': a = ledsS; len = STRIP_S_LEN; break;
  }
  return (a && p >= 1 && p <= len) ? &a[p - 1] : nullptr;
}

bool haveMPR = false;
uint32_t espBase[14];
bool was[19] = {false};
uint32_t lastPrint = 0;

void setup() {
  Serial.begin(115200);
  delay(1500);
  FastLED.addLeds<WS2811, PIN_HUB, RGB>(ledsHUB, STRIP_HUB_LEN);
  FastLED.addLeds<WS2811, PIN_W,   RGB>(ledsW,   STRIP_W_LEN);
  FastLED.addLeds<WS2811, PIN_G,   RGB>(ledsG,   STRIP_G_LEN);
  FastLED.addLeds<WS2811, PIN_E,   RGB>(ledsE,   STRIP_E_LEN);
  FastLED.addLeds<WS2811, PIN_S,   RGB>(ledsS,   STRIP_S_LEN);
  FastLED.addLeds<WS2811, PIN_R,   RGB>(ledsR,   STRIP_R_LEN);
  FastLED.setMaxPowerInVoltsAndMilliamps(5, 1500);
  FastLED.setBrightness(120);
  FastLED.clear();
  for (int i = 0; i < 19; i++) { CRGB* l = led(PADS[i].strip, PADS[i].pixel); if (l) *l = CRGB(0, 0, 25); }
  FastLED.show();   // every pad LED glows dim blue so you can see which ones are pads

  for (int i = 0; i < 19; i++) gpioIdx[i] = -1;
  for (int i = 0; i < NT; i++) gpioIdx[TOUCH_PAD[i]] = i;
  if (USE_MPR) {
    Wire.begin(I2C_SDA, I2C_SCL);
    haveMPR = mpr::begin();
    Serial.println(haveMPR ? "MPR121 found" : "MPR121 NOT FOUND: check VIN 3.3V, GND, SDA 39, SCL 40 (try swapping SDA/SCL)");
  } else {
    Serial.println("Backup mode: no MPR121, 14 pads on ESP32 touch pins");
  }
  // keep hands off the copper during this: idle readings for the 7 ESP32 pads
  for (int r = 0; r < 20; r++) for (int i = 0; i < NT; i++) { touchRead(TOUCH_GPIO[i]); delay(2); }  // warm up the touch sensor
  for (int i = 0; i < NT; i++) {
    uint32_t sum = 0;
    for (int k = 0; k < 8; k++) { sum += touchRead(TOUCH_GPIO[i]); delay(5); }
    espBase[i] = sum / 8;
  }
  Serial.println("Ready. Touch each pad: its LED turns white.");
}

void checkMPR() {   // all-ones reads = the MPR121 stopped answering: start it again
  if (!USE_MPR) return;
  static uint32_t last = 0;
  if (millis() - last < 500) return;
  last = millis();
  if (!haveMPR || mpr::filtered(0) < 0) {
    bool was = haveMPR;
    haveMPR = mpr::begin();
    if (was || haveMPR) Serial.println(haveMPR ? "MPR121 restarted" : "MPR121 not answering");
  }
}

uint32_t loopMax = 0;
void loop() {
  uint32_t t0 = millis();
  checkMPR();
  uint16_t touched = haveMPR ? mpr::touched() : 0;
  if (touched == 0xFFFF) { haveMPR = false; touched = 0; }
  static uint32_t stuckSince = 0;            // a pad "touched" for 8 s straight = stale baseline (wire moved): relearn
  if (touched == 0) stuckSince = 0;
  else if (!stuckSince) stuckSince = millis();
  else if (millis() - stuckSince > 8000) { mpr::begin(); stuckSince = 0; touched = 0; Serial.println(">>> stuck pad: MPR121 re-learned idle levels (hands off!)"); }
  for (int i = 0; i < 19; i++) {
    bool t = false;
    int g = gpioIdx[i];
    if (g >= 0) t = touchRead(TOUCH_GPIO[g]) > espBase[g] * 3 / 2;
    else if (USE_MPR && i < 12) t = touched & (1 << i);
    else continue;   // this pad isn't touchable in the current mode
    if (t && !was[i]) { Serial.print(">>> TOUCH  P"); Serial.print(i); Serial.print("  "); Serial.println(PADS[i].name); }
    if (t != was[i]) {
      CRGB* l = led(PADS[i].strip, PADS[i].pixel);
      if (l) *l = t ? CRGB(255, 255, 255) : CRGB(0, 0, 25);
      FastLED.show();
    }
    was[i] = t;
  }

  if (millis() - lastPrint > 1000) {
    lastPrint = millis();
    if (USE_MPR) {
      Serial.print(haveMPR ? "[MPR121 ok] " : "[MPR121 MISSING] ");
      Serial.print("MPR drop: ");
      for (int i = 0; i < 12; i++) {
        int drop = haveMPR ? mpr::baseline(i) - mpr::filtered(i) : 0;
        Serial.print("P"); Serial.print(i); Serial.print("="); Serial.print(drop); Serial.print(" ");
      }
    }
    Serial.print("| touch %: ");
    for (int i = 0; i < NT; i++) {
      uint32_t pct = espBase[i] ? touchRead(TOUCH_GPIO[i]) * 100 / espBase[i] : 0;
      Serial.print("P"); Serial.print(TOUCH_PAD[i]); Serial.print("="); Serial.print(pct); Serial.print(" ");
    }
    Serial.print("| slowest loop "); Serial.print(loopMax); Serial.print(" ms");
    loopMax = 0;
    Serial.println();
  }
  delay(15);
  uint32_t dt = millis() - t0;
  if (dt > loopMax) loopMax = dt;
}