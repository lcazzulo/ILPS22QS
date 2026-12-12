// Step 1, Zigbee without sleep: join Zigbee2MQTT and send the TMP117
// temperature and the ILPS22QS pressure every 10 s. USB stays connected, so the
// log is always visible.
// Wiring: see WIRING.md (SDA = D4, SCL = D5, sensors powered from 3V3).
//
// Hold BOOT for 5 s to forget the network and pair again.

#include <Arduino.h>
#include <Wire.h>
#include <Zigbee.h>

#include "FinePressureSensor.h"
#include "ILPS22QS.h"
#include "TMP117.h"

// Set to true to test Zigbee before the TMP117 is soldered: sends the chip's
// own temperature instead, which reads well above the real one.
static constexpr bool FAKE_TEMPERATURE = false;

// Same for the ILPS22QS: sends a made-up pressure that rises 0.1 hPa every
// 10 s from 1000.0 to 1029.9 hPa, then starts over.
static constexpr bool FAKE_PRESSURE = false;

static constexpr uint8_t TEMPERATURE_ENDPOINT = 10;
static constexpr uint8_t PRESSURE_ENDPOINT = 11;
static constexpr uint32_t REPORT_INTERVAL_MS = 10000;
static constexpr uint32_t RESET_HOLD_MS = 5000;
static constexpr uint32_t START_RETRY_MS = 60000;

static TMP117 tmp117;
static ILPS22QS ilps22qs;
static ZigbeeTempSensor zbTemperature(TEMPERATURE_ENDPOINT);
static FinePressureSensor zbPressure(PRESSURE_ENDPOINT);

// Called by the Zigbee task when the coordinator answers one of our messages.
static void onZigbeeResponse(zb_cmd_type_t command, esp_zb_zcl_status_t status,
                             uint8_t endpoint, uint16_t cluster) {
  if (command != ZB_CMD_REPORT_ATTRIBUTE) return;
  Serial.printf("  coordinator answered: %s (endpoint %u, cluster 0x%04x)\n",
                esp_zb_zcl_status_to_name(status), endpoint, cluster);
}

static bool readTemperature(float &temperature) {
  if (FAKE_TEMPERATURE) {
    temperature = temperatureRead();
    return true;
  }
  // begin() on every pass, so the sensor can be plugged in while this is running.
  return tmp117.begin() && tmp117.read(temperature);
}

static bool readPressure(float &pressure) {
  if (FAKE_PRESSURE) {
    pressure = 1000 + (millis() / 10000) % 300 / 10.0f;
    return true;
  }
  float ilpsTemperature;  // not sent, the TMP117 is more accurate
  return ilps22qs.begin() && ilps22qs.read(pressure, ilpsTemperature);
}

static void reportTemperature() {
  float temperature;
  if (!readTemperature(temperature)) {
    Serial.println("TMP117 not responding, nothing sent");
    return;
  }

  // First update the value stored in the endpoint, then send it.
  const bool sent = zbTemperature.setTemperature(temperature) && zbTemperature.reportTemperature();
  Serial.printf("%s %.2f C\n", sent ? "Sent" : "Could not send", temperature);
}

static void reportPressure() {
  float pressure;
  if (!readPressure(pressure)) {
    Serial.println("ILPS22QS not responding, nothing sent");
    return;
  }

  const bool sent = zbPressure.setPressureHpa(pressure) && zbPressure.reportFine();
  Serial.printf("%s %.1f hPa\n", sent ? "Sent" : "Could not send", pressure);
}

static void checkResetButton() {
  static uint32_t pressedAt = 0;
  static bool pressed = false;

  if (digitalRead(BOOT_PIN) == HIGH) {
    pressed = false;
    return;
  }
  if (!pressed) {
    pressed = true;
    pressedAt = millis();
  } else if (millis() - pressedAt > RESET_HOLD_MS) {
    Serial.println("Forgetting the network and restarting");
    Serial.flush();
    Zigbee.factoryReset();  // restarts the chip
  }
}

void setup() {
  Serial.begin(115200);
  delay(2000);  // give the USB serial monitor time to connect
  Serial.println("\nZigbee weather node, step 1");

  pinMode(BOOT_PIN, INPUT_PULLUP);
  Wire.begin(SDA, SCL);

  // Describe the device. This must happen before Zigbee.begin().
  zbTemperature.setManufacturerAndModel("DIY", "WeatherNode");
  zbTemperature.setMinMaxValue(-40, 85);
  Zigbee.addEndpoint(&zbTemperature);
  zbPressure.setManufacturerAndModel("DIY", "WeatherNode");
  if (!zbPressure.begin(260, 1260)) {
    Serial.println("Could not set up the 0.1 hPa pressure attributes");
  }
  Zigbee.addEndpoint(&zbPressure);
  Zigbee.onGlobalDefaultResponse(onZigbeeResponse);

  // Returns once the radio is searching (new device) or back on its network
  // (already paired). Waits up to 30 s.
  if (!Zigbee.begin(ZIGBEE_END_DEVICE)) {
    Serial.println("Could not reach the saved network, will keep trying");
  }
}

void loop() {
  static bool wasConnected = false;
  static uint32_t lastReport = 0;
  static uint32_t lastMessage = 0;

  checkResetButton();

  if (!Zigbee.connected()) {
    if (millis() - lastMessage > 2000) {
      lastMessage = millis();
      Serial.println("Waiting for the network (is Permit join on?)");
    }
    // A restart searches every channel again, in case the network moved.
    if (!Zigbee.started() && millis() > START_RETRY_MS) ESP.restart();
  } else {
    if (!wasConnected) {
      wasConnected = true;
      lastReport = millis();
      Serial.println("Connected");
    }
    if (millis() - lastReport >= REPORT_INTERVAL_MS) {
      lastReport = millis();
      reportTemperature();
      reportPressure();
    }
  }

  delay(50);
}
