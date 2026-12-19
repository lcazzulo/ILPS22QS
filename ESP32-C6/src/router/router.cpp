// Zigbee router (range extender) on a XIAO ESP32-C6.
//
// Relays messages between the weather node and the rest of the network. It
// never sleeps, so power it from a USB charger, not from batteries. Place it
// between the weather node and the house, e.g. on a windowsill facing it.
//
// Build and upload with the "xiao_c6_router" environment:
//   .venv/Scripts/pio.exe run -e xiao_c6_router -t upload
//
// Pairing: turn on Permit join in Zigbee2MQTT, then power it on. Hold BOOT
// for 5 s to leave the network and pair again.
//
// The LED flashes for every message it relays from a battery device that uses
// it as parent (the weather node), and the serial monitor shows that message's
// signal strength: handy for trying antenna positions.

#include <Arduino.h>
#ifndef ZIGBEE_MODE_ZCZR
#error "Build with the xiao_c6_router environment (Zigbee router mode)"
#endif

#include "Zigbee.h"

// Set to true when an antenna is plugged into the u.FL connector. The board
// otherwise uses its small built-in ceramic antenna.
static constexpr bool EXTERNAL_ANTENNA = false;

// Transmit power in dBm. The ESP32-C6 goes up to +20. A router is mains
// powered, so there is no reason to save energy here.
static constexpr int8_t TX_POWER_DBM = 20;

static constexpr uint8_t ROUTER_ENDPOINT = 1;
static constexpr uint32_t FACTORY_RESET_HOLD_MS = 5000;
static constexpr uint8_t LED_PIN = LED_BUILTIN;  // yellow user LED, on when LOW
static constexpr uint32_t FLASH_MS = 80;
static constexpr uint32_t CHILD_LIST_REFRESH_MS = 30000;

static ZigbeeRangeExtender zbRouter(ROUTER_ENDPOINT);

// Blinks the LED while Zigbee2MQTT asks the device to identify itself.
static void identify(uint16_t seconds) {
  static bool on = false;
  on = seconds > 0 && !on;
  digitalWrite(LED_PIN, on ? LOW : HIGH);
}

// Messages received by the radio, handed from the Zigbee task to loop().
struct Heard {
  uint16_t from;  // short (network) address of the sender
  int8_t rssi;
};
static Heard heard[16];
static volatile uint8_t heardWrite = 0;
static uint8_t heardRead = 0;

// Called by the Zigbee stack for every frame the radio receives, before it is
// handled. Keeps only data frames with a short sender address. Must stay
// short: no printing or waiting here.
static bool onRadioFrame(const uint8_t *frame, const esp_ieee802154_frame_info_t *info) {
  const uint8_t length = frame[0];  // the frame follows this length byte
  if (length < 9) return false;
  const uint16_t control = frame[1] | (frame[2] << 8);
  if ((control & 0x7) != 1) return false;  // not a data frame (ack, beacon, command)
  const uint8_t destMode = (control >> 10) & 0x3;
  const uint8_t srcMode = (control >> 14) & 0x3;
  const bool samePan = control & (1 << 6);
  if (srcMode != 2) return false;  // sender gave no short address

  uint8_t at = 4;  // length byte, frame control (2), sequence number
  if (destMode != 0) at += 2 + (destMode == 3 ? 8 : 2);
  if (!samePan) at += 2;
  if (at + 2 > length) return false;

  const uint8_t slot = heardWrite;
  heard[slot] = {(uint16_t)(frame[at] | (frame[at + 1] << 8)), info->rssi};
  heardWrite = (slot + 1) % 16;  // the oldest is dropped if loop() falls behind
  return false;                  // let the stack handle it as usual
}

// The battery devices that currently use this router as parent, with the link
// quality the Zigbee stack keeps for each (0-255, used to choose routes). The
// radio's own per-frame LQI is not on that scale on the ESP32-C6.
static uint16_t children[20];
static uint8_t childLqi[20];
static uint8_t childCount = 0;

static void refreshChildren() {
  childCount = 0;
  esp_zb_nwk_info_iterator_t it = ESP_ZB_NWK_INFO_ITERATOR_INIT;
  esp_zb_nwk_neighbor_info_t neighbor;
  esp_zb_lock_acquire(portMAX_DELAY);
  while (childCount < 20 && esp_zb_nwk_get_next_neighbor(&it, &neighbor) == ESP_OK) {
    if (neighbor.relationship != ESP_ZB_NWK_RELATIONSHIP_CHILD) continue;
    children[childCount] = neighbor.short_addr;
    childLqi[childCount] = neighbor.lqi;
    childCount++;
  }
  esp_zb_lock_release();
}

// Position in the children list, or -1 if the address is not a child.
static int childIndex(uint16_t address) {
  for (uint8_t i = 0; i < childCount; i++) {
    if (children[i] == address) return i;
  }
  return -1;
}

// Flashes the LED and prints the signal for each message from a child.
static void showRelayed() {
  static uint32_t flashedAt = 0;
  static uint32_t refreshedAt = 0;
  static bool lit = false;

  while (heardRead != heardWrite) {
    const Heard h = heard[heardRead];
    heardRead = (heardRead + 1) % 16;
    // A device that just joined is not in the list yet: look it up again.
    if (childIndex(h.from) < 0 && millis() - refreshedAt > 1000) {
      refreshChildren();
      refreshedAt = millis();
    }
    if (childIndex(h.from) < 0) continue;
    refreshChildren();  // for the current link quality
    refreshedAt = millis();
    const int i = childIndex(h.from);
    if (i < 0) continue;
    Serial.printf("Relaying for 0x%04X: RSSI %d dBm, LQI %u\n", h.from, h.rssi, childLqi[i]);
    digitalWrite(LED_PIN, LOW);
    lit = true;
    flashedAt = millis();
  }
  if (lit && millis() - flashedAt > FLASH_MS) {
    digitalWrite(LED_PIN, HIGH);
    lit = false;
  }
  // Also forget devices that have moved to another parent.
  if (millis() - refreshedAt > CHILD_LIST_REFRESH_MS) {
    refreshChildren();
    refreshedAt = millis();
  }
}

// The XIAO has an RF switch between the built-in and the external antenna.
// GPIO3 LOW powers the switch, GPIO14 selects the antenna (HIGH = external).
static void selectAntenna() {
  pinMode(WIFI_ENABLE, OUTPUT);
  digitalWrite(WIFI_ENABLE, LOW);
  pinMode(WIFI_ANT_CONFIG, OUTPUT);
  digitalWrite(WIFI_ANT_CONFIG, EXTERNAL_ANTENNA ? HIGH : LOW);
}

static void checkResetButton() {
  static uint32_t pressedSince = 0;
  if (digitalRead(BOOT_PIN) == HIGH) {
    pressedSince = 0;
    return;
  }
  if (pressedSince == 0) pressedSince = millis();
  if (millis() - pressedSince > FACTORY_RESET_HOLD_MS) {
    Serial.println("Leaving the network, pair again with Permit join on");
    delay(500);
    Zigbee.factoryReset();  // restarts the chip
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(LED_PIN, OUTPUT);
  digitalWrite(LED_PIN, HIGH);  // off
  pinMode(BOOT_PIN, INPUT_PULLUP);
  selectAntenna();
  Serial.printf("Antenna: %s\n", EXTERNAL_ANTENNA ? "external" : "built-in");

  zbRouter.setManufacturerAndModel("DIY", "WeatherRouter");
  zbRouter.onIdentify(identify);
  Zigbee.addEndpoint(&zbRouter);

  esp_zb_cfg_t config = ZIGBEE_DEFAULT_ROUTER_CONFIG();
  config.nwk_cfg.zczr_cfg.max_children = 20;  // battery devices it can serve
  if (!Zigbee.begin(&config)) {
    Serial.println("Zigbee failed to start, restarting");
    delay(2000);
    ESP.restart();
  }

  int8_t power = 0;
  esp_zb_get_tx_power(&power);
  esp_zb_set_tx_power(TX_POWER_DBM);
  int8_t newPower = 0;
  esp_zb_get_tx_power(&newPower);
  Serial.printf("Transmit power: %d dBm, now %d dBm\n", power, newPower);

  if (esp_zb_mac_raw_frame_handler_register(onRadioFrame) != ESP_OK) {
    Serial.println("Could not watch the radio, the LED will not flash");
  }
}

void loop() {
  static bool wasConnected = false;
  static uint32_t lastMessage = 0;

  checkResetButton();

  bool connected = Zigbee.connected();
  if (connected != wasConnected) {
    wasConnected = connected;
    Serial.println(connected ? "Connected, relaying messages" : "Not connected");
  }
  if (!connected && millis() - lastMessage > 5000) {
    lastMessage = millis();
    Serial.println("Waiting for the network (is Permit join on?)");
  }
  if (connected) showRelayed();
  delay(10);
}
