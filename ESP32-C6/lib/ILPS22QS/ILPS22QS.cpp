#include "ILPS22QS.h"

namespace {
constexpr uint8_t REG_WHO_AM_I = 0x0F;
constexpr uint8_t WHO_AM_I_VALUE = 0xB4;
constexpr uint8_t REG_CTRL_REG1 = 0x10;
constexpr uint8_t REG_CTRL_REG2 = 0x11;
constexpr uint8_t REG_STATUS = 0x27;
constexpr uint8_t REG_PRESS_OUT_XL = 0x28;  // then PRESS_OUT_L, _H, TEMP_OUT_L, _H

constexpr uint8_t CTRL1_ONESHOT_AVG64 = 0x04;  // ODR = 0000, AVG = 100
constexpr uint8_t CTRL2_SWRESET = 0x04;
constexpr uint8_t CTRL2_ONESHOT = 0x01;
constexpr uint8_t STATUS_READY = 0x03;  // T_DA | P_DA

constexpr float PRESSURE_LSB_PER_HPA = 4096.0f;  // FS_MODE = 0, up to 1260 hPa
constexpr float TEMPERATURE_LSB_PER_C = 100.0f;
}  // namespace

bool ILPS22QS::readRegs(uint8_t reg, uint8_t *data, size_t len) {
  _wire.beginTransmission(_address);
  _wire.write(reg);
  if (_wire.endTransmission(false) != 0) return false;
  if (_wire.requestFrom(_address, len) != len) return false;
  for (size_t i = 0; i < len; i++) data[i] = _wire.read();
  return true;
}

bool ILPS22QS::writeReg(uint8_t reg, uint8_t value) {
  _wire.beginTransmission(_address);
  _wire.write(reg);
  _wire.write(value);
  return _wire.endTransmission() == 0;
}

bool ILPS22QS::begin() {
  uint8_t value;
  if (!readRegs(REG_WHO_AM_I, &value, 1) || value != WHO_AM_I_VALUE) return false;

  if (!writeReg(REG_CTRL_REG2, CTRL2_SWRESET)) return false;
  const uint32_t start = millis();
  do {
    if (millis() - start > 100) return false;
    delay(1);
    if (!readRegs(REG_CTRL_REG2, &value, 1)) return false;
  } while (value & CTRL2_SWRESET);

  return writeReg(REG_CTRL_REG1, CTRL1_ONESHOT_AVG64);
}

bool ILPS22QS::read(float &pressureHpa, float &temperatureC, uint32_t timeoutMs) {
  uint8_t ctrl2;
  if (!readRegs(REG_CTRL_REG2, &ctrl2, 1)) return false;
  if (!writeReg(REG_CTRL_REG2, ctrl2 | CTRL2_ONESHOT)) return false;

  const uint32_t start = millis();
  uint8_t status = 0;
  while ((status & STATUS_READY) != STATUS_READY) {
    if (millis() - start > timeoutMs) return false;
    delay(5);
    if (!readRegs(REG_STATUS, &status, 1)) return false;
  }

  uint8_t d[5];
  if (!readRegs(REG_PRESS_OUT_XL, d, sizeof(d))) return false;

  int32_t rawP = (uint32_t)d[0] | ((uint32_t)d[1] << 8) | ((uint32_t)d[2] << 16);
  if (rawP & 0x800000) rawP -= 0x1000000;
  const int16_t rawT = (int16_t)((uint16_t)d[3] | ((uint16_t)d[4] << 8));

  pressureHpa = rawP / PRESSURE_LSB_PER_HPA;
  temperatureC = rawT / TEMPERATURE_LSB_PER_C;
  return true;
}
