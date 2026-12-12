#include "TMP117.h"

namespace {
constexpr uint8_t REG_TEMP_RESULT = 0x00;
constexpr uint8_t REG_CONFIGURATION = 0x01;
constexpr uint8_t REG_DEVICE_ID = 0x0F;
constexpr uint16_t DEVICE_ID_VALUE = 0x117;  // bits 11:0; 15:12 are the revision

constexpr uint16_t CONFIG_ONESHOT_AVG8 = 0x0C20;  // MOD = 11, AVG = 01
constexpr uint16_t CONFIG_DATA_READY = 0x2000;

constexpr float C_PER_LSB = 0.0078125f;
}  // namespace

// Registers are 16 bits, most significant byte first.
bool TMP117::readReg(uint8_t reg, uint16_t &value) {
  _wire.beginTransmission(_address);
  _wire.write(reg);
  if (_wire.endTransmission(false) != 0) return false;
  if (_wire.requestFrom(_address, (size_t)2) != 2) return false;
  const uint8_t hi = _wire.read();
  const uint8_t lo = _wire.read();
  value = ((uint16_t)hi << 8) | lo;
  return true;
}

bool TMP117::writeReg(uint8_t reg, uint16_t value) {
  _wire.beginTransmission(_address);
  _wire.write(reg);
  _wire.write((uint8_t)(value >> 8));
  _wire.write((uint8_t)(value & 0xFF));
  return _wire.endTransmission() == 0;
}

bool TMP117::begin() {
  uint16_t id;
  return readReg(REG_DEVICE_ID, id) && (id & 0x0FFF) == DEVICE_ID_VALUE;
}

bool TMP117::read(float &temperatureC, uint32_t timeoutMs) {
  uint16_t value;
  // Reading the result clears Data_Ready, so an old measurement can't be
  // mistaken for the new one.
  if (!readReg(REG_TEMP_RESULT, value)) return false;
  if (!writeReg(REG_CONFIGURATION, CONFIG_ONESHOT_AVG8)) return false;

  const uint32_t start = millis();
  uint16_t config = 0;
  while (!(config & CONFIG_DATA_READY)) {
    if (millis() - start > timeoutMs) return false;
    delay(10);
    if (!readReg(REG_CONFIGURATION, config)) return false;
  }

  if (!readReg(REG_TEMP_RESULT, value)) return false;
  temperatureC = (int16_t)value * C_PER_LSB;
  return true;
}
