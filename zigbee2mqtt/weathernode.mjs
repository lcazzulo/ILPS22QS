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
    description: 'Outdoor temperature and pressure sensor (ESP32-C6)',
    extend: [
        m.temperature(),
        // The firmware sends the pressure in 0.1 hPa steps as scaledValue; the
        // default measuredValue is only in whole hPa. The unit is set here because
        // the library's default is kPa in some versions.
        m.pressure({attribute: 'scaledValue', scale: 10, unit: 'hPa'}),
    ],
};
