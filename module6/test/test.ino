#include <FastLED.h>
#define PIN 16
#define N 50
CRGB leds[N];

void setup() {
  Serial.begin(115200);
  FastLED.addLeds<WS2811, PIN, RGB>(leds, N);
  FastLED.setMaxPowerInVoltsAndMilliamps(5, 1500);
  FastLED.setBrightness(80);
}

void loop() {
  // 1. colour check: whole string red, then green, then blue
  CRGB cols[] = {CRGB::Red, CRGB::Green, CRGB::Blue};
  const char* names[] = {"RED", "GREEN", "BLUE"};
  for (int c = 0; c < 3; c++) {
    Serial.println(names[c]);
    fill_solid(leds, N, cols[c]); FastLED.show(); delay(1500);
  }
  // 2. chase: one white dot walks down the string, numbered
  for (int i = 0; i < N; i++) {
    FastLED.clear(); leds[i] = CRGB::White; FastLED.show();
    Serial.println(i + 1);
    delay(150);
  }
}