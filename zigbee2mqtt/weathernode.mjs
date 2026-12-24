// Zigbee2MQTT 2.x external converter for the ESP32-C6 weather node.
//
// Install: copy to the external_converters folder in the Zigbee2MQTT data
// directory (next to configuration.yaml), restart Zigbee2MQTT, then click
// Reconfigure on the device page while the node is awake.

import * as m from 'zigbee-herdsman-converters/lib/modernExtend';

// The node sends two plain numbers on the same cluster (genAnalogInput), one per
// endpoint, as set in ESP32-C6/src/main.cpp.
const UV_ENDPOINT = 13;
const BATTERY_MV_ENDPOINT = 14;

// Reads presentValue only from the given endpoint, so the two numbers don't mix.
function analogFrom(endpoint, name, decimals) {
    return (model, msg) => {
        const value = msg.data.presentValue;
        if (msg.endpoint.ID !== endpoint || typeof value !== 'number') return;
        return {[name]: Number(value.toFixed(decimals))};
    };
}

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
            fzConvert: analogFrom(UV_ENDPOINT, 'uv_index', 1),
        }),
        // Battery percentage, sent by the node about once an hour, so no
        // reporting is set up.
        m.battery({voltage: false, percentageReporting: false}),
        // Battery voltage in millivolts, sent with the percentage. The standard
        // Zigbee battery voltage only has 0.1 V steps, so the node sends it as a
        // plain number instead, under Zigbee2MQTT's usual name.
        m.numeric({
            name: 'voltage',
            cluster: 'genAnalogInput',
            attribute: 'presentValue',
            description: 'Battery voltage',
            unit: 'mV',
            access: 'STATE',
            precision: 0,
            fzConvert: analogFrom(BATTERY_MV_ENDPOINT, 'voltage', 0),
        }),
    ],
};
