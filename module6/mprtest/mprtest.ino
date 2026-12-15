// MPR121 step-by-step diagnostic. Runs once at boot, then repeats every 15 s.
// Shows which setup step makes the chip stop answering. Monitor at 115200.
// I2C error codes: 0 = OK, 2 = no answer to address (chip gone), 3 = no answer to data, 5 = timeout.
#include <Wire.h>
#define SDA_PIN 39
#define SCL_PIN 40
const uint8_t A = 0x5A;

uint8_t wr(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(A); Wire.write(reg); Wire.write(val);
  return Wire.endTransmission();
}
int rd(uint8_t reg, uint8_t* err) {
  Wire.beginTransmission(A); Wire.write(reg);
  *err = Wire.endTransmission(false);
  if (*err) return -1;
  if (Wire.requestFrom(A, (uint8_t)1) != 1) { *err = 9; return -1; }
  return Wire.read();
}
bool alive(const char* step) {
  uint8_t e; int v = rd(0x5D, &e);
  Serial.printf("  %-34s -> ", step);
  if (e) { Serial.printf("CHIP NOT ANSWERING (err %d)\n", e); return false; }
  Serial.printf("ok, reg 0x5D = 0x%02X\n", v);
  return true;
}

void runDiag() {
  Serial.println("\n===== MPR121 diagnostic =====");
  Wire.beginTransmission(A);
  uint8_t e = Wire.endTransmission();
  Serial.printf("  %-34s -> %s (err %d)\n", "1. address 0x5A answers?", e ? "NO" : "yes", e);
  if (e) { Serial.println("  => chip not reachable at all: wiring/power."); return; }
  if (!alive("2. read config register")) return;

  wr(0x80, 0x63); delay(5);
  if (!alive("3. after soft reset")) { Serial.println("  => dies on reset: power problem (VIN/GND)."); return; }

  wr(0x5E, 0x00);
  for (uint8_t i = 0; i < 12; i++) { wr(0x41 + 2 * i, 12); wr(0x42 + 2 * i, 6); }
  uint8_t ee; int th = rd(0x41, &ee);
  Serial.printf("  %-34s -> wrote 12, read back %d\n", "4. write a threshold", th);
  if (!alive("   still answering?")) return;

  wr(0x5C, 0x10); wr(0x5D, 0x20);
  if (!alive("5. charge current/time set")) return;

  Serial.println("  6. start sensing on ONE pad (pad 0) and watch 2 s:");
  wr(0x5E, 0x81);
  for (int k = 0; k < 10; k++) {
    delay(200);
    uint8_t e1; int lo = rd(0x04, &e1);
    if (e1) { Serial.printf("     t=%dms: CHIP STOPPED ANSWERING (err %d)\n", (k + 1) * 200, e1);
              Serial.println("  => dies when sensing pad 0: check pad 0 wire/copper for a short to 5V/GND, or power dips.");
              return; }
    uint8_t e2; int hi = rd(0x05, &e2);
    Serial.printf("     t=%dms: pad0 raw = %d\n", (k + 1) * 200, lo | ((hi & 3) << 8));
  }
  wr(0x5E, 0x00);
  Serial.println("  7. now sensing ALL 12 pads, 2 s:");
  wr(0x5E, 0x8C);
  for (int k = 0; k < 10; k++) {
    delay(200);
    uint8_t e1; int st = rd(0x00, &e1);
    if (e1) { Serial.printf("     t=%dms: CHIP STOPPED ANSWERING (err %d)\n", (k + 1) * 200, e1);
              Serial.println("  => one pad worked, all 12 kill it: a wire on pins 1-11 is shorted to power/GND,");
              Serial.println("     or the chip browns out under full load (VIN/GND joint).");
              return; }
    uint8_t e2; int st2 = rd(0x01, &e2);
    Serial.printf("     t=%dms: touched bits = 0x%03X\n", (k + 1) * 200, st | ((st2 & 0x0F) << 8));
  }
  wr(0x5E, 0x00);
  Serial.println("  => ALL STEPS OK: the chip works. Paste this to Claude.");
}

void setup() {
  Serial.begin(115200);
  delay(2500);               // time to open the monitor
  Wire.begin(SDA_PIN, SCL_PIN);
  Wire.setClock(100000);
  runDiag();
}

void loop() {
  delay(15000);
  runDiag();
}