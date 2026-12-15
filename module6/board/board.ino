// New Haven transit music board: ESP32-S3 firmware.
// LEDs: one data pin per strip (see pixel_map.h). Pixel tag W6 = strip W, index 5.
// Inputs: 19 touch pads (12 on the MPR121, 7 on ESP32 touch pins) + rotary encoder.
// Talks to the Pi over Wi-Fi (UDP, plain-text lines), or over USB serial with the same lines.
//
// Pi -> ESP32 (one command per line):
//   P <strip> <pixel> <r> <g> <b>   set one pixel (pixel is 1-based, like the CSV tags)
//   S                               show (push the frame to the LEDs)
//   C                               clear all pixels
//   B <0-255>                       global brightness
// ESP32 -> Pi:
//   T <pad>        pad touched   (pad = 0..18, the order listed at the bottom of pixel_map.h)
//   E <+1|-1>      encoder turned one click
//   K              encoder button pressed
//
// Libraries: FastLED, Adafruit_MPR121 (Arduino Library Manager).

#include <WiFi.h>
#include <WiFiUdp.h>
#include <Wire.h>
#include <FastLED.h>
#include "mpr.h"   // our MPR121 driver (the Adafruit library loses the bus on pins 39/40)
#include "pixel_map.h"

// ---------- edit these ----------
const char* WIFI_SSID = "your-network";
const char* WIFI_PASS = "your-password";
const uint16_t UDP_PORT = 4210;  // ESP32 listens here; replies go to whoever last sent a command

// LED data pins: non-touch GPIOs on most ESP32-S3 dev boards. Check your board's pinout.
#define PIN_HUB 15
#define PIN_W   16
#define PIN_G   17
#define PIN_E   18
#define PIN_S   21
#define PIN_R   38
// USE_MPR 1 = 19 pads: P0-P11 on the MPR121 (I2C 39/40), P12-P18 on ESP32 touch GPIO 1-7, encoder 11/12/13.
// USE_MPR 0 = backup without the MPR121: 14 pads, all on ESP32 touch GPIO 1-14, encoder moves to 39/40/41.
#define USE_MPR 1
#define I2C_SDA 39
#define I2C_SCL 40
#if USE_MPR
#define ENC_A   11
#define ENC_B   12
#define ENC_BTN 13
const uint8_t TOUCH_GPIO[] = {1, 2, 3, 4, 5, 6, 7};
const uint8_t TOUCH_PAD[]  = {12, 13, 14, 15, 16, 17, 18};
#else
#define ENC_A   39
#define ENC_B   40
#define ENC_BTN 41
// GPIO 1-7 keep pads P12-P18 as wired. GPIO 8-14 take P0 Green, P1, P3, P4 (Whalley), P5, P7, P8 (Grand).
// Not touchable in this mode: P2, P6, P9, P10, P11 (they still light and play their notes).
const uint8_t TOUCH_GPIO[] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14};
const uint8_t TOUCH_PAD[]  = {12, 13, 14, 15, 16, 17, 18, 0, 1, 3, 4, 5, 7, 8};
#endif
const int NT = sizeof(TOUCH_GPIO);
#define MAX_MILLIAMPS 1500   // breadboard + jumper wires: keep it modest
#define USE_WIFI 0           // 1 = also listen on Wi-Fi (UDP). The Pi uses the USB cable.
// --------------------------------

CRGB ledsHUB[STRIP_HUB_LEN], ledsW[STRIP_W_LEN], ledsG[STRIP_G_LEN],
     ledsE[STRIP_E_LEN], ledsS[STRIP_S_LEN], ledsR[STRIP_R_LEN];

CRGB* stripArray(char s, int& len) {
  switch (s) {
    case 'H': len = STRIP_HUB_LEN; return ledsHUB;
    case 'W': len = STRIP_W_LEN;   return ledsW;
    case 'G': len = STRIP_G_LEN;   return ledsG;
    case 'E': len = STRIP_E_LEN;   return ledsE;
    case 'S': len = STRIP_S_LEN;   return ledsS;
    case 'R': len = STRIP_R_LEN;   return ledsR;
  }
  len = 0; return nullptr;
}

// The core conversion: tag (strip letter + 1-based pixel number) -> physical LED.
// W21 (Solomon Crossing) and W22 are seated in each other's holes on the board: swap them in software.
// If you move the two pixels back into their own holes, set this to 0.
#define SWAP_W21_W22 1
void setPixel(char strip, int pixel, CRGB c) {
  if (SWAP_W21_W22 && strip == 'W' && (pixel == 21 || pixel == 22)) pixel = 43 - pixel;
  int len; CRGB* a = stripArray(strip, len);
  if (a && pixel >= 1 && pixel <= len) a[pixel - 1] = c;
}

WiFiUDP udp;
IPAddress piIP; uint16_t piPort = 0;
uint16_t lastCap = 0;
bool espTouched[14] = {false};
uint32_t espBase[14];

void send(const String& msg) {
  Serial.println(msg);
  if (piPort) { udp.beginPacket(piIP, piPort); udp.print(msg); udp.endPacket(); }
}

void handleLine(String line) {
  line.trim();
  if (!line.length()) return;
  char cmd = line[0];
  if (cmd == 'P') {
    char strip; int pixel, r, g, b;
    // "P W 6 255 0 0"  (the Green's strip letter is H)
    if (sscanf(line.c_str(), "P %c %d %d %d %d", &strip, &pixel, &r, &g, &b) == 5)
      setPixel(strip, pixel, CRGB(r, g, b));
  } else if (cmd == 'S') {
    FastLED.show();
  } else if (cmd == 'C') {
    FastLED.clear();
  } else if (cmd == 'B') {
    FastLED.setBrightness(constrain((int)line.substring(1).toInt(), 0, 255));
  }
}

// ---- encoder (simple quadrature decode in loop; fine for a hand-turned knob) ----
int encLast = 0, encAcc = 0;
bool btnLast = true;
void pollEncoder() {
  int a = digitalRead(ENC_A), b = digitalRead(ENC_B);
  int state = (a << 1) | b;
  static const int8_t table[16] = {0,-1,1,0, 1,0,0,-1, -1,0,0,1, 0,1,-1,0};
  encAcc += table[(encLast << 2) | state];
  encLast = state;
  if (encAcc >= 4) { send("E +1"); encAcc = 0; }
  if (encAcc <= -4) { send("E -1"); encAcc = 0; }
  bool btn = digitalRead(ENC_BTN);
  if (!btn && btnLast) send("K");
  btnLast = btn;
}

// ---- touch ----
bool haveMPR = false;
void pollTouch() {
  static uint32_t lastCheck = 0;
  if (USE_MPR && millis() - lastCheck > 500) {          // MPR121 dropped off the bus? start it again
    lastCheck = millis();
    if (!haveMPR || mpr::filtered(0) < 0) { haveMPR = mpr::begin(); lastCap = 0; }
  }
  uint16_t now = haveMPR ? mpr::touched() : 0;
  if (now == 0xFFFF) { haveMPR = false; now = 0; }
  static uint32_t stuckSince = 0;            // a pad "touched" for 8 s straight = stale baseline (wire moved): relearn
  if (now == 0) stuckSince = 0;
  else if (!stuckSince) stuckSince = millis();
  else if (millis() - stuckSince > 8000) { mpr::begin(); stuckSince = 0; lastCap = 0; now = 0; Serial.println("MPR121 re-learned idle levels"); }
  for (int i = 0; i < 12; i++)
    if ((now & (1 << i)) && !(lastCap & (1 << i))) send("T " + String(i));
  lastCap = now;
  for (int i = 0; i < NT; i++) {
    // ESP32-S3 touch readings RISE when touched; threshold = 1.5 x idle baseline (tune at the demo)
    bool t = touchRead(TOUCH_GPIO[i]) > espBase[i] * 3 / 2;
    if (t && !espTouched[i]) send("T " + String(TOUCH_PAD[i]));
    espTouched[i] = t;
  }
}

void setup() {
  Serial.begin(230400);   // must match BAUD in bridge.py
  Serial.setTimeout(20);
  FastLED.addLeds<WS2811, PIN_HUB, RGB>(ledsHUB, STRIP_HUB_LEN);
  FastLED.addLeds<WS2811, PIN_W,   RGB>(ledsW,   STRIP_W_LEN);
  FastLED.addLeds<WS2811, PIN_G,   RGB>(ledsG,   STRIP_G_LEN);
  FastLED.addLeds<WS2811, PIN_E,   RGB>(ledsE,   STRIP_E_LEN);
  FastLED.addLeds<WS2811, PIN_S,   RGB>(ledsS,   STRIP_S_LEN);
  FastLED.addLeds<WS2811, PIN_R,   RGB>(ledsR,   STRIP_R_LEN);
  FastLED.setMaxPowerInVoltsAndMilliamps(5, MAX_MILLIAMPS);
  FastLED.setBrightness(120);

  // Startup test: light each strip in turn so you can check wiring and colour order.
  CRGB test[] = {CRGB::White, CRGB::Red, CRGB::Yellow, CRGB::Blue, CRGB::Magenta, CRGB::Green};
  const char order[] = {'H', 'W', 'G', 'E', 'S', 'R'};
  for (int s = 0; s < 6; s++) {
    int len; CRGB* a = stripArray(order[s], len);
    for (int i = 0; i < len; i++) { a[i] = test[s]; FastLED.show(); delay(15); }
  }
  delay(500); FastLED.clear(); FastLED.show();

  if (USE_MPR) {
    Wire.begin(I2C_SDA, I2C_SCL);
    haveMPR = mpr::begin();
    if (!haveMPR) Serial.println("MPR121 not found - check wiring");
  }
  for (int r = 0; r < 20; r++) for (int i = 0; i < NT; i++) { touchRead(TOUCH_GPIO[i]); delay(2); }  // settle
  for (int i = 0; i < NT; i++) {           // idle value of each touch pin: keep hands off at boot
    uint32_t sum = 0;
    for (int k = 0; k < 8; k++) { sum += touchRead(TOUCH_GPIO[i]); delay(3); }
    espBase[i] = sum / 8;
  }
  pinMode(ENC_A, INPUT_PULLUP); pinMode(ENC_B, INPUT_PULLUP); pinMode(ENC_BTN, INPUT_PULLUP);
  encLast = (digitalRead(ENC_A) << 1) | digitalRead(ENC_B);

  if (!USE_WIFI) { Serial.println("ready (USB serial)"); return; }
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  for (int i = 0; i < 40 && WiFi.status() != WL_CONNECTED; i++) delay(250);
  if (WiFi.status() == WL_CONNECTED) {
    udp.begin(UDP_PORT);
    Serial.print("Wi-Fi OK, IP "); Serial.println(WiFi.localIP());
  } else {
    Serial.println("No Wi-Fi: using USB serial only");
  }
}

void loop() {
  int n = USE_WIFI ? udp.parsePacket() : 0;
  if (n) {
    piIP = udp.remoteIP(); piPort = udp.remotePort();
    char buf[512]; int len = udp.read(buf, sizeof(buf) - 1); buf[len] = 0;
    String all(buf); int start = 0;
    for (int i = 0; i <= all.length(); i++)
      if (i == all.length() || all[i] == '\n') { handleLine(all.substring(start, i)); start = i + 1; }
  }
  while (Serial.available()) handleLine(Serial.readStringUntil('\n'));
  pollEncoder();
  static uint32_t lastTouch = 0;
  if (millis() - lastTouch > 20) { pollTouch(); lastTouch = millis(); }
}