// Minimal I2C driver for the ST ILPS22QS pressure/temperature sensor.
// Register map from datasheet DS13431 Rev 4.
#pragma once

#include <Arduino.h>
#include <Wire.h>

class ILPS22QS {
public:
  static constexpr uint8_t DEFAULT_ADDRESS = 0x5C;

  explicit ILPS22QS(TwoWire &wire = Wire, uint8_t address = DEFAULT_ADDRESS)
    : _wire(wire), _address(address) {}

  // Checks the chip ID, resets the sensor and selects one-shot mode.
  bool begin();

  // Takes one measurement; the sensor powers down again by itself afterwards.
  bool read(float &pressureHpa, float &temperatureC, uint32_t timeoutMs = 1000);

private:
  bool readRegs(uint8_t reg, uint8_t *data, size_t len);
  bool writeReg(uint8_t reg, uint8_t value);

  TwoWire &_wire;
  uint8_t _address;
};
