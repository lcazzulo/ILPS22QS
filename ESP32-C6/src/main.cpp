// Step 2, Zigbee with deep sleep: wake up every minute, measure, send the
// TMP117 temperature, SHT45 humidity, ILPS22QS pressure, and LTR390 light and UV
// index to Zigbee2MQTT, sleep again. A missing sensor is skipped. The battery
// voltage is sent about once an hour, and at every wake-up after RESET.
// Wiring: see WIRING.md (SDA = D4, SCL = D5, sensors powered from D1).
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
#include <zcl/esp_zigbee_zcl_power_config.h>
#include <time.h>

#include "FinePressureSensor.h"
#include "ILPS22QS.h"
#include "LTR390.h"
#include "SHT45.h"
#include "TMP117.h"

static constexpr bool STAY_AWAKE = false;

// Set to true to see how long the normal wake-ups take: remembers the times, and
// after every 5 wake-ups stays awake for 20 s to print them. The USB port is
// otherwise gone again before the monitor can show anything. Not for batteries.
static constexpr bool LOG_AWAKE_TIMES = false;

// Set to true to test Zigbee before the TMP117 is soldered: sends the chip's
// own temperature instead, which reads well above the real one.
static constexpr bool FAKE_TEMPERATURE = false;

// Same for the ILPS22QS: sends a made-up pressure that rises 0.1 hPa every
// 10 s from 1000.0 to 1029.9 hPa, then starts over.
static constexpr bool FAKE_PRESSURE = false;

// Same for the SHT45: sends a made-up humidity that rises 1 % per minute from
// 40 to 89 %, then starts over.
static constexpr bool FAKE_HUMIDITY = false;

// Same for the LTR390: each minute the made-up light rises by 1000 lux (from 1000
// to 50000) and the UV index by 0.2 (from 0.2 to 10), then they start over.
static constexpr bool FAKE_LIGHT = false;

// Light lost in the window above the LTR390: 1 = no window. To calibrate, divide
// the real UV index by the one shown while this is 1.
static constexpr float WINDOW_FACTOR = 1.0f;

// Set to true when an antenna is plugged into the u.FL connector. The board
// otherwise uses its small built-in ceramic antenna. With this on and no
// antenna plugged in, the range is very short.
static constexpr bool EXTERNAL_ANTENNA = true;

// The sensors get their power from this pin, only while measuring. This keeps
// the power LEDs on the sensor boards off the rest of the time.
static constexpr uint8_t SENSOR_POWER_PIN = D1;
static constexpr uint32_t SENSOR_START_MS = 50;  // from power-on to ready

// External status LED on D3 (through a resistor to GND, see WIRING.md). It stays
// on while the node is awake after RESET, power-on or pairing, and flashes
// briefly at every timed wake-up.
static constexpr uint8_t STATUS_LED_PIN = D3;
static constexpr uint32_t LED_FLASH_MS = 50;
// After an unexpected restart the LED blinks quickly this many times first.
static constexpr int BLINKS_AFTER_BROWNOUT = 3;  // the supply voltage dipped
static constexpr int BLINKS_AFTER_CRASH = 5;     // crash or watchdog

// Sends a made-up battery voltage that falls 0.1 V per minute from 4.0 to 3.3 V,
// then starts over. Also sends it at every wake-up instead of hourly.
static constexpr bool FAKE_BATTERY = false;

// Battery voltage, measured on D0 through the 2 x 220 kOhm divider (WIRING.md).
// To calibrate, multiply this by the battery voltage on a multimeter and divide it
// by the one reported. Repeat after changing the board.
// Measured 1 Jan 2027: 4.010 V on the meter, 4.051 V reported with 1.02 -> 1.01.
static constexpr float BATTERY_CALIBRATION = 1.01f;
static constexpr uint8_t BATTERY_PIN = A0;  // D0
static constexpr int BATTERY_EVERY_WAKES = 60;

// Protects the Li-ion cell from being emptied too far. Below the first voltage
// the node sends its values one last time, then only wakes up once an hour to
// check the battery, without sensors or radio, until it is charged to the second.
// RESET always starts it normally. Set to false to run on USB without a battery:
// D0 may then read a false low voltage.
static constexpr bool LOW_BATTERY_SLEEP = true;
static constexpr float BATTERY_LOW_VOLTS = 3.3f;
static constexpr float BATTERY_RESUME_VOLTS = 3.6f;
static constexpr uint32_t LOW_BATTERY_CHECK_MS = 3600000;

static constexpr uint8_t TEMPERATURE_ENDPOINT = 10;  // also humidity
static constexpr uint8_t PRESSURE_ENDPOINT = 11;
static constexpr uint8_t LIGHT_ENDPOINT = 12;
static constexpr uint8_t UV_ENDPOINT = 13;
static constexpr uint8_t BATTERY_MV_ENDPOINT = 14;  // battery voltage in mV
static constexpr uint8_t COORDINATOR_ENDPOINT = 1;  // the one Zigbee2MQTT uses

static constexpr uint32_t WAKE_INTERVAL_MS = 60000;   // from one wake-up to the next
static constexpr uint32_t AWAKE_REPORT_MS = 10000;    // between reports while staying awake
static constexpr uint32_t CONNECT_TIMEOUT_MS = 10000; // to get back on a known network
static constexpr uint32_t PAIRING_TIMEOUT_MS = 180000;// to find a network to join
static constexpr uint32_t SETUP_WINDOW_MS = 60000;    // awake after joining or RESET
static constexpr uint32_t ANSWER_TIMEOUT_MS = 1000;   // per attempt
static constexpr int SEND_ATTEMPTS = 3;
// Radio transmit power in dBm (the ESP32-C6 goes up to +20). Lower power means a
// lower current peak, which batteries and their contacts handle better. With
// the external antenna the link to the coordinator has plenty of margin.
static constexpr int8_t TX_POWER_DBM = 20;
static constexpr uint32_t RESET_HOLD_MS = 5000;

static TMP117 tmp117;
static ILPS22QS ilps22qs;
static SHT45 sht45;
static LTR390 ltr390;
static ZigbeeTempSensor zbTemperature(TEMPERATURE_ENDPOINT);
static FinePressureSensor zbPressure(PRESSURE_ENDPOINT);
static ZigbeeIlluminanceSensor zbLight(LIGHT_ENDPOINT);
static ZigbeeAnalog zbUv(UV_ENDPOINT);  // Zigbee has no standard type for UV index
// Battery voltage in millivolts. The standard Zigbee battery voltage only has
// 0.1 V steps, and the Zigbee stack has no reporting slot left for it anyway:
// it can report a fixed number of values, and this node uses them all.
static ZigbeeAnalog zbBatteryMv(BATTERY_MV_ENDPOINT);

// One value we measure and send, and where it lives in the Zigbee device.
struct Reading {
  const char *unit;
  int decimals;  // in the log
  uint8_t endpoint;
  uint16_t cluster;
  uint16_t attribute;
  bool valid;               // the sensor answered
  float value;
  volatile bool confirmed;  // set by the Zigbee task when the coordinator answers
};

static Reading temperature = {"C", 2, TEMPERATURE_ENDPOINT, ESP_ZB_ZCL_CLUSTER_ID_TEMP_MEASUREMENT,
                              ESP_ZB_ZCL_ATTR_TEMP_MEASUREMENT_VALUE_ID};
static Reading humidity = {"%RH", 1, TEMPERATURE_ENDPOINT, ESP_ZB_ZCL_CLUSTER_ID_REL_HUMIDITY_MEASUREMENT,
                           ESP_ZB_ZCL_ATTR_REL_HUMIDITY_MEASUREMENT_VALUE_ID};
static Reading pressure = {"hPa", 1, PRESSURE_ENDPOINT, ESP_ZB_ZCL_CLUSTER_ID_PRESSURE_MEASUREMENT,
                           ESP_ZB_ZCL_ATTR_PRESSURE_MEASUREMENT_SCALED_VALUE_ID};
static Reading light = {"lux", 0, LIGHT_ENDPOINT, ESP_ZB_ZCL_CLUSTER_ID_ILLUMINANCE_MEASUREMENT,
                        ESP_ZB_ZCL_ATTR_ILLUMINANCE_MEASUREMENT_MEASURED_VALUE_ID};
static Reading uvIndex = {"UV index", 1, UV_ENDPOINT, ESP_ZB_ZCL_CLUSTER_ID_ANALOG_INPUT,
                          ESP_ZB_ZCL_ATTR_ANALOG_INPUT_PRESENT_VALUE_ID};
static Reading batteryPercent = {"% battery", 0, TEMPERATURE_ENDPOINT, ESP_ZB_ZCL_CLUSTER_ID_POWER_CONFIG,
                                 ESP_ZB_ZCL_ATTR_POWER_CONFIG_BATTERY_PERCENTAGE_REMAINING_ID};
static Reading batteryMillivolts = {"mV battery", 0, BATTERY_MV_ENDPOINT, ESP_ZB_ZCL_CLUSTER_ID_ANALOG_INPUT,
                                    ESP_ZB_ZCL_ATTR_ANALOG_INPUT_PRESENT_VALUE_ID};
static Reading *const readings[] = {&temperature, &humidity,       &pressure,         &light,
                                    &uvIndex,     &batteryPercent, &batteryMillivolts};
static float batteryVolts = 0;  // last measurement, for the two battery values

static bool pairing = false;      // this start began without a saved network
static bool manualStart = false;  // RESET, switch-on or upload, not a timed wake-up

// Kept in RTC memory, which survives deep sleep.
RTC_DATA_ATTR static uint8_t failedWakes = 0;
RTC_DATA_ATTR static uint8_t wakesSinceBattery = BATTERY_EVERY_WAKES;  // measure on the first wake
// For LOG_AWAKE_TIMES, all in ms since the start of the program.
struct AwakeTimes {
  uint32_t measured;   // sensors read
  uint32_t connected;  // back on the network
  uint32_t done;       // everything sent and answered
};
static constexpr int AWAKE_TIMES_COUNT = 5;
RTC_DATA_ATTR static AwakeTimes awakeTimes[AWAKE_TIMES_COUNT];
RTC_DATA_ATTR static uint8_t awakeTimesStored = 0;
static AwakeTimes thisWake = {};

RTC_DATA_ATTR static bool batteryLow = false;  // waiting to be charged
static bool batteryHour = false;  // this timed wake-up should send the battery
static bool afterCrash = false;   // restarted by a crash or watchdog
static bool radioStarted = false;

// Called by the Zigbee task when the coordinator answers one of our messages.
static void onZigbeeResponse(zb_cmd_type_t command, esp_zb_zcl_status_t status,
                             uint8_t endpoint, uint16_t cluster) {
  if (command != ZB_CMD_REPORT_ATTRIBUTE) return;
  Serial.printf("  coordinator answered: %s (endpoint %u, cluster 0x%04x)\n",
                esp_zb_zcl_status_to_name(status), endpoint, cluster);
  if (status != ESP_ZB_ZCL_STATUS_SUCCESS) return;
  // Answers do not say which attribute they are for. Both battery values share
  // a cluster, so each answer confirms the first one still waiting.
  for (Reading *r : readings) {
    if (!r->confirmed && r->endpoint == endpoint && r->cluster == cluster) {
      r->confirmed = true;
      break;
    }
  }
}

// The read functions call begin() on every pass, so a sensor can be plugged in
// while this is running.
static bool readTemperature() {
  if (FAKE_TEMPERATURE) {
    temperature.value = temperatureRead();
    return true;
  }
  return tmp117.begin() && tmp117.read(temperature.value);
}

static bool readPressure() {
  if (FAKE_PRESSURE) {
    pressure.value = 1000 + (time(nullptr) / 10) % 300 / 10.0f;  // this clock runs during sleep
    return true;
  }
  float ilpsTemperature;  // not sent, the TMP117 is more accurate
  return ilps22qs.begin() && ilps22qs.read(pressure.value, ilpsTemperature);
}

static bool readHumidity() {
  if (FAKE_HUMIDITY) {
    humidity.value = 40 + (time(nullptr) / 60) % 50;
    return true;
  }
  float shtTemperature;  // not sent, the TMP117 is more accurate
  return sht45.begin() && sht45.read(humidity.value, shtTemperature);
}

static bool readLight() {
  if (FAKE_LIGHT) {
    const int step = 1 + (time(nullptr) / 60) % 50;
    light.value = step * 1000;
    uvIndex.value = step * 0.2f;
    return true;
  }
  return ltr390.begin() && ltr390.read(light.value, uvIndex.value, WINDOW_FACTOR);
}

// Remaining charge of one Li-ion cell from its voltage at rest. Typical values,
// they differ a little between cells and with temperature.
static float batteryPercentFromVoltage(float volts) {
  static const float table[][2] = {{4.15f, 100}, {4.05f, 90}, {3.95f, 80}, {3.87f, 70},
                                   {3.82f, 60},  {3.77f, 50}, {3.73f, 40}, {3.69f, 30},
                                   {3.62f, 20},  {3.50f, 10}, {3.40f, 5},  {3.30f, 0}};
  if (volts >= table[0][0]) return 100;
  for (size_t i = 1; i < sizeof(table) / sizeof(table[0]); i++) {
    if (volts >= table[i][0]) {
      const float fraction = (volts - table[i][0]) / (table[i - 1][0] - table[i][0]);
      return table[i][1] + fraction * (table[i - 1][1] - table[i][1]);
    }
  }
  return 0;
}

static bool readBattery() {
  if (FAKE_BATTERY) {
    batteryVolts = 4.0f - (time(nullptr) / 60) % 8 * 0.1f;
  } else {
    uint32_t millivolts = 0;
    for (int i = 0; i < 16; i++) millivolts += analogReadMilliVolts(BATTERY_PIN);
    batteryVolts = millivolts / 16 * 2 / 1000.0f * BATTERY_CALIBRATION;  // divider halves it
    // Without the divider, D0 floats and reads something meaningless.
    if (batteryVolts < 2.5f) return false;
  }
  batteryPercent.value = batteryPercentFromVoltage(batteryVolts);
  batteryMillivolts.value = roundf(batteryVolts * 1000);
  return true;
}

// Skipped after a crash: a crash restart also resets the hourly counter, so a
// battery problem would otherwise restart the node over and over.
static bool batteryDue() {
  if (afterCrash) return false;
  return batteryHour || manualStart || pairing || STAY_AWAKE || FAKE_BATTERY;
}

static void sensorsOn() {
  pinMode(SENSOR_POWER_PIN, OUTPUT);
  digitalWrite(SENSOR_POWER_PIN, HIGH);
  delay(SENSOR_START_MS);
  Wire.begin(SDA, SCL);
}

// Also releases the I2C pins: their pull-ups would otherwise feed a little
// current into the unpowered sensors.
static void sensorsOff() {
  Wire.end();
  pinMode(SDA, INPUT);
  pinMode(SCL, INPUT);
  digitalWrite(SENSOR_POWER_PIN, LOW);
}

static void measure() {
  sensorsOn();
  temperature.valid = readTemperature();
  pressure.valid = readPressure();
  humidity.valid = readHumidity();
  light.valid = uvIndex.valid = readLight();
  sensorsOff();
  if (!temperature.valid) Serial.println("TMP117 not responding");
  if (!pressure.valid) Serial.println("ILPS22QS not responding");
  if (!humidity.valid) Serial.println("SHT45 not responding");
  if (!light.valid) Serial.println("LTR390 not responding");
  // The radio pulls the battery voltage down by about 0.1 V. While staying awake,
  // keep sending the value measured before it started.
  if (radioStarted && !FAKE_BATTERY) return;
  if (batteryDue()) {
    batteryPercent.valid = batteryMillivolts.valid = readBattery();
    if (batteryPercent.valid) {
      wakesSinceBattery = 0;
    } else {
      Serial.println("Battery not measured, is the divider on D0 connected?");
    }
  } else {
    batteryPercent.valid = batteryMillivolts.valid = false;
  }
}

// Zigbee sends light on a logarithmic scale; 0 means too dark to measure.
static uint16_t luxToZigbee(float lux) {
  return lux < 1 ? 0 : (uint16_t)min(lroundf(10000 * log10f(lux)) + 1, 0xFFFEL);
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

// The Zigbee stack can only report attributes it has a reporting slot for, and
// stops the program (assertion) when asked to report any other. Checked first.
static bool canReport(const Reading &r) {
  esp_zb_zcl_attr_location_info_t where = {};
  where.endpoint_id = r.endpoint;
  where.cluster_id = r.cluster;
  where.cluster_role = ESP_ZB_ZCL_CLUSTER_SERVER_ROLE;
  where.manuf_code = ESP_ZB_ZCL_ATTR_NON_MANUFACTURER_SPECIFIC;
  where.attr_id = r.attribute;
  if (!esp_zb_lock_acquire(portMAX_DELAY)) return false;
  const bool found = esp_zb_zcl_find_reporting_info(where) != nullptr;
  esp_zb_lock_release();
  return found;
}

// Creates the stack's reporting entry for an analog value, which it needs before
// the value can be reported. Zigbee2MQTT creates one when it configures
// reporting, but only for the first analog endpoint (the UV index). This one
// never sends anything by itself: no periodic reports (max interval 0) and a
// change threshold that is never reached. The node sends the value itself.
static bool allowManualReports(uint8_t endpoint) {
  esp_zb_zcl_reporting_info_t info = {};
  info.direction = ESP_ZB_ZCL_CMD_DIRECTION_TO_SRV;
  info.ep = endpoint;
  info.cluster_id = ESP_ZB_ZCL_CLUSTER_ID_ANALOG_INPUT;
  info.cluster_role = ESP_ZB_ZCL_CLUSTER_SERVER_ROLE;
  info.attr_id = ESP_ZB_ZCL_ATTR_ANALOG_INPUT_PRESENT_VALUE_ID;
  info.u.send_info.min_interval = 0;
  info.u.send_info.max_interval = 0;
  info.u.send_info.def_min_interval = 0;
  info.u.send_info.def_max_interval = 0;
  info.u.send_info.delta.f32 = 1e9f;
  info.dst.profile_id = ESP_ZB_AF_HA_PROFILE_ID;
  info.manuf_code = ESP_ZB_ZCL_ATTR_NON_MANUFACTURER_SPECIFIC;
  if (!esp_zb_lock_acquire(portMAX_DELAY)) return false;
  const esp_err_t result = esp_zb_zcl_update_reporting_info(&info);
  esp_zb_lock_release();
  return result == ESP_OK;
}

// Sends the latest values and waits for the answers. Repeats what was not
// confirmed. Returns true if everything we had to send was confirmed.
static bool sendLatest() {
  for (Reading *r : readings) {
    r->confirmed = !r->valid;
    if (r->valid && !canReport(*r)) {
      Serial.printf("Cannot report %s (endpoint %u, cluster 0x%04x): no reporting slot\n", r->unit, r->endpoint,
                    r->cluster);
      r->confirmed = true;  // skip it instead of crashing
    }
  }

  // First update the values stored in the endpoints, then send them.
  if (temperature.valid) zbTemperature.setTemperature(temperature.value);
  if (humidity.valid) zbTemperature.setHumidity(humidity.value);
  if (pressure.valid) zbPressure.setPressureHpa(pressure.value);
  if (light.valid) zbLight.setIlluminance(luxToZigbee(light.value));
  if (uvIndex.valid) zbUv.setAnalogInput(uvIndex.value);
  if (batteryPercent.valid) zbTemperature.setBatteryPercentage(lroundf(batteryPercent.value));
  if (batteryMillivolts.valid) zbBatteryMv.setAnalogInput(batteryMillivolts.value);

  for (int attempt = 0; attempt < SEND_ATTEMPTS; attempt++) {
    for (Reading *r : readings) {
      if (r->confirmed) continue;
      const bool sent = reportToCoordinator(r->endpoint, r->cluster, r->attribute);
      Serial.printf("%s %.*f %s\n", sent ? "Sent" : "Could not send", r->decimals, r->value, r->unit);
    }
    const uint32_t start = millis();
    while (millis() - start < ANSWER_TIMEOUT_MS) {
      bool allConfirmed = true;
      for (Reading *r : readings) allConfirmed = allConfirmed && r->confirmed;
      if (allConfirmed) return true;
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
  digitalWrite(STATUS_LED_PIN, LOW);
  esp_deep_sleep_start();
}

// Quick blinks to show why the node restarted; leaves the LED on.
static void blinkCode(int times) {
  for (int i = 0; i < times; i++) {
    digitalWrite(STATUS_LED_PIN, LOW);
    delay(100);
    digitalWrite(STATUS_LED_PIN, HIGH);
    delay(100);
  }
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

// True if the battery was measured during this wake-up and is nearly empty.
static bool batteryNearlyEmpty() {
  return LOW_BATTERY_SLEEP && !FAKE_BATTERY && batteryMillivolts.valid && batteryVolts < BATTERY_LOW_VOLTS;
}

static void sleepUntilCharged() {
  batteryLow = true;
  Serial.printf("Battery low (%.2f V), waiting until it is charged\n", batteryVolts);
  deepSleep(LOW_BATTERY_CHECK_MS);
}

static void logAwakeTimes() {
  thisWake.done = millis();
  awakeTimes[awakeTimesStored++] = thisWake;
  if (awakeTimesStored < AWAKE_TIMES_COUNT) return;
  awakeTimesStored = 0;
  for (int repeat = 0; repeat < 10; repeat++) {  // the monitor needs time to reconnect
    Serial.println("\nLast wake-ups (ms): measured, connected, done");
    for (const AwakeTimes &t : awakeTimes) {
      Serial.printf("  %5lu  %5lu  %5lu\n", (unsigned long)t.measured, (unsigned long)t.connected,
                    (unsigned long)t.done);
    }
    delay(2000);
  }
}

static void sleepUntilNextWake() {
  if (batteryNearlyEmpty()) sleepUntilCharged();
  failedWakes = 0;
  if (LOG_AWAKE_TIMES && !manualStart && !pairing) logAwakeTimes();
  const uint32_t awake = millis();
  deepSleep(awake + 1000 < WAKE_INTERVAL_MS ? WAKE_INTERVAL_MS - awake : 1000);
}

// Searching for a lost network uses a lot of energy, so wait longer after each
// failure: 2, 4, 8, then 16 intervals.
static void sleepAfterFailure() {
  if (batteryNearlyEmpty()) sleepUntilCharged();
  if (failedWakes < 4) failedWakes++;
  deepSleep((uint64_t)WAKE_INTERVAL_MS << failedWakes);
}

void setup() {
  pinMode(STATUS_LED_PIN, OUTPUT);
  digitalWrite(STATUS_LED_PIN, HIGH);
  Serial.begin(115200);
  if (STAY_AWAKE) delay(2000);  // give the USB serial monitor time to connect
  Serial.println("\nZigbee weather node, step 2");

  manualStart = startedByHand();
  switch (esp_reset_reason()) {
    case ESP_RST_PANIC:
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:
      afterCrash = true;
      Serial.println("Restarted after a crash, skipping the battery this time");
      blinkCode(BLINKS_AFTER_CRASH);
      break;
    case ESP_RST_BROWNOUT:
      Serial.println("Restarted because the supply voltage dipped");
      blinkCode(BLINKS_AFTER_BROWNOUT);
      break;
    default: break;
  }
  if (wakesSinceBattery < BATTERY_EVERY_WAKES) wakesSinceBattery++;
  batteryHour = wakesSinceBattery >= BATTERY_EVERY_WAKES;

  pinMode(BOOT_PIN, INPUT_PULLUP);

  if (batteryLow) {
    if (!readBattery() || batteryVolts < BATTERY_RESUME_VOLTS) sleepUntilCharged();
    batteryLow = false;
    batteryHour = true;  // charged again: send the new value now
  }

  // The XIAO has an RF switch between the built-in and the external antenna.
  // GPIO3 LOW powers the switch, GPIO14 selects the antenna (HIGH = external).
  // Set at every wake-up: deep sleep resets the pins.
  pinMode(WIFI_ENABLE, OUTPUT);
  digitalWrite(WIFI_ENABLE, LOW);
  pinMode(WIFI_ANT_CONFIG, OUTPUT);
  digitalWrite(WIFI_ANT_CONFIG, EXTERNAL_ANTENNA ? HIGH : LOW);

  // Measure before the radio starts: it saves energy, and the chip is still cool.
  measure();
  thisWake.measured = millis();
  // The radio would only make the voltage dip and restart the node again.
  if (esp_reset_reason() == ESP_RST_BROWNOUT && batteryNearlyEmpty()) sleepUntilCharged();

  // A timed wake-up only flashes the LED. After RESET or power-on it stays on
  // until the node goes to sleep.
  if (!manualStart) {
    while (millis() < LED_FLASH_MS) delay(1);
    digitalWrite(STATUS_LED_PIN, LOW);
  }

  // Describe the device. This must happen before Zigbee.begin().
  zbTemperature.setManufacturerAndModel("DIY", "WeatherNode");
  zbTemperature.setMinMaxValue(-40, 85);
  zbTemperature.addHumiditySensor(0, 100, 1);
  // Tells Zigbee2MQTT not to expect the node to be always reachable. The battery
  // values are placeholders until the first measurement: 100 %, 255 = unknown.
  zbTemperature.setPowerSource(ZB_POWER_SOURCE_BATTERY, 100, 255);
  Zigbee.addEndpoint(&zbTemperature);
  zbPressure.setManufacturerAndModel("DIY", "WeatherNode");
  if (!zbPressure.begin(260, 1260)) {
    Serial.println("Could not set up the 0.1 hPa pressure attributes");
  }
  Zigbee.addEndpoint(&zbPressure);
  zbLight.setManufacturerAndModel("DIY", "WeatherNode");
  zbLight.setMinMaxValue(1, 0xFFFE);
  Zigbee.addEndpoint(&zbLight);
  zbUv.setManufacturerAndModel("DIY", "WeatherNode");
  zbUv.addAnalogInput();
  zbUv.setAnalogInputDescription("UV index");
  Zigbee.addEndpoint(&zbUv);
  zbBatteryMv.setManufacturerAndModel("DIY", "WeatherNode");
  zbBatteryMv.addAnalogInput();
  zbBatteryMv.setAnalogInputDescription("Battery voltage (mV)");
  Zigbee.addEndpoint(&zbBatteryMv);
  Zigbee.onGlobalDefaultResponse(onZigbeeResponse);

  // Returns once the radio is searching (new device) or back on its network
  // (already paired). After a timeout it will search all channels next time.
  esp_zb_cfg_t config = ZIGBEE_DEFAULT_ED_CONFIG();
  config.nwk_cfg.zed_cfg.keep_alive = 10000;  // longer than a normal wake-up
  Zigbee.setTimeout(CONNECT_TIMEOUT_MS);
  radioStarted = true;
  if (!Zigbee.begin(&config)) {
    Serial.println("Could not reach the saved network");
    if (!STAY_AWAKE) sleepAfterFailure();
    delay(2000);
    ESP.restart();
  }
  pairing = esp_zb_bdb_is_factory_new();

  for (uint8_t endpoint : {UV_ENDPOINT, BATTERY_MV_ENDPOINT}) {
    if (!allowManualReports(endpoint)) Serial.printf("Could not set up reporting for endpoint %u\n", endpoint);
  }

  int8_t power = 0;
  esp_zb_get_tx_power(&power);
  esp_zb_set_tx_power(TX_POWER_DBM);
  int8_t newPower = 0;
  esp_zb_get_tx_power(&newPower);
  Serial.printf("Transmit power: %d dBm, now %d dBm\n", power, newPower);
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
    thisWake.connected = connectedAt;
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
