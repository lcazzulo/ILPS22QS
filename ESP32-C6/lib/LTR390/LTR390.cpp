#include "LTR390.h"

namespace {
constexpr uint8_t REG_MAIN_CTRL = 0x00;
constexpr uint8_t REG_MEAS_RATE = 0x04;
constexpr uint8_t REG_GAIN = 0x05;
constexpr uint8_t REG_PART_ID = 0x06;
constexpr uint8_t REG_MAIN_STATUS = 0x07;
constexpr uint8_t REG_ALS_DATA = 0x0D;  // 3 bytes, lowest first
constexpr uint8_t REG_UVS_DATA = 0x10;  // 3 bytes, lowest first

constexpr uint8_t PART_NUMBER = 0xB0;  // bits 7:4; 3:0 are the revision

constexpr uint8_t CTRL_STANDBY = 0x00;
constexpr uint8_t CTRL_LIGHT = 0x02;
constexpr uint8_t CTRL_UV = 0x0A;
constexpr uint8_t RATE_18BIT_100MS = 0x22;
constexpr uint8_t STATUS_DATA_READY = 0x08;

// Light: gain 1, so direct sun fits (up to about 157 000 lux).
// UV: gain 18, the gain the datasheet calibrates.
constexpr uint8_t GAIN_1 = 0x00;
constexpr uint8_t GAIN_18 = 0x04;

constexpr float LUX_PER_COUNT = 0.6f;  // at gain 1 and 100 ms

// The datasheet gives 1400 counts per UV index at 400 ms; we measure for 100 ms.
// Older datasheets and many libraries say 2300, which gives lower values.
constexpr float COUNTS_PER_UVI = 1400.0f / 4;

constexpr uint32_t MEASURE_TIMEOUT_MS = 300;
}  // namespace

bool LTR390::readRegs(uint8_t reg, uint8_t *data, size_t len) {
  _wire.beginTransmission(_address);
  _wire.write(reg);
  if (_wire.endTransmission(false) != 0) return false;
  if (_wire.requestFrom(_address, len) != len) return false;
  for (size_t i = 0; i < len; i++) data[i] = _wire.read();
  return true;
}

bool LTR390::writeReg(uint8_t reg, uint8_t value) {
  _wire.beginTransmission(_address);
  _wire.write(reg);
  _wire.write(value);
  return _wire.endTransmission() == 0;
}

bool LTR390::begin() {
  uint8_t id;
  return readRegs(REG_PART_ID, &id, 1) && (id & 0xF0) == PART_NUMBER;
}

bool LTR390::measure(uint8_t mode, uint8_t gain, uint8_t dataReg, uint32_t &counts) {
  uint8_t status;
  if (!writeReg(REG_MAIN_CTRL, CTRL_STANDBY)) return false;
  if (!writeReg(REG_MEAS_RATE, RATE_18BIT_100MS)) return false;
  if (!writeReg(REG_GAIN, gain)) return false;
  // Reading the status clears the data flag, so an old measurement can't be
  // mistaken for the new one.
  if (!readRegs(REG_MAIN_STATUS, &status, 1)) return false;
  if (!writeReg(REG_MAIN_CTRL, mode)) return false;

  const uint32_t start = millis();
  do {
    if (millis() - start > MEASURE_TIMEOUT_MS) {
      writeReg(REG_MAIN_CTRL, CTRL_STANDBY);
      return false;
    }
    delay(5);
    if (!readRegs(REG_MAIN_STATUS, &status, 1)) return false;
  } while (!(status & STATUS_DATA_READY));

  uint8_t d[3];
  if (!readRegs(dataReg, d, sizeof(d))) return false;
  counts = (uint32_t)d[0] | ((uint32_t)d[1] << 8) | ((uint32_t)(d[2] & 0x0F) << 16);
  return writeReg(REG_MAIN_CTRL, CTRL_STANDBY);
}

bool LTR390::read(float &lux, float &uvIndex, float windowFactor) {
  uint32_t light, uv;
  if (!measure(CTRL_LIGHT, GAIN_1, REG_ALS_DATA, light)) return false;
  if (!measure(CTRL_UV, GAIN_18, REG_UVS_DATA, uv)) return false;
  lux = light * LUX_PER_COUNT * windowFactor;
  uvIndex = uv / COUNTS_PER_UVI * windowFactor;
  return true;
}
