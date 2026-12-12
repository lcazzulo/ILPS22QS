// Minimal I2C driver for the TI TMP117 temperature sensor.
#pragma once

#include <Arduino.h>
#include <Wire.h>

class TMP117 {
public:
  // 0x48-0x4B depending on how ADD0 is wired; this board answers at 0x4A.
  static constexpr uint8_t DEFAULT_ADDRESS = 0x4A;

  explicit TMP117(TwoWire &wire = Wire, uint8_t address = DEFAULT_ADDRESS)
    : _wire(wire), _address(address) {}

  // Checks the chip ID.
  bool begin();

  // One-shot measurement averaging 8 samples (about 125 ms). The sensor goes
  // back to shutdown by itself afterwards.
  bool read(float &temperatureC, uint32_t timeoutMs = 500);

private:
  bool readReg(uint8_t reg, uint16_t &value);
  bool writeReg(uint8_t reg, uint16_t value);

  TwoWire &_wire;
  uint8_t _address;
};
