// MPR121 only: no LEDs, no ESP32 touch pins. Touch pads P0-P11 and watch.
// Each line: touched bits, then "drop" per channel (idle ~0-4, touched 15+), then pad 0 raw/baseline.
#include <Wire.h>
#include <Adafruit_MPR121.h>

#define I2C_SDA 39
#define I2C_SCL 40
Adafruit_MPR121 cap;
uint16_t last = 0;

void setup() {
  Serial.begin(115200);
  delay(1500);
  Wire.begin(I2C_SDA, I2C_SCL);
  Serial.println(cap.begin(0x5A, &Wire) ? "MPR121 started" : "MPR121 begin FAILED");
}

void loop() {
  uint16_t t = cap.touched();
  for (int i = 0; i < 12; i++)
    if ((t & (1 << i)) && !(last & (1 << i))) { Serial.print(">>> TOUCH P"); Serial.println(i); }
  last = t;
  static uint32_t lp = 0;
  if (millis() - lp > 500) {
    lp = millis();
    Serial.print("touched="); Serial.print(t, BIN); Serial.print("  drop: ");
    for (int i = 0; i < 12; i++) {
      Serial.print((int)cap.baselineData(i) - (int)cap.filteredData(i)); Serial.print(" ");
    }
    Serial.print(" | P0 raw="); Serial.print(cap.filteredData(0));
    Serial.print(" base="); Serial.println(cap.baselineData(0));
  }
  delay(20);
}