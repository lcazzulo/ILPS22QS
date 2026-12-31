# Outdoor Zigbee sensor: wiring memo

XIAO ESP32-C6 + TMP117 + ILPS22QS + SHT45 + LTR390, powered by one Li-ion cell (3.7 V, 3200 mAh, two wires, JST PH 2.0 plug).

> **Switch off before plugging in USB-C.** The XIAO charges the battery whenever USB-C
> is plugged in and the switch is on. We charge it on a separate charger instead, see
> [Charging](#charging). Only use a single 3.7 V Li-ion or LiPo cell with a protection
> circuit.

> **Change wires only with everything off:** battery switch off and USB-C unplugged.
> Connect the battery only with the switch off, and check the polarity with a meter
> before switching on. Two boards were damaged in December 2026, see
> [Damaged boards](#damaged-boards).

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
  (check the contacts and the 470 µF capacitor), 5 = restarted after a crash.

## Battery protection

Fit this before connecting the battery to a board.

```
Battery + ──[PTC fuse 500 mA]──[switch]──┬──────┬──── BAT+
                                         │      │
                                    1N5822    470 µF
                              (stripe to BAT+)  (+ to BAT+)
                                         │      │
Battery − ───────────────────────────────┴──────┴──── BAT− / GND
```

- **1N5822 diode:** does nothing normally. With a reversed battery it carries the
  current instead of the board, and the fuse then limits it. The stripe must point
  to BAT+: the other way round, it shorts the battery.
- **470 µF capacitor (10 V or more):** absorbs the spike at switch-on and helps when
  the radio starts. Place it close to the board.
- **Keyed connector** (JST PH 2.0) between battery and board. Keyed does not mean the
  right polarity: ready-made cables do not all use the same colours. Measure the
  battery plug (V DC, red probe on the red wire: a positive voltage) and check that
  its + side goes to BAT+.
- This greatly reduces a reversed voltage but does not remove it completely.

## Battery voltage measurement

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

1. Bare board, no battery or USB: measure the resistance from BAT+ (red) to BAT−
   (black) once the reading settles. A good board showed about 300 kΩ.
2. Protection circuit without the board: switch on, about +4 V at the BAT wires
   with the right polarity. Switch off again.
3. All connected, battery unplugged: no short between BAT+ and BAT−, or between 3V3
   and GND. All sensor VCC wires on D1, none on 3V3.
4. Battery plugged in, switch off: polarity correct, 3.3 to 4.2 V.
5. Switch on: D0 to GND reads about half the battery voltage.

After changing the wiring, repeat steps 3 to 5. If the board behaves strangely,
disconnect everything and repeat step 1.

## Sleep current

Firmware `xiao_c6_sleeptest` (no radio) blinks the status LED 1 to 3 times, then
sleeps for 40 s. A good bare board drew 22 µA. The divider should add about 9 µA,
and the sensors on D1 almost nothing.

With the weather node firmware, a meter in the battery line can make the node
restart when the radio starts.

## Damaged boards

| Board | BAT+ to BAT− | What happened |
|---|---|---|
| Good, for comparison | 300 kΩ | 22 µA in deep sleep |
| First | 270 Ω | About 25 mA in deep sleep, battery empty in under 5 days |
| Second | 1.4 kΩ | 300 kΩ and 22 µA before. Now erratic; sensors do not work from D1 |

The cause is not certain. The main suspect is a brief reversed contact at the
battery holder. Moving a jumper while powered is also possible (3V3 is next to
GND). Do not connect batteries to these boards again. The second one works from a
USB charger with the sensors on 3V3.

## Low battery

- Below 3.3 V the node sends its values one last time, then sleeps and only checks
  the battery once an hour. It starts again by itself at 3.6 V, or after RESET.
- This does not replace the cell's own protection circuit.
- To run on USB without a battery, set `LOW_BATTERY_SLEEP` to `false` in
  `src/main.cpp`: D0 may otherwise read a false low voltage and stop the node.

## Use

- **Programming:** switch off, then connect USB-C.
- **Running:** USB-C unplugged, then switch on.
- After changing the battery or board, redo `BATTERY_CALIBRATION` in `src/main.cpp`,
  with USB-C unplugged.

## Charging

Use a separate charger board for one Li-ion cell (4.2 V), such as a TP4056 board with
protection (pads B+, B−, OUT+ and OUT−).

1. Switch the node off and unplug the battery from it. Never connect the battery to the
   charger and the XIAO at the same time.
2. Check the polarity, then connect the battery to **B+ and B−**. Most of these boards
   are not protected against a reversed battery.
3. Plug USB-C into the charger. At 1 A, a full charge takes about 4 to 5 hours.
4. When it is full, unplug USB-C, then the battery. It should read about 4.2 V, never
   more than 4.25 V.

- **Never charge below 0 °C.** In winter bring the battery indoors and let it warm up.
- Charge on a surface that does not burn, only while someone is home and awake.
- The charger chip gets quite warm, but the battery should stay barely warm. If it gets
  hot, swells or smells, unplug the charger.
- Stop using a battery that is swollen, dented or damaged.

## Parts

- Seeed XIAO ESP32-C6
- TMP117 and ILPS22QS boards
- Adafruit SHT45 board with PTFE filter (product 6174)
- LTR390 board
- 1× protected Li-ion cell, 3.7 V 3200 mAh, two wires, 70 × 18.5 mm
- Separate charger board for one Li-ion cell, 4.2 V (TP4056 with protection, for example)
- 2× 220 kΩ resistors
- 1× LED and a 330–470 Ω resistor (status light)
- 1× 100 nF ceramic capacitor (marked "104")
- Small switch for the battery + wire
- 1× PTC resettable fuse, 500 mA
- 1× 1N5822 Schottky diode
- 1× 470 µF electrolytic capacitor, 10 V or more
- Keyed battery connector (JST PH 2.0)
- TFA 98.1114.02 cover (inside Ø 60 × 160 mm)
- Slim plastic box or tube for the electronics
