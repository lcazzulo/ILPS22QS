# Outdoor Zigbee sensor: wiring memo

XIAO ESP32-C6 + TMP117 + ILPS22QS + SHT45 + LTR390, powered by 3× AA NiMH (Energizer NH15, 2300 mAh).

> **Never plug in USB-C while the batteries are connected.** The board's charger is
> for Li-ion only and can overheat NiMH cells or make them leak. Switch off first.

## Sensors (all share the same four wires)

| Sensor pin      | XIAO pin    |
|-----------------|-------------|
| VCC / VIN / 3V3 | D1 (GPIO1)  |
| GND             | GND         |
| SDA             | D4 (GPIO22) |
| SCL             | D5 (GPIO23) |

- The firmware switches D1 on only while measuring (about half a second per
  wake-up), so the power LEDs on the sensor boards use almost nothing. They
  should flash briefly once a minute and stay dark in between.
- Connect nothing else to D1: a pin can only supply about 20 mA.
- With the sensors on 3V3 instead, the firmware still works, but the LEDs stay on.
- I2C addresses: TMP117 `0x4a`, ILPS22QS `0x5c`, SHT45 `0x44`, LTR390 `0x53`.
- SHT45: leave the white PTFE filter on, and mount it in moving air.
- LTR390: needs a clear view of the sky, through a window that lets UV pass.
- **Tested:** SHT45 humidity and LTR390 light work on the real sensors. LTR390 UV has only read 0 indoors so far; it still needs checking in sunlight.
- Keep the existing address/CS wires or jumpers on the sensor boards.
- Do not power the sensors from BAT+ (up to 4.2 V).

## Status LED

```
D3 (GPIO21) ──[330 Ω]──►|── GND
                     LED (long leg toward the resistor)
```

- On while the node is awake after RESET, power-on or pairing (about a minute),
  then a short flash at every wake-up.
- 330–470 Ω gives a few mA, plenty for a bright LED. A larger resistor makes it
  dimmer and saves a little more battery.
- The sensor boards' own power LEDs also flash at every wake-up, while measuring.
- **Quick blinks at start:** 3 = restarted because the supply voltage dipped
  (check contacts, add the capacitor below), 5 = restarted after a crash.
- If the supply dips when the radio starts, add 220–470 µF across BAT+ and BAT−
  (+ leg to BAT+), close to the board.

## Battery and voltage measurement

```
Battery + ──[switch]──┬────────── BAT+
                      │
                   [220 kΩ]
                      │
                      ├────┬───── D0 / A0 (GPIO0)
                      │    │
                   [220 kΩ] [100 nF]
                      │    │
Battery − ────────────┴────┴───── BAT− / GND
```

- BAT+ and BAT− are the pads on the underside of the board.
- D0 sees half the battery voltage; the firmware multiplies it by 2.
- The divider is on the XIAO side of the switch, so nothing drains when it is off.

## Checks before first power-up

1. Batteries out: no short between BAT+ and BAT−, or between 3V3 and GND.
2. Batteries in, switch off: polarity correct, pack at 4.2 V or less.
3. Switch on: D0 to GND reads about half the pack voltage.

## Use

- **Programming:** switch off, then connect USB-C.
- **Running:** USB-C unplugged, then switch on.
- **Charging:** take the cells out and use a NiMH charger. Let them rest for a few
  hours, then check the pack is at 4.2 V or less before switching on.

## Parts

- Seeed XIAO ESP32-C6
- TMP117 and ILPS22QS boards
- Adafruit SHT45 board with PTFE filter (product 6174)
- LTR390 board
- 3× AA NiMH cells and holder
- 2× 220 kΩ resistors
- 1× LED and a 330–470 Ω resistor (status light)
- 1× 100 nF ceramic capacitor (marked "104")
- Small switch for the battery + wire
- TFA 98.1114.02 cover (inside Ø 60 × 160 mm)
- Slim plastic box or tube for the electronics
