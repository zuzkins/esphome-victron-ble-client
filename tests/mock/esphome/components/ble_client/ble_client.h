#pragma once
#include <cassert>
#include <functional>
#include <cmath>
#include <string>
#include <cstdint>
#include <cstdio>
#include <vector>
#include <cstring>
enum Events {
  ESP_GATTC_SEARCH_CMPL_EVT,
  ESP_GATTC_REG_FOR_NOTIFY_EVT,
  ESP_GATTC_WRITE_DESCR_EVT,
  ESP_GATTC_WRITE_CHAR_EVT,
  ESP_GATTC_NOTIFY_EVT,
  ESP_GATTC_DISCONNECT_EVT,
  ESP_GATTC_CLOSE_EVT,
  ESP_GAP_BLE_AUTH_CMPL_EVT
};
using esp_gattc_cb_event_t = int;
using esp_gatt_if_t = int;
using esp_gap_ble_cb_event_t = int;
using esp_gatt_write_type_t = int;
enum {
  ESP_OK = 0,
  ESP_GATT_OK = 0,
  ESP_GATT_CHAR_PROP_BIT_NOTIFY = 1,
  ESP_GATT_CHAR_PROP_BIT_INDICATE = 2,
  ESP_GATT_CHAR_PROP_BIT_WRITE = 4,
  ESP_GATT_CHAR_PROP_BIT_WRITE_NR = 8,
  ESP_GATT_WRITE_TYPE_RSP = 1,
  ESP_GATT_WRITE_TYPE_NO_RSP = 2,
  ESP_GATT_AUTH_REQ_NONE = 0
};
struct Event {
  unsigned handle = 0;
  int status = 0;
  uint8_t *value = nullptr;
  int value_len = 0;
};
struct esp_ble_gattc_cb_param_t {
  Event search_cmpl, reg_for_notify, write, notify;
};
struct esp_ble_gap_cb_param_t {
  struct {
    struct {
      int bd_addr = 0;
      bool success = true;
    } auth_cmpl;
  } ble_security;
};
unsigned clock_ms = 0;
unsigned millis() { return clock_ms; }
unsigned pending_handle = 0;
std::vector<uint8_t> last;
int esp_ble_gattc_write_char(int, int, int h, int n, uint8_t *p, int, int) {
  assert(!pending_handle);
  pending_handle = h;
  last.assign(p, p + n);
  return 0;
}
#define ESP_LOGCONFIG(tag, ...) ((void)(tag))
#define ESP_LOGI(tag, ...)    \
  do {                        \
    (void)(tag);              \
    std::printf(__VA_ARGS__); \
    std::puts("");            \
  } while (false)
#define ESP_LOGW(tag, fmt, reason) ((void)(reason))
namespace esphome {
struct Component {
  std::function<void()> tick;
  virtual void setup() {}
  virtual void dump_config() {}
  void set_interval(int, std::function<void()> f) { tick = f; }
};
namespace sensor {
struct Sensor {
  float state = NAN;
  bool has_state() { return true; }
  void publish_state(float s) { state = s; }
};
}  // namespace sensor
namespace text_sensor {
struct TextSensor {
  std::string state;
  void publish_state(const char *s) { state = s; }
};
}  // namespace text_sensor
namespace esp32_ble_tracker {
enum class ClientState { IDLE, ESTABLISHED };
struct ESPBTUUID {
  int index;
  static ESPBTUUID from_raw(const char *s) { return {s[7] - '1'}; }
};
}  // namespace esp32_ble_tracker
namespace ble_client {
struct Char {
  uint16_t handle;
  int properties = 5;
  struct Desc {
    uint16_t handle;
  } desc;
  Desc *get_descriptor(int id) {
    assert(id == 0x2902);
    desc.handle = handle + 1;
    return &desc;
  }
};
struct BLEClientNode {
  esp32_ble_tracker::ClientState node_state;
  virtual void gap_event_handler(int, esp_ble_gap_cb_param_t *) {}
  virtual void gattc_event_handler(int, int, esp_ble_gattc_cb_param_t *) {}
  bool enabled = true;
  bool connected() { return enabled; }
  bool check_addr(int) { return true; }
  void set_enabled(bool v) { enabled = v; }
  int get_gattc_if() { return 1; }
  int get_conn_id() { return 1; }
  BLEClientNode *parent() { return this; }
  Char ch[3] = {{55, 5, {}}, {66, 5, {}}, {77, 5, {}}};
  bool is_paired() { return false; }
  int pair() { return 0; }
  unsigned subscription = 0;
  int register_for_notify(uint16_t h) {
    subscription = h;
    return 0;
  }
  Char *get_characteristic(esp32_ble_tracker::ESPBTUUID a, esp32_ble_tracker::ESPBTUUID b) {
    assert(a.index == 0);
    return &ch[b.index - 1];
  }
};
}  // namespace ble_client
}  // namespace esphome
