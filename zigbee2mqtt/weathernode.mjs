// Zigbee2MQTT 2.x external converter for the ESP32-C6 weather node.
//
// Install: copy to the external_converters folder in the Zigbee2MQTT data
// directory (next to configuration.yaml), restart Zigbee2MQTT, then click
// Reconfigure on the device page while the node is awake.

import * as m from 'zigbee-herdsman-converters/lib/modernExtend';

export default {
    // Must match setManufacturerAndModel() in ESP32-C6/src/main.cpp.
    zigbeeModel: ['WeatherNode'],
    model: 'WeatherNode',
    vendor: 'DIY',
    description: 'Outdoor temperature, humidity, pressure, light and UV sensor (ESP32-C6)',
    extend: [
        m.temperature(),
        m.humidity(),
        // The firmware sends the pressure in 0.1 hPa steps as scaledValue; the
        // default measuredValue is only in whole hPa. The unit is set here because
        // the library's default is kPa in some versions.
        m.pressure({attribute: 'scaledValue', scale: 10, unit: 'hPa'}),
        m.illuminance({precision: 0}),
        // Zigbee has no standard type for the UV index, so it comes as a plain number.
        m.numeric({
            name: 'uv_index',
            cluster: 'genAnalogInput',
            attribute: 'presentValue',
            description: 'UV index',
            access: 'STATE_GET',
            precision: 1,
            reporting: {min: '10_SECONDS', max: '1_HOUR', change: 1},
        }),
        // Percentage and voltage (in 0.1 V steps), both sent by the node about
        // once an hour, so no reporting is set up.
        m.battery({voltage: true, percentageReporting: false}),
    ],
};
