// Color test: every LED on the board cycles red -> green -> blue -> white -> rainbow, forever.
// Same pins as board.ino. Put pixel_map.h in this folder too.
// If "RED" shows green on the board, change RGB to GRB in the six addLeds lines (and in board.ino).

#include <FastLED.h>
#include "pixel_map.h"

#define PIN_HUB 15
#define PIN_W   16
#define PIN_G   17
#define PIN_E   18
#define PIN_S   21
#define PIN_R   38

CRGB ledsHUB[STRIP_HUB_LEN], ledsW[STRIP_W_LEN], ledsG[STRIP_G_LEN],
     ledsE[STRIP_E_LEN], ledsS[STRIP_S_LEN], ledsR[STRIP_R_LEN];

struct Strip { CRGB* a; int n; };
Strip strips[6] = {{ledsHUB, STRIP_HUB_LEN}, {ledsW, STRIP_W_LEN}, {ledsG, STRIP_G_LEN},
                   {ledsE, STRIP_E_LEN}, {ledsS, STRIP_S_LEN}, {ledsR, STRIP_R_LEN}};

void fillAll(CRGB c) {
  for (auto& s : strips) fill_solid(s.a, s.n, c);
  FastLED.show();
}

void setup() {
  Serial.begin(115200);
  FastLED.addLeds<WS2811, PIN_HUB, RGB>(ledsHUB, STRIP_HUB_LEN);
  FastLED.addLeds<WS2811, PIN_W,   RGB>(ledsW,   STRIP_W_LEN);
  FastLED.addLeds<WS2811, PIN_G,   RGB>(ledsG,   STRIP_G_LEN);
  FastLED.addLeds<WS2811, PIN_E,   RGB>(ledsE,   STRIP_E_LEN);
  FastLED.addLeds<WS2811, PIN_S,   RGB>(ledsS,   STRIP_S_LEN);
  FastLED.addLeds<WS2811, PIN_R,   RGB>(ledsR,   STRIP_R_LEN);
  FastLED.setMaxPowerInVoltsAndMilliamps(5, 1500);
  FastLED.setBrightness(120);
}

void loop() {
  Serial.println("RED");   fillAll(CRGB(255, 0, 0));     delay(1500);
  Serial.println("GREEN"); fillAll(CRGB(0, 255, 0));     delay(1500);
  Serial.println("BLUE");  fillAll(CRGB(0, 0, 255));     delay(1500);
  Serial.println("WHITE"); fillAll(CRGB(255, 255, 255)); delay(1500);
  Serial.println("RAINBOW");
  for (int t = 0; t < 256 * 3; t++) {          // rainbow flowing outward along every route
    for (auto& s : strips)
      for (int i = 0; i < s.n; i++) s.a[i] = CHSV((uint8_t)(t * 2 - i * 10), 255, 255);
    FastLED.show();
    delay(10);
  }
}