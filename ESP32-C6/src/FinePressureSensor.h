// Zigbee pressure endpoint with 0.1 hPa resolution.
//
// The standard MeasuredValue attribute is in whole hPa. The same cluster has
// optional attributes for finer values: ScaledValue = pressure in Pa x 10^Scale.
// With Scale = -1, ScaledValue is in steps of 10 Pa = 0.1 hPa.
//
// MeasuredValue stays "unknown" on purpose: each time it is updated, the Zigbee
// stack sends it by itself, which would double the number of radio messages.
#pragma once

#include <Zigbee.h>

class FinePressureSensor : public ZigbeePressureSensor {
public:
  explicit FinePressureSensor(uint8_t endpoint) : ZigbeePressureSensor(endpoint) {}

  // Adds the fine attributes. Call once, before Zigbee.addEndpoint().
  bool begin(float minHpa, float maxHpa) {
    int16_t value = INT16_MIN;  // "unknown" until the first measurement
    int16_t min = toTenths(minHpa);
    int16_t max = toTenths(maxHpa);
    int8_t scale = -1;
    constexpr uint8_t READ = ESP_ZB_ZCL_ATTR_ACCESS_READ_ONLY;
    constexpr uint8_t READ_REPORT = READ | ESP_ZB_ZCL_ATTR_ACCESS_REPORTING;

    return setMinMaxValue(lroundf(minHpa), lroundf(maxHpa))
           && setDefaultValue(ESP_ZB_ZCL_ATTR_PRESSURE_MEASUREMENT_VALUE_UNKNOWN)
           && add(ESP_ZB_ZCL_ATTR_PRESSURE_MEASUREMENT_SCALED_VALUE_ID, ESP_ZB_ZCL_ATTR_TYPE_S16, READ_REPORT, &value)
           && add(ESP_ZB_ZCL_ATTR_PRESSURE_MEASUREMENT_MIN_SCALED_VALUE_ID, ESP_ZB_ZCL_ATTR_TYPE_S16, READ, &min)
           && add(ESP_ZB_ZCL_ATTR_PRESSURE_MEASUREMENT_MAX_SCALED_VALUE_ID, ESP_ZB_ZCL_ATTR_TYPE_S16, READ, &max)
           && add(ESP_ZB_ZCL_ATTR_PRESSURE_MEASUREMENT_SCALE_ID, ESP_ZB_ZCL_ATTR_TYPE_S8, READ, &scale);
  }

  // Updates the 0.1 hPa value. Send it with reportFine().
  bool setPressureHpa(float hpa) {
    int16_t tenths = toTenths(hpa);
    return setClusterAttribute(ESP_ZB_ZCL_CLUSTER_ID_PRESSURE_MEASUREMENT, ESP_ZB_ZCL_CLUSTER_SERVER_ROLE,
                               ESP_ZB_ZCL_ATTR_PRESSURE_MEASUREMENT_SCALED_VALUE_ID, &tenths)
           == ESP_ZB_ZCL_STATUS_SUCCESS;
  }

  // Sends the 0.1 hPa value.
  bool reportFine() {
    esp_zb_zcl_report_attr_cmd_t cmd = {};
    cmd.address_mode = ESP_ZB_APS_ADDR_MODE_DST_ADDR_ENDP_NOT_PRESENT;
    cmd.attributeID = ESP_ZB_ZCL_ATTR_PRESSURE_MEASUREMENT_SCALED_VALUE_ID;
    cmd.direction = ESP_ZB_ZCL_CMD_DIRECTION_TO_CLI;
    cmd.clusterID = ESP_ZB_ZCL_CLUSTER_ID_PRESSURE_MEASUREMENT;
    cmd.zcl_basic_cmd.src_endpoint = _endpoint;
    return reportClusterAttribute(&cmd);
  }

private:
  static int16_t toTenths(float hpa) { return lroundf(hpa * 10); }

  bool add(uint16_t id, uint8_t type, uint8_t access, void *value) {
    esp_zb_attribute_list_t *cluster = esp_zb_cluster_list_get_cluster(
      _cluster_list, ESP_ZB_ZCL_CLUSTER_ID_PRESSURE_MEASUREMENT, ESP_ZB_ZCL_CLUSTER_SERVER_ROLE);
    return esp_zb_cluster_add_attr(cluster, ESP_ZB_ZCL_CLUSTER_ID_PRESSURE_MEASUREMENT, id, type, access, value) == ESP_OK;
  }
};
