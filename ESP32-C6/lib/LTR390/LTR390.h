// Minimal I2C driver for the Lite-On LTR-390UV-01 light and UV sensor.
// Registers and formulas from datasheet V1.2.
#pragma once

#include <Arduino.h>
#include <Wire.h>

class LTR390 {
public:
  static constexpr uint8_t DEFAULT_ADDRESS = 0x53;

  explicit LTR390(TwoWire &wire = Wire, uint8_t address = DEFAULT_ADDRESS)
    : _wire(wire), _address(address) {}

  // Checks the chip ID.
  bool begin();

  // Measures light, then UV (about 220 ms together). The sensor is in standby
  // afterwards. windowFactor corrects for light lost in a window: 1 = no window.
  bool read(float &lux, float &uvIndex, float windowFactor = 1.0f);

private:
  bool readRegs(uint8_t reg, uint8_t *data, size_t len);
  bool writeReg(uint8_t reg, uint8_t value);
  bool measure(uint8_t mode, uint8_t gain, uint8_t dataReg, uint32_t &counts);

  TwoWire &_wire;
  uint8_t _address;
};
