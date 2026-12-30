#include "../../components/victron_mppt_ble/victron_mppt_ble.cpp"
using namespace esphome;
using namespace esphome::victron_mppt_ble;
static void battery_fallback(bool expose_current) {
  VictronMPPT solar;
  sensor::Sensor current, power;
  if (expose_current) solar.add_sensor(0xED8F, 0, &current);
  solar.set_battery_power(&power);
  solar.setup();
  esp_ble_gattc_cb_param_t p{};
  esp_ble_gap_cb_param_t auth{};
  auto event = [&](int e) { solar.gattc_event_handler(e, 1, &p); };
  auto connect = [&]() {
    event(ESP_GATTC_SEARCH_CMPL_EVT);
    solar.gap_event_handler(ESP_GAP_BLE_AUTH_CMPL_EVT, &auth);
    for (unsigned h : {56, 67, 78}) {
      p.write.handle = h;
      event(ESP_GATTC_WRITE_DESCR_EVT);
    }
  };
  auto tick = [&]() {
    solar.tick();
    if (pending_handle) {
      p.write.handle = pending_handle;
      pending_handle = 0;
      event(ESP_GATTC_WRITE_CHAR_EVT);
    }
  };
  auto receive = [&](auto &packet) {
    p.notify = {66, 0, packet, sizeof(packet)};
    event(ESP_GATTC_NOTIFY_EVT);
  };
  auto expect = [&](float amps) {
    if (expose_current) assert(std::fabs(current.state - amps) < 0.00001f);
    assert(std::fabs(power.state - 18.5f * amps) < 0.0001f);
  };

  uint8_t voltage[] = {8, 3, 0x19, 0xED, 0x8D, 0x42, 0x3A, 7};
  uint8_t coarse[] = {8, 3, 0x19, 0xED, 0x8F, 0x42, 1, 0};
  uint8_t fine[] = {8, 3, 0x19, 0xED, 0x8C, 0x44, 0xE2, 0xFF, 0xFF, 0xFF};
  uint8_t fine_missing[] = {8, 3, 0x19, 0xED, 0x8C, 0x44, 0xFF, 0xFF, 0xFF, 0x7F};
  uint8_t fine_short[] = {8, 3, 0x19, 0xED, 0x8C, 0x42, 0, 0};
  uint8_t paired[] = {8, 3, 0x19, 0xED, 0x8F, 0x42, 0, 0, 8, 3, 0x19, 0xED, 0x8C, 0x44, 40, 0, 0, 0};
  clock_ms = UINT32_MAX - 1000;
  connect();
  receive(voltage);
  receive(coarse);
  tick();
  expect(0.1f);
  receive(paired);
  tick();
  expect(0.04f);
  receive(fine);
  tick();
  expect(-0.03f);
  clock_ms += 20000;
  receive(voltage);
  receive(coarse);
  receive(fine_short);
  tick();
  expect(-0.03f);
  clock_ms += 10000;
  tick();
  expect(-0.03f);
  clock_ms++;
  tick();
  expect(0.1f);  // ED8C expired without a new notification.
  receive(fine);
  tick();
  expect(-0.03f);
  receive(fine_missing);
  tick();
  expect(0.1f);
  clock_ms += 20000;
  tick();
  assert(std::isnan(current.state) && std::isnan(power.state));
  receive(fine);
  tick();
  assert(std::isnan(power.state));  // Voltage has expired.
  if (expose_current) assert(std::fabs(current.state + 0.03f) < 0.00001f);
  event(ESP_GATTC_DISCONNECT_EVT);
  assert(std::isnan(current.state) && std::isnan(power.state));
  connect();
  receive(voltage);
  receive(coarse);
  tick();
  expect(0.1f);
  event(ESP_GATTC_DISCONNECT_EVT);
  clock_ms = 0;
}

int main() {
  battery_fallback(true);
  battery_fallback(false);
  VictronMPPT solar;
  sensor::Sensor power, voltage, current;
  sensor::Sensor peak;
  text_sensor::TextSensor row;
  solar.add_sensor(0xEDBC, 0, &power);
  solar.add_sensor(0xEDBB, 0, &voltage);
  solar.set_pv_current(&current);
  solar.add_sensor(0x106E, 24, &peak);
  solar.add_row(0x106E, &row);
  sensor::Sensor mode, pv_trend, load_trend;
  text_sensor::TextSensor remote, capabilities;
  solar.add_sensor(0x0200, 0, &mode);
  solar.add_sensor(0xEC89, 0, &load_trend);
  solar.add_sensor(0xEC8A, 0, &pv_trend);
  solar.add_row(0x0202, &remote);
  solar.add_row(0x0150, &capabilities);
  solar.setup();
  assert(!solar.capturing());
  solar.set_log_packets(true);
  esp_ble_gattc_cb_param_t p{};
  esp_ble_gap_cb_param_t auth{};
  auto event = [&](int e) { solar.gattc_event_handler(e, 1, &p); };
  auto begin = [&]() {
    event(ESP_GATTC_SEARCH_CMPL_EVT);
    solar.gap_event_handler(ESP_GAP_BLE_AUTH_CMPL_EVT, &auth);
    for (unsigned h : {55, 66, 77}) {
      assert(solar.subscription == h);
      p.write.handle = h + 1;
      event(ESP_GATTC_WRITE_DESCR_EVT);
    }
    assert(solar.node_state == esp32_ble_tracker::ClientState::ESTABLISHED);
  };
  auto advance = [&]() {
    clock_ms += 100;
    solar.tick();
    if (pending_handle) {
      p.write.handle = pending_handle;
      pending_handle = 0;
      event(ESP_GATTC_WRITE_CHAR_EVT);
    }
  };
  begin();
  for (int n = 0; n < 7; n++) advance();
  assert(last.size() == 6 && last.back() == 0xBB);
  uint8_t packet[] = {8, 3, 0x19, 0xED, 0xBC, 0x44, 0x10, 0x27, 0, 0, 8, 3, 0x19, 0xED, 0xBB, 0x42, 0xD0, 7};
  p.notify = {77, 0, packet, 12};
  event(ESP_GATTC_NOTIFY_EVT);
  assert(power.state == 100 && std::isnan(current.state));
  p.notify = {66, 0, packet + 12, 6};
  event(ESP_GATTC_NOTIFY_EVT);
  assert(voltage.state == 20 && current.state == 5);
  // A daily record can cross characteristic boundaries midway through a field.
  uint8_t history[40] = {8, 3, 0x19, 0x10, 0x6E, 0x58, 34};
  history[7 + 24] = 0x34;
  history[7 + 25] = 1;
  history[7 + 32] = 42;
  p.notify = {77, 0, history, 32};
  event(ESP_GATTC_NOTIFY_EVT);
  assert(row.state.empty() && std::isnan(peak.state));
  p.notify = {66, 0, history + 32, 8};
  event(ESP_GATTC_NOTIFY_EVT);
  assert(peak.state == 308 && row.state.find("42.00,") == 0);
  uint8_t large[105]{};
  p.notify = {55, 0, large, 105};
  event(ESP_GATTC_NOTIFY_EVT);
  event(ESP_GATTC_DISCONNECT_EVT);
  solar.set_log_packets(false);
  assert(!solar.capturing());
  assert(row.state.empty() && std::isnan(peak.state));
  assert(std::isnan(current.state) && std::isnan(power.state) && std::isnan(voltage.state));
  begin();
  // Device mode is separate from charging state. Preserve both high and low mask bits.
  uint8_t diagnostics[] = {
      8, 3,    0x19, 0x02, 0x00, 0x41, 1,    8,    3,    0x19, 0x02, 0x02, 0x44, 2,
      0, 0,    0,    8,    3,    0x19, 0x01, 0x50, 0x44, 0x21, 0x01, 0,    0x80, 8,
      3, 0x19, 0xEC, 0x89, 0x41, 42,   8,    3,    0x19, 0xEC, 0x8A, 0x42, 0x23, 0x01,
  };
  p.notify = {77, 0, diagnostics, 22};
  event(ESP_GATTC_NOTIFY_EVT);
  assert(mode.state == 1 && remote.state == "0x00000002" && capabilities.state.empty());
  p.notify = {66, 0, diagnostics + 22, sizeof(diagnostics) - 22};
  event(ESP_GATTC_NOTIFY_EVT);
  assert(capabilities.state == "0x80000121" && load_trend.state == 42 && pv_trend.state == 291);
  // Nighttime: power may arrive before the first voltage reading.
  uint8_t dark[] = {8, 3, 0x19, 0xED, 0xBC, 0x44, 0, 0, 0, 0};
  uint8_t zero_voltage[] = {8, 3, 0x19, 0xED, 0xBB, 0x42, 0, 0};
  clock_ms += 31000;
  p.notify = {66, 0, dark, 10};
  event(ESP_GATTC_NOTIFY_EVT);
  advance();
  assert(current.state == 0 && std::isnan(voltage.state));
  p.notify = {66, 0, zero_voltage, 8};
  event(ESP_GATTC_NOTIFY_EVT);
  assert(current.state == 0 && voltage.state == 0);
  p.notify = {66, 0, packet, 10};
  event(ESP_GATTC_NOTIFY_EVT);
  assert(std::isnan(current.state));
  p.notify = {66, 0, dark, 10};
  event(ESP_GATTC_NOTIFY_EVT);
  assert(current.state == 0);
  clock_ms += 30001;
  advance();
  assert(std::isnan(current.state) && solar.enabled);
  assert(capabilities.state.empty() && remote.state.empty());
  assert(std::isnan(mode.state) && std::isnan(load_trend.state) && std::isnan(pv_trend.state));
  for (int i = 0; i < 610; i++) advance();
  assert(!solar.enabled);
  clock_ms = UINT32_MAX - 2000;
  solar.set_log_packets(true);
  clock_ms += 119999;
  assert(solar.capturing());
  clock_ms++;
  solar.tick();
  assert(!solar.capturing());
  solar.enabled = true;
  event(ESP_GATTC_SEARCH_CMPL_EVT);
  auth.ble_security.auth_cmpl.success = false;
  solar.gap_event_handler(ESP_GAP_BLE_AUTH_CMPL_EVT, &auth);
  assert(!solar.enabled);
  // Incomplete service discovery, failed subscription and a stalled write.
  solar.enabled = true;
  solar.ch[2].properties = 0;
  event(ESP_GATTC_SEARCH_CMPL_EVT);
  assert(!solar.enabled);
  solar.ch[2].properties = 5;
  solar.enabled = true;
  auth.ble_security.auth_cmpl.success = true;
  event(ESP_GATTC_SEARCH_CMPL_EVT);
  solar.gap_event_handler(ESP_GAP_BLE_AUTH_CMPL_EVT, &auth);
  p.write.handle = 56;
  p.write.status = 1;
  event(ESP_GATTC_WRITE_DESCR_EVT);
  assert(!solar.enabled);
  p.write.status = 0;
  solar.enabled = true;
  begin();
  solar.tick();
  assert(pending_handle != 0);
  clock_ms += 15001;
  solar.tick();
  assert(!solar.enabled);
  puts(
      "PASS: mock discovery, pairing, notification setup, GATT queue, split telemetry, reset, reconnect, "
      "timeout, auth failure");
}
