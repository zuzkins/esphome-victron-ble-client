#pragma once

#include "esphome/components/ble_client/ble_client.h"
#include "esphome/components/sensor/sensor.h"
#include "esphome/components/text_sensor/text_sensor.h"
#include "esphome/core/component.h"
#include "protocol.h"
#include <vector>

namespace esphome::victron_mppt_ble {

class VictronMPPT final : public Component, public ble_client::BLEClientNode {
 public:
  void setup() override;
  void dump_config() override;
  void gattc_event_handler(esp_gattc_cb_event_t event, esp_gatt_if_t iface,
                           esp_ble_gattc_cb_param_t *param) override;
  void gap_event_handler(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *param) override;
  void set_log_packets(bool enabled);
  bool capturing() const;
  void add_sensor(uint16_t reg, uint8_t offset, sensor::Sensor *sensor);
  void add_row(uint16_t reg, text_sensor::TextSensor *target);
  void set_pv_current(sensor::Sensor *value) { pv_.target = value; }
  void set_battery_power(sensor::Sensor *value) { battery_.target = value; }
  void set_load_power(sensor::Sensor *value) { load_.target = value; }

 private:
  enum class Phase { IDLE, AUTH, SUBSCRIBE, ACTIVE };
  struct Binding {
    uint16_t reg;
    uint8_t offset;
    sensor::Sensor *target;
    uint32_t updated;
  };
  struct Derived {
    uint16_t voltage_reg;
    uint16_t other_reg;
    sensor::Sensor *target{nullptr};
    float voltage{NAN};
    float other{NAN};
    uint32_t voltage_at{0};
    uint32_t other_at{0};
  };
  struct Row {
    uint16_t reg;
    text_sensor::TextSensor *target;
    uint32_t updated;
  };
  Derived pv_{0xEDBB, 0xEDBC};
  Derived battery_{0xED8D, 0xED8F};
  struct CurrentSample {
    float amps{NAN};
    uint32_t at{0};
    bool updated{false};
  };
  CurrentSample fine_current_;
  CurrentSample coarse_current_;
  bool battery_voltage_updated_{false};
  Derived load_{0xEDA9, 0xEDAD};

  void add_register_(uint16_t reg);
  void discover_();
  void subscribe_();
  bool inputs_fresh_(const Derived &pair, uint32_t now) const;
  void update_battery_(uint32_t now);
  void publish_derived_(Derived &pair, uint32_t now);
  void tick_();
  void send_(Packet packet);
  void received_(uint16_t reg, const uint8_t *data, size_t size);
  void reset_();
  void fail_(const char *reason);
  void trace_(const char *direction, unsigned channel, const uint8_t *data, size_t size);

  std::vector<Binding> bindings_;
  std::vector<Row> rows_;
  std::vector<uint16_t> registers_;
  Decoder decoder_;
  Phase phase_{Phase::IDLE};
  uint16_t handles_[3]{};
  uint16_t descriptors_[3]{};
  esp_gatt_write_type_t write_types_[2]{};
  uint8_t subscribing_{0};
  uint16_t pending_{0};
  uint32_t waiting_since_{0};
  uint32_t capture_started_{0};
  uint32_t packet_number_{0};
  uint32_t last_data_{0};
  uint32_t last_refresh_{0};
  uint32_t last_poll_{0};
  uint32_t last_archive_{0};
  bool read_archive_{true};
  size_t startup_{0};
  size_t next_{0};
  bool ping_due_{false};
  bool log_packets_{false};
};

}  // namespace esphome::victron_mppt_ble
