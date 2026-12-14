// Minimal I2C driver for the Sensirion SHT45 humidity/temperature sensor.
// Also works with the SHT40 and SHT41, which use the same commands.
#pragma once

#include <Arduino.h>
#include <Wire.h>

class SHT45 {
public:
  static constexpr uint8_t DEFAULT_ADDRESS = 0x44;

  explicit SHT45(TwoWire &wire = Wire, uint8_t address = DEFAULT_ADDRESS)
    : _wire(wire), _address(address) {}

  // Resets the sensor and checks that it answers with a valid serial number.
  bool begin();

  // One high-precision measurement (about 10 ms). The sensor goes back to idle
  // by itself afterwards. The built-in heater is not used.
  bool read(float &humidityPercent, float &temperatureC);

private:
  bool command(uint8_t code);
  // Reads two 16-bit words, each followed by a checksum.
  bool readWords(uint16_t &first, uint16_t &second);

  TwoWire &_wire;
  uint8_t _address;
};
