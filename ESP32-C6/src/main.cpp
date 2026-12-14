// Step 2, Zigbee with deep sleep: wake up every minute, measure, send the
// TMP117 temperature and the ILPS22QS pressure to Zigbee2MQTT, sleep again.
// Wiring: see WIRING.md (SDA = D4, SCL = D5, sensors powered from 3V3).
//
// The USB serial port disappears while the chip sleeps. Set STAY_AWAKE to true
// to keep the log visible and send every 10 s instead.
//
// After pressing RESET (or an upload, or switching on) the node stays awake for
// 60 s. Use this time for Interview or Reconfigure in Zigbee2MQTT, or hold BOOT
// for 5 s to forget the network and pair again. Press BOOT only after releasing
// RESET: holding both starts the chip in programming mode.

#include <Arduino.h>
#include <Wire.h>
#include <Zigbee.h>
#include <time.h>

#include "FinePressureSensor.h"
#include "ILPS22QS.h"
#include "TMP117.h"

static constexpr bool STAY_AWAKE = false;

// Set to true to test Zigbee before the TMP117 is soldered: sends the chip's
// own temperature instead, which reads well above the real one.
static constexpr bool FAKE_TEMPERATURE = false;

// Same for the ILPS22QS: sends a made-up pressure that rises 0.1 hPa every
// 10 s from 1000.0 to 1029.9 hPa, then starts over.
static constexpr bool FAKE_PRESSURE = false;

static constexpr uint8_t TEMPERATURE_ENDPOINT = 10;
static constexpr uint8_t PRESSURE_ENDPOINT = 11;
static constexpr uint8_t COORDINATOR_ENDPOINT = 1;  // the one Zigbee2MQTT uses

static constexpr uint32_t WAKE_INTERVAL_MS = 60000;   // from one wake-up to the next
static constexpr uint32_t AWAKE_REPORT_MS = 10000;    // between reports while staying awake
static constexpr uint32_t CONNECT_TIMEOUT_MS = 10000; // to get back on a known network
static constexpr uint32_t PAIRING_TIMEOUT_MS = 180000;// to find a network to join
static constexpr uint32_t SETUP_WINDOW_MS = 60000;    // awake after joining or RESET
static constexpr uint32_t ANSWER_TIMEOUT_MS = 1000;   // per attempt
static constexpr int SEND_ATTEMPTS = 3;
static constexpr uint32_t RESET_HOLD_MS = 5000;

static TMP117 tmp117;
static ILPS22QS ilps22qs;
static ZigbeeTempSensor zbTemperature(TEMPERATURE_ENDPOINT);
static FinePressureSensor zbPressure(PRESSURE_ENDPOINT);

struct Measurement {
  bool hasTemperature;
  bool hasPressure;
  float temperature;
  float pressure;
};
static Measurement latest;

static bool pairing = false;      // this start began without a saved network
static bool manualStart = false;  // RESET, switch-on or upload, not a timed wake-up

// Set by the Zigbee task when the coordinator confirms a value.
static volatile bool temperatureConfirmed;
static volatile bool pressureConfirmed;

// Kept in RTC memory, which survives deep sleep.
RTC_DATA_ATTR static uint8_t failedWakes = 0;

// Called by the Zigbee task when the coordinator answers one of our messages.
static void onZigbeeResponse(zb_cmd_type_t command, esp_zb_zcl_status_t status,
                             uint8_t endpoint, uint16_t cluster) {
  if (command != ZB_CMD_REPORT_ATTRIBUTE) return;
  Serial.printf("  coordinator answered: %s (endpoint %u, cluster 0x%04x)\n",
                esp_zb_zcl_status_to_name(status), endpoint, cluster);
  if (status != ESP_ZB_ZCL_STATUS_SUCCESS) return;
  if (endpoint == TEMPERATURE_ENDPOINT) temperatureConfirmed = true;
  if (endpoint == PRESSURE_ENDPOINT) pressureConfirmed = true;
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
    pressure = 1000 + (time(nullptr) / 10) % 300 / 10.0f;  // this clock runs during sleep
    return true;
  }
  float ilpsTemperature;  // not sent, the TMP117 is more accurate
  return ilps22qs.begin() && ilps22qs.read(pressure, ilpsTemperature);
}

static void measure() {
  latest.hasTemperature = readTemperature(latest.temperature);
  latest.hasPressure = readPressure(latest.pressure);
  if (!latest.hasTemperature) Serial.println("TMP117 not responding");
  if (!latest.hasPressure) Serial.println("ILPS22QS not responding");
}

// Sends one value straight to the coordinator. The library's own report functions
// rely on bindings instead, which are lost when the node is paired again and are
// not always restored by Zigbee2MQTT.
static bool reportToCoordinator(uint8_t endpoint, uint16_t cluster, uint16_t attribute) {
  esp_zb_zcl_report_attr_cmd_t cmd = {};
  cmd.address_mode = ESP_ZB_APS_ADDR_MODE_16_ENDP_PRESENT;
  cmd.zcl_basic_cmd.dst_addr_u.addr_short = 0x0000;  // always the coordinator
  cmd.zcl_basic_cmd.dst_endpoint = COORDINATOR_ENDPOINT;
  cmd.zcl_basic_cmd.src_endpoint = endpoint;
  cmd.clusterID = cluster;
  cmd.attributeID = attribute;
  cmd.direction = ESP_ZB_ZCL_CMD_DIRECTION_TO_CLI;

  if (!esp_zb_lock_acquire(portMAX_DELAY)) return false;
  const esp_err_t result = esp_zb_zcl_report_attr_cmd_req(&cmd);
  esp_zb_lock_release();
  return result == ESP_OK;
}

// Sends the latest values and waits for the answers. Repeats what was not
// confirmed. Returns true if everything we had to send was confirmed.
static bool sendLatest() {
  temperatureConfirmed = !latest.hasTemperature;
  pressureConfirmed = !latest.hasPressure;

  // First update the values stored in the endpoints, then send them.
  if (latest.hasTemperature) zbTemperature.setTemperature(latest.temperature);
  if (latest.hasPressure) zbPressure.setPressureHpa(latest.pressure);

  for (int attempt = 0; attempt < SEND_ATTEMPTS; attempt++) {
    if (!temperatureConfirmed) {
      const bool sent = reportToCoordinator(TEMPERATURE_ENDPOINT, ESP_ZB_ZCL_CLUSTER_ID_TEMP_MEASUREMENT,
                                            ESP_ZB_ZCL_ATTR_TEMP_MEASUREMENT_VALUE_ID);
      Serial.printf("%s %.2f C\n", sent ? "Sent" : "Could not send", latest.temperature);
    }
    if (!pressureConfirmed) {
      const bool sent = reportToCoordinator(PRESSURE_ENDPOINT, ESP_ZB_ZCL_CLUSTER_ID_PRESSURE_MEASUREMENT,
                                            ESP_ZB_ZCL_ATTR_PRESSURE_MEASUREMENT_SCALED_VALUE_ID);
      Serial.printf("%s %.1f hPa\n", sent ? "Sent" : "Could not send", latest.pressure);
    }
    const uint32_t start = millis();
    while (millis() - start < ANSWER_TIMEOUT_MS) {
      if (temperatureConfirmed && pressureConfirmed) return true;
      delay(5);
    }
  }
  Serial.println("No answer from the coordinator");
  return false;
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
    delay(10000);           // the restart happens in the Zigbee task
  }
}

// Sleeps for sleepMs, or until RESET is pressed if sleepMs is 0. Waking up is
// a restart: the program begins again at setup().
static void deepSleep(uint64_t sleepMs) {
  // Let a BOOT press finish first, it may be a request to pair again.
  while (digitalRead(BOOT_PIN) == LOW) {
    checkResetButton();
    delay(50);
  }
  if (sleepMs > 0) {
    Serial.printf("Awake for %lu ms, sleeping for %llu s\n", millis(), sleepMs / 1000);
    esp_sleep_enable_timer_wakeup(sleepMs * 1000);
  } else {
    Serial.println("Sleeping until RESET is pressed");
  }
  Serial.flush();
  esp_deep_sleep_start();
}

static bool startedByHand() {
  switch (esp_reset_reason()) {
    case ESP_RST_POWERON:  // also the RESET button
    case ESP_RST_EXT:
    case ESP_RST_USB:
    case ESP_RST_JTAG: return true;
    default: return false;
  }
}

static void sleepUntilNextWake() {
  failedWakes = 0;
  const uint32_t awake = millis();
  deepSleep(awake + 1000 < WAKE_INTERVAL_MS ? WAKE_INTERVAL_MS - awake : 1000);
}

// Searching for a lost network uses a lot of energy, so wait longer after each
// failure: 2, 4, 8, then 16 intervals.
static void sleepAfterFailure() {
  if (failedWakes < 4) failedWakes++;
  deepSleep((uint64_t)WAKE_INTERVAL_MS << failedWakes);
}

void setup() {
  Serial.begin(115200);
  if (STAY_AWAKE) delay(2000);  // give the USB serial monitor time to connect
  Serial.println("\nZigbee weather node, step 2");

  manualStart = startedByHand();

  pinMode(BOOT_PIN, INPUT_PULLUP);
  Wire.begin(SDA, SCL);

  // Measure before the radio starts: it saves energy, and the chip is still cool.
  measure();

  // Describe the device. This must happen before Zigbee.begin().
  zbTemperature.setManufacturerAndModel("DIY", "WeatherNode");
  zbTemperature.setMinMaxValue(-40, 85);
  // Tells Zigbee2MQTT not to expect the node to be always reachable. The battery
  // level is not measured yet: 100 % is a placeholder, 255 means unknown voltage.
  zbTemperature.setPowerSource(ZB_POWER_SOURCE_BATTERY, 100, 255);
  Zigbee.addEndpoint(&zbTemperature);
  zbPressure.setManufacturerAndModel("DIY", "WeatherNode");
  if (!zbPressure.begin(260, 1260)) {
    Serial.println("Could not set up the 0.1 hPa pressure attributes");
  }
  Zigbee.addEndpoint(&zbPressure);
  Zigbee.onGlobalDefaultResponse(onZigbeeResponse);

  // Returns once the radio is searching (new device) or back on its network
  // (already paired). After a timeout it will search all channels next time.
  esp_zb_cfg_t config = ZIGBEE_DEFAULT_ED_CONFIG();
  config.nwk_cfg.zed_cfg.keep_alive = 10000;  // longer than a normal wake-up
  Zigbee.setTimeout(CONNECT_TIMEOUT_MS);
  if (!Zigbee.begin(&config)) {
    Serial.println("Could not reach the saved network");
    if (!STAY_AWAKE) sleepAfterFailure();
    delay(2000);
    ESP.restart();
  }
  pairing = esp_zb_bdb_is_factory_new();
}

void loop() {
  static bool wasConnected = false;
  static uint32_t connectedAt = 0;
  static uint32_t lastReport = 0;
  static uint32_t lastMessage = 0;

  checkResetButton();

  if (!Zigbee.connected()) {
    if (pairing && millis() - lastMessage > 2000) {
      lastMessage = millis();
      Serial.println("Waiting for the network (is Permit join on?)");
    }
    if (!STAY_AWAKE) {
      if (pairing && millis() > PAIRING_TIMEOUT_MS) deepSleep(0);
      if (!pairing && millis() > 2 * CONNECT_TIMEOUT_MS) sleepAfterFailure();
    }
    delay(10);
    return;
  }

  if (!wasConnected) {
    wasConnected = true;
    connectedAt = millis();
    lastReport = millis();
    Serial.printf("Connected after %lu ms\n", millis());
    sendLatest();
    if (!STAY_AWAKE) {
      if (!pairing && !manualStart) sleepUntilNextWake();
      Serial.printf("Staying awake for %lu s, hold BOOT for 5 s to pair again\n", SETUP_WINDOW_MS / 1000);
    }
  }

  // Only reached when staying awake: for debugging, or after pairing or RESET,
  // while Zigbee2MQTT reads the device description and sets up reporting.
  if (millis() - lastReport >= AWAKE_REPORT_MS) {
    lastReport = millis();
    measure();
    sendLatest();
  }
  if (!STAY_AWAKE && millis() - connectedAt > SETUP_WINDOW_MS) {
    Serial.println("Starting the sleep cycle");
    sleepUntilNextWake();
  }
  delay(50);
}
