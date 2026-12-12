// Step 1, bench test: read both sensors and print the values over USB.
// Wiring: see WIRING.md (SDA = D4, SCL = D5, sensors powered from 3V3).

#include <Arduino.h>
#include <Wire.h>

#include "ILPS22QS.h"
#include "TMP117.h"

static constexpr uint32_t READ_INTERVAL_MS = 1000;

static TMP117 tmp117;
static ILPS22QS ilps22qs;

static void scanI2C() {
  Serial.println("I2C scan (expected: 0x4a TMP117, 0x5c ILPS22QS):");
  int found = 0;
  for (uint8_t address = 0x08; address < 0x78; address++) {
    Wire.beginTransmission(address);
    if (Wire.endTransmission() == 0) {
      Serial.printf("  device at 0x%02x\n", address);
      found++;
    }
  }
  if (found == 0) Serial.println("  nothing found: check 3V3, GND, SDA (D4), SCL (D5)");
}

void setup() {
  Serial.begin(115200);
  delay(2000);  // give the USB serial monitor time to connect
  Serial.println("\nILPS22QS + TMP117 bench test");

  Wire.begin(SDA, SCL);
  scanI2C();
}

void loop() {
  // begin() on every pass, so a sensor can be plugged in while this is running.
  float temperature, pressure, ilpsTemperature;

  if (tmp117.begin() && tmp117.read(temperature)) {
    Serial.printf("TMP117    %.2f C\n", temperature);
  } else {
    Serial.println("TMP117    not responding");
  }

  if (ilps22qs.begin() && ilps22qs.read(pressure, ilpsTemperature)) {
    Serial.printf("ILPS22QS  %.2f hPa  %.2f C\n", pressure, ilpsTemperature);
  } else {
    Serial.println("ILPS22QS  not responding");
  }

  delay(READ_INTERVAL_MS);
}
