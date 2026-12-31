# Flashing and pairing memo

The XIAO has two tiny buttons next to the USB-C connector: **B** (BOOT) and **R** (RESET).

> **With the switch on, USB-C also charges the battery.** Only with a Li-ion cell, and
> not below 0 °C. See [WIRING.md](WIRING.md).

Run all commands from the `ESP32-C6` folder.

## Flash a new version

The node is asleep most of the time, so put it in programming mode first:

1. Hold **BOOT**.
2. Press and release **RESET**.
3. Release **BOOT**.
4. Upload:
   ```
   .venv/Scripts/pio.exe run -e xiao_c6 -t upload
   ```
5. Press and release **RESET** to start the new firmware.

Flashing keeps the pairing.

## Show the log

1. Press and release **RESET**. The node stays awake for 60 s.
2. Wait 2 s, then run (Ctrl+C to quit):
   ```
   .venv/Scripts/pio.exe device monitor
   ```

To keep the log open all the time, set `STAY_AWAKE` to `true` in `src/main.cpp` and flash.
Set it back to `false` before running on batteries.

## Refresh the device in Zigbee2MQTT

Needed when the firmware gets a new sensor or a new reading. No pairing required.

1. If `zigbee2mqtt/weathernode.mjs` changed, copy it to the `external_converters` folder and
   restart Zigbee2MQTT.
2. Press and release **RESET**.
3. Within 60 s, click **Interview** on the device page, then **Reconfigure**.

## Force a new pairing

Only needed if the node has lost the network, or to move it to another one.

1. Turn on **Permit join** in Zigbee2MQTT.
2. Press and release **RESET**.
3. Within 60 s, hold **BOOT** on its own for at least 5 s, until the log shows
   `Forgetting the network and restarting`.
4. The node joins, then stays awake for 60 s while Zigbee2MQTT sets it up.

Do not hold BOOT while pressing RESET here: that starts programming mode.

## If something goes wrong

| Problem | What to do |
|---|---|
| Upload or monitor finds no port | The node is asleep. Use programming mode to upload, or press RESET for the log. |
| Nothing happens after flashing | It is still in programming mode. Press RESET. |
| `Waiting for the network` | Not paired. Turn on Permit join. After 3 minutes it sleeps until RESET. |
| `Could not reach the saved network` | Zigbee2MQTT is down or out of range. It retries by itself, after up to 16 minutes. |
| `No answer from the coordinator` | Check that Zigbee2MQTT is running. If it is, press RESET and click Reconfigure. |
| Wrong or old details in Zigbee2MQTT | Press RESET and click Interview. |
