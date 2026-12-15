// mpr.h: minimal MPR121 driver using plain Wire (replaces Adafruit_MPR121).
// Call Wire.begin(SDA, SCL) first, then mpr::begin().
#pragma once
#include <Wire.h>

namespace mpr {
const uint8_t ADDR = 0x5A;

inline bool w(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(ADDR); Wire.write(reg); Wire.write(val);
  return Wire.endTransmission() == 0;
}
inline int r(uint8_t reg, uint8_t n, uint8_t* buf) {
  Wire.beginTransmission(ADDR); Wire.write(reg);
  if (Wire.endTransmission(false) != 0) return 0;
  int got = Wire.requestFrom(ADDR, n);
  for (int i = 0; i < got && Wire.available(); i++) buf[i] = Wire.read();
  return got;
}

// touchTh / releaseTh: lower = more sensitive
inline bool begin(uint8_t touchTh = 24, uint8_t releaseTh = 12) {   // your touches drop 45-140; idle drifts up to ~14
  w(0x80, 0x63);                 // soft reset
  delay(2);
  w(0x5E, 0x00);                 // stop mode while configuring
  uint8_t cfg = 0;
  if (r(0x5D, 1, &cfg) != 1 || cfg != 0x24) return false;
  for (uint8_t i = 0; i < 12; i++) { w(0x41 + 2 * i, touchTh); w(0x42 + 2 * i, releaseTh); }
  const uint8_t filt[][2] = {{0x2B,0x01},{0x2C,0x01},{0x2D,0x0E},{0x2E,0x00},{0x2F,0x01},{0x30,0x05},
                             {0x31,0x01},{0x32,0x00},{0x33,0x00},{0x34,0x00},{0x35,0x00}};
  for (auto& f : filt) w(f[0], f[1]);
  w(0x5B, 0x00);                 // no debounce
  w(0x5C, 0x10);                 // 16 uA charge current
  w(0x5D, 0x20);                 // 0.5 us charge time
  w(0x7B, 0x00);                 // auto-config OFF: on this board it drove readings to ~0 (diag showed ~220 without it)
  return w(0x5E, 0x8F);          // run: 12 electrodes, baseline from first reading
}

inline uint16_t touched() {      // bit i = pad i touched; 0xFFFF = read failed
  uint8_t b[2];
  if (r(0x00, 2, b) != 2) return 0xFFFF;
  return (b[0] | (b[1] << 8)) & 0x0FFF;
}
inline int filtered(uint8_t i) { // live reading, 0-1023; -1 = read failed
  uint8_t b[2];
  if (r(0x04 + 2 * i, 2, b) != 2) return -1;
  return (b[0] | (b[1] << 8)) & 0x03FF;
}
inline int baseline(uint8_t i) { // learned idle reading, 0-1020; -1 = read failed
  uint8_t b;
  if (r(0x1E + i, 1, &b) != 1) return -1;
  return b << 2;
}
}