#include "SHT45.h"

namespace {
constexpr uint8_t CMD_MEASURE_HIGH_PRECISION = 0xFD;
constexpr uint8_t CMD_READ_SERIAL = 0x89;
constexpr uint8_t CMD_SOFT_RESET = 0x94;

constexpr uint32_t MEASURE_MS = 10;  // datasheet maximum: 8.3 ms
constexpr uint32_t RESET_MS = 2;     // datasheet maximum: 1 ms

// CRC-8, polynomial 0x31, initial value 0xFF.
uint8_t crc8(const uint8_t *data, size_t len) {
  uint8_t crc = 0xFF;
  for (size_t i = 0; i < len; i++) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; bit++) crc = (crc & 0x80) ? (crc << 1) ^ 0x31 : crc << 1;
  }
  return crc;
}
}  // namespace

bool SHT45::command(uint8_t code) {
  _wire.beginTransmission(_address);
  _wire.write(code);
  return _wire.endTransmission() == 0;
}

bool SHT45::readWords(uint16_t &first, uint16_t &second) {
  uint8_t d[6];
  if (_wire.requestFrom(_address, sizeof(d)) != sizeof(d)) return false;
  for (uint8_t &b : d) b = _wire.read();
  if (crc8(d, 2) != d[2] || crc8(d + 3, 2) != d[5]) return false;
  first = ((uint16_t)d[0] << 8) | d[1];
  second = ((uint16_t)d[3] << 8) | d[4];
  return true;
}

bool SHT45::begin() {
  // Check that something answers first: sending a command to a missing sensor
  // makes the I2C library log an error.
  _wire.beginTransmission(_address);
  if (_wire.endTransmission() != 0) return false;
  if (!command(CMD_SOFT_RESET)) return false;
  delay(RESET_MS);
  uint16_t high, low;
  if (!command(CMD_READ_SERIAL)) return false;
  delay(1);
  return readWords(high, low);
}

bool SHT45::read(float &humidityPercent, float &temperatureC) {
  if (!command(CMD_MEASURE_HIGH_PRECISION)) return false;
  delay(MEASURE_MS);
  uint16_t rawT, rawH;
  if (!readWords(rawT, rawH)) return false;

  temperatureC = -45.0f + 175.0f * rawT / 65535.0f;
  // The formula can give values slightly outside 0-100 % at the extremes.
  humidityPercent = constrain(-6.0f + 125.0f * rawH / 65535.0f, 0.0f, 100.0f);
  return true;
}
