"""Read the ILPS22QS (and optionally a TMP117) periodically and publish the values to MQTT."""

import argparse
import json
import logging
import os
import signal
import threading

import paho.mqtt.client as mqtt

from ilps22qs import ILPS22QS, ILPS22QSError
from pressure import PressureHistory, sea_level_pressure
from tmp117 import TMP117, TMP117Error

log = logging.getLogger("ilps22qs_mqtt")


def parse_args() -> argparse.Namespace:
    env = os.environ.get
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--broker", default=env("MQTT_BROKER", "mira.luca-cazzulo.me"))
    p.add_argument("--port", type=int, default=int(env("MQTT_PORT", "1883")))
    p.add_argument("--prefix", default=env("MQTT_PREFIX", "ilps22qs"), help="ILPS22QS topic prefix")
    p.add_argument("--interval", type=float, default=float(env("INTERVAL", "10")), help="seconds")
    p.add_argument("--i2c-bus", type=int, default=int(env("I2C_BUS", "1")))
    p.add_argument("--averaging", type=int, default=int(env("AVERAGING", "64")))
    p.add_argument(
        "--tmp117-address",
        default=env("TMP117_ADDRESS", "0x4a"),
        help="TMP117 I2C address; empty string disables the TMP117",
    )
    p.add_argument("--tmp117-prefix", default=env("TMP117_PREFIX", "tmp117"), help="TMP117 topic prefix")
    p.add_argument(
        "--altitude",
        type=float,
        default=float(env("ALTITUDE", "140")),
        help="sensor altitude above sea level in metres, for sea-level pressure",
    )
    p.add_argument(
        "--history-file",
        default=env("PRESSURE_HISTORY_FILE", "pressure_history.json"),
        help="where recent pressure samples are kept for the 3 h trend",
    )
    p.add_argument(
        "--ha-discovery-prefix",
        default=env("HA_DISCOVERY_PREFIX", "homeassistant"),
        help="Home Assistant MQTT discovery prefix; empty string disables discovery",
    )
    p.add_argument("--log-level", default=env("LOG_LEVEL", "INFO"))
    return p.parse_args()


def ha_discovery_messages(args, status_topic, entities):
    """Return (topic, payload) pairs announcing the sensors to Home Assistant.

    entities: list of (device, key, name, state_topic, device_class, unit, precision),
    where device is (identifier, name, manufacturer, model).
    """
    messages = []
    for (dev_id, dev_name, manufacturer, model), key, name, state_topic, device_class, unit, precision in entities:
        config = {
            "name": name,
            "unique_id": f"{dev_id}_{key}",
            "state_topic": state_topic,
            "availability_topic": status_topic,
            "state_class": "measurement",
            "unit_of_measurement": unit,
            "suggested_display_precision": precision,
            "device": {
                "identifiers": [dev_id],
                "name": dev_name,
                "manufacturer": manufacturer,
                "model": model,
            },
        }
        if device_class:
            config["device_class"] = device_class
        else:
            config["icon"] = "mdi:chart-line-variant"
        topic = f"{args.ha_discovery_prefix}/sensor/{dev_id}/{key}/config"
        messages.append((topic, json.dumps(config)))
    return messages


def main() -> None:
    args = parse_args()
    logging.basicConfig(level=args.log_level.upper(), format="%(asctime)s %(levelname)s %(message)s")

    status_topic = f"{args.prefix}/status"
    pressure_topic = f"{args.prefix}/pressure"
    temperature_topic = f"{args.prefix}/temperature"
    sea_level_topic = f"{args.prefix}/pressure_sea_level"
    trend_topic = f"{args.prefix}/pressure_trend_3h"
    tmp117_topic = f"{args.tmp117_prefix}/temperature"

    ilps_device = (args.prefix, "ILPS22QS barometer", "STMicroelectronics", "ILPS22QS")
    tmp117_device = (args.tmp117_prefix, "TMP117 thermometer", "Texas Instruments", "TMP117")

    sensor = ILPS22QS(bus=args.i2c_bus, averaging=args.averaging)
    entities = [
        (ilps_device, "pressure", "Pressure", pressure_topic, "atmospheric_pressure", "hPa", 1),
        (ilps_device, "temperature", "Temperature", temperature_topic, "temperature", "°C", 1),
        (ilps_device, "pressure_sea_level", "Sea-level pressure", sea_level_topic, "atmospheric_pressure", "hPa", 1),
        (ilps_device, "pressure_trend_3h", "Pressure trend 3h", trend_topic, None, "hPa", 1),
    ]
    history = PressureHistory(args.history_file)

    tmp117 = None
    if args.tmp117_address:
        try:
            tmp117 = TMP117(bus=args.i2c_bus, address=int(args.tmp117_address, 0))
        except (OSError, TMP117Error) as e:
            log.error("TMP117 not available at %s, continuing without it: %s", args.tmp117_address, e)
        else:
            entities.append((tmp117_device, "temperature", "Temperature", tmp117_topic, "temperature", "°C", 2))

    client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=f"{args.prefix}-publisher")
    client.will_set(status_topic, "offline", qos=1, retain=True)
    client.reconnect_delay_set(min_delay=1, max_delay=60)

    discovery = ha_discovery_messages(args, status_topic, entities) if args.ha_discovery_prefix else []
    ha_status_topic = f"{args.ha_discovery_prefix}/status"

    def publish_discovery():
        for topic, payload in discovery:
            client.publish(topic, payload, qos=1, retain=True)
        if discovery:
            log.info("published Home Assistant discovery for %d sensors", len(discovery))

    def on_connect(client, userdata, flags, reason_code, properties):
        if reason_code.is_failure:
            log.error("MQTT connect failed: %s", reason_code)
            return
        log.info("connected to %s:%d", args.broker, args.port)
        publish_discovery()
        client.publish(status_topic, "online", qos=1, retain=True)
        if discovery:
            client.subscribe(ha_status_topic)

    def on_message(client, userdata, msg):
        # Home Assistant announces "online" when it (re)starts: re-send discovery then.
        if msg.topic == ha_status_topic and msg.payload == b"online":
            publish_discovery()
            client.publish(status_topic, "online", qos=1, retain=True)

    def on_disconnect(client, userdata, flags, reason_code, properties):
        log.warning("disconnected from broker: %s", reason_code)

    client.on_connect = on_connect
    client.on_message = on_message
    client.on_disconnect = on_disconnect
    client.connect_async(args.broker, args.port, keepalive=60)
    client.loop_start()

    stop = threading.Event()
    signal.signal(signal.SIGTERM, lambda *_: stop.set())
    signal.signal(signal.SIGINT, lambda *_: stop.set())

    try:
        while not stop.is_set():
            tmp117_temperature = None
            if tmp117 is not None:
                try:
                    tmp117_temperature = tmp117.read()
                except (OSError, TMP117Error) as e:
                    log.error("TMP117 read failed: %s", e)
                else:
                    log.debug("TMP117 temperature=%.3f C", tmp117_temperature)
                    client.publish(tmp117_topic, f"{tmp117_temperature:.2f}", retain=True)

            try:
                pressure, temperature = sensor.read()
            except (OSError, ILPS22QSError) as e:
                log.error("ILPS22QS read failed: %s", e)
            else:
                outdoor_t = tmp117_temperature if tmp117_temperature is not None else temperature
                sea_level = sea_level_pressure(pressure, args.altitude, outdoor_t)
                history.add(pressure)
                trend = history.trend()
                log.debug(
                    "ILPS22QS pressure=%.2f hPa sea_level=%.2f hPa trend=%s temperature=%.2f C",
                    pressure, sea_level, trend, temperature,
                )
                client.publish(pressure_topic, f"{pressure:.2f}", retain=True)
                client.publish(temperature_topic, f"{temperature:.2f}", retain=True)
                client.publish(sea_level_topic, f"{sea_level:.2f}", retain=True)
                if trend is not None:
                    client.publish(trend_topic, f"{trend:.2f}", retain=True)

            stop.wait(args.interval)
    finally:
        log.info("shutting down")
        history.save()
        client.publish(status_topic, "offline", qos=1, retain=True).wait_for_publish(timeout=5)
        client.loop_stop()
        client.disconnect()
        sensor.close()
        if tmp117 is not None:
            tmp117.close()


if __name__ == "__main__":
    main()
