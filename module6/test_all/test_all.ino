// test_all.ino — wiring test for all six LED chains on the ESP32-S3.
// Each chain lights in its own colour, then a white dot walks along it
// pixel by pixel (printed to Serial at 115200), then the next chain.
// If a dot stops at pixel n, check that pixel or the wire just before it.
// Wrong colours (red shows green)? Change RGB to GRB in COLOR_ORDER.

#include <FastLED.h>

#define COLOR_ORDER RGB
#define BRIGHTNESS  80
#define MAX_MA      1500   // keep low while testing

// ----- pins and lengths (same as board.ino / pixel_map.h) -----
#define PIN_HUB 15
#define PIN_W   16
#define PIN_G   17
#define PIN_E   18
#define PIN_S   21
#define PIN_R   38

#define LEN_HUB 1
#define LEN_W   22
#define LEN_G   15
#define LEN_E   27
#define LEN_S   9
#define LEN_R   21
// ---------------------------------------------------------------

CRGB ledsHUB[LEN_HUB], ledsW[LEN_W], ledsG[LEN_G],
     ledsE[LEN_E], ledsS[LEN_S], ledsR[LEN_R];

struct Chain { const char* name; int pin; CRGB* leds; int len; CRGB colour; };

Chain chains[] = {
  {"Green (hub)", PIN_HUB, ledsHUB, LEN_HUB, CRGB::White},
  {"Whalley",     PIN_W,   ledsW,   LEN_W,   CRGB::Red},
  {"Grand Ave",   PIN_G,   ledsG,   LEN_G,   CRGB::Yellow},
  {"East Chapel", PIN_E,   ledsE,   LEN_E,   CRGB::Blue},
  {"Shelton",     PIN_S,   ledsS,   LEN_S,   CRGB::Magenta},
  {"Rail",        PIN_R,   ledsR,   LEN_R,   CRGB::Green},
};
const int N_CHAINS = sizeof(chains) / sizeof(chains[0]);

void setup() {
  Serial.begin(115200);
  delay(500);
  FastLED.addLeds<WS2811, PIN_HUB, COLOR_ORDER>(ledsHUB, LEN_HUB);
  FastLED.addLeds<WS2811, PIN_W,   COLOR_ORDER>(ledsW,   LEN_W);
  FastLED.addLeds<WS2811, PIN_G,   COLOR_ORDER>(ledsG,   LEN_G);
  FastLED.addLeds<WS2811, PIN_E,   COLOR_ORDER>(ledsE,   LEN_E);
  FastLED.addLeds<WS2811, PIN_S,   COLOR_ORDER>(ledsS,   LEN_S);
  FastLED.addLeds<WS2811, PIN_R,   COLOR_ORDER>(ledsR,   LEN_R);
  FastLED.setMaxPowerInVoltsAndMilliamps(5, MAX_MA);
  FastLED.setBrightness(BRIGHTNESS);
  FastLED.clear(true);
  Serial.println("LED wiring test starting");
}

void loop() {
  // 1. Everything on in its chain colour: quick check that all six light.
  Serial.println("ALL chains on");
  for (int c = 0; c < N_CHAINS; c++)
    fill_solid(chains[c].leds, chains[c].len, chains[c].colour);
  FastLED.show();
  delay(3000);

  // 2. One chain at a time: solid colour, then a walking white dot.
  for (int c = 0; c < N_CHAINS; c++) {
    Chain& ch = chains[c];
    FastLED.clear();
    fill_solid(ch.leds, ch.len, ch.colour);
    FastLED.show();
    Serial.printf("%s (GPIO %d, %d pixels)\n", ch.name, ch.pin, ch.len);
    delay(1500);

    for (int i = 0; i < ch.len; i++) {
      FastLED.clear();
      ch.leds[i] = CRGB::White;
      FastLED.show();
      Serial.printf("  %s pixel %d\n", ch.name, i + 1);
      delay(200);
    }
  }
  FastLED.clear(true);
  delay(1000);
}