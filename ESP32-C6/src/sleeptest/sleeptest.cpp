// Finds what draws current during deep sleep. No radio, so a multimeter in the
// battery line does not make the board restart.
//
// Repeats three tests. Each blinks the status LED (D3) 1, 2 or 3 times to show
// its number, prepares the pins, then sleeps 40 s. Read the current while the
// LED is off:
//   1: nothing else touched
//   2: antenna switch set as in the weather node
//   3: as 2, and the sensors powered from D1, contacted, and switched off again
// RESET starts again at test 1.

#include <Arduino.h>
#include <Wire.h>

static constexpr uint8_t STATUS_LED_PIN = D3;
static constexpr uint8_t SENSOR_POWER_PIN = D1;
static constexpr uint64_t SLEEP_US = 40ULL * 1000 * 1000;

RTC_DATA_ATTR static uint8_t lastTest = 0;  // survives deep sleep, not RESET

static void setAntennaSwitch() {
  pinMode(WIFI_ENABLE, OUTPUT);
  digitalWrite(WIFI_ENABLE, LOW);
  pinMode(WIFI_ANT_CONFIG, OUTPUT);
  digitalWrite(WIFI_ANT_CONFIG, HIGH);
}

static void useSensors() {
  pinMode(SENSOR_POWER_PIN, OUTPUT);
  digitalWrite(SENSOR_POWER_PIN, HIGH);
  delay(50);
  Wire.begin(SDA, SCL);
  for (uint8_t address : {0x4a, 0x5c, 0x44, 0x53}) {
    Wire.beginTransmission(address);
    Wire.endTransmission();
  }
  Wire.end();
  pinMode(SDA, INPUT);
  pinMode(SCL, INPUT);
  digitalWrite(SENSOR_POWER_PIN, LOW);
}

void setup() {
  const uint8_t test = lastTest % 3 + 1;
  lastTest = test;

  pinMode(STATUS_LED_PIN, OUTPUT);
  for (int i = 0; i < test; i++) {
    digitalWrite(STATUS_LED_PIN, HIGH);
    delay(300);
    digitalWrite(STATUS_LED_PIN, LOW);
    delay(300);
  }

  if (test >= 2) setAntennaSwitch();
  if (test >= 3) useSensors();

  esp_sleep_enable_timer_wakeup(SLEEP_US);
  esp_deep_sleep_start();
}

void loop() {}
