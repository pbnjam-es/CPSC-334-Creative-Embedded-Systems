// Pad test: touch a copper pad -> its LED lights up white and the Serial Monitor names it.
// Every second it also prints live readings for all 19 pads, so you can spot dead or flaky ones.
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
#include <Adafruit_MPR121.h>
#include "pixel_map.h"

#define PIN_HUB 15
#define PIN_W   16
#define PIN_G   17
#define PIN_E   18
#define PIN_S   21
#define PIN_R   38
#define I2C_SDA 39
#define I2C_SCL 40
const uint8_t ESP_TOUCH_PINS[7] = {1, 2, 3, 4, 5, 6, 7};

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

CRGB* led(char s, int p) {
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

Adafruit_MPR121 cap;
bool haveMPR = false;
uint32_t espBase[7];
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

  Wire.begin(I2C_SDA, I2C_SCL);
  haveMPR = cap.begin(0x5A);
  Serial.println(haveMPR ? "MPR121 found" : "MPR121 NOT FOUND: check VIN 3.3V, GND, SDA 39, SCL 40 (try swapping SDA/SCL)");
  // keep hands off the copper during this: idle readings for the 7 ESP32 pads
  for (int i = 0; i < 7; i++) {
    uint32_t sum = 0;
    for (int k = 0; k < 8; k++) { sum += touchRead(ESP_TOUCH_PINS[i]); delay(5); }
    espBase[i] = sum / 8;
  }
  Serial.println("Ready. Touch each pad: its LED turns white.");
}

void loop() {
  uint16_t touched = haveMPR ? cap.touched() : 0;
  for (int i = 0; i < 19; i++) {
    bool t;
    if (i < 12) t = touched & (1 << i);
    else t = touchRead(ESP_TOUCH_PINS[i - 12]) > espBase[i - 12] * 3 / 2;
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
    Serial.print("MPR drop: ");
    for (int i = 0; i < 12; i++) {
      int drop = haveMPR ? (int)cap.baselineData(i) - (int)cap.filteredData(i) : 0;
      Serial.print("P"); Serial.print(i); Serial.print("="); Serial.print(drop); Serial.print(" ");
    }
    Serial.print("| ESP %: ");
    for (int i = 0; i < 7; i++) {
      uint32_t pct = espBase[i] ? touchRead(ESP_TOUCH_PINS[i]) * 100 / espBase[i] : 0;
      Serial.print("P"); Serial.print(12 + i); Serial.print("="); Serial.print(pct); Serial.print(" ");
    }
    Serial.println();
  }
  delay(15);
}