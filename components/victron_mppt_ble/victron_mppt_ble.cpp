#include "victron_mppt_ble.h"
#include "esphome/core/log.h"
#include <algorithm>
#include <iterator>

namespace esphome::victron_mppt_ble {
static const char *const TAG = "victron_mppt_ble";
using esp32_ble_tracker::ESPBTUUID;

static ESPBTUUID uuid(unsigned index) {
  char value[] = "306b0001-b081-4037-83dc-e59fcc3cdfd0";
  value[7] = '1' + index;
  return ESPBTUUID::from_raw(value);
}

static void invalidate(sensor::Sensor *target) {
  if (target && target->has_state() && !std::isnan(target->state)) target->publish_state(NAN);
}

static void invalidate(text_sensor::TextSensor *target) {
  if (!target->state.empty()) target->publish_state("");
}

static bool archived(uint16_t reg) { return reg >= 0x1052 && reg <= 0x106E; }

static uint32_t expire_after(uint16_t reg) { return archived(reg) ? 1800000 : 60000; }

void VictronMPPT::add_row(uint16_t reg, text_sensor::TextSensor *target) {
  rows_.push_back({reg, target, 0});
  add_register_(reg);
}

void VictronMPPT::add_register_(uint16_t reg) {
  if (std::find(registers_.begin(), registers_.end(), reg) == registers_.end()) registers_.push_back(reg);
}

void VictronMPPT::add_sensor(uint16_t reg, uint8_t offset, sensor::Sensor *target) {
  bindings_.push_back({reg, offset, target, 0});
  add_register_(reg);
}

void VictronMPPT::setup() {
  for (auto *pair : {&pv_, &battery_, &load_}) {
    if (pair->target) {
      add_register_(pair->voltage_reg);
      add_register_(pair->other_reg);
    }
  }
  // Request both current registers even when only battery power is exposed.
  if (std::find(registers_.begin(), registers_.end(), battery_.other_reg) != registers_.end())
    add_register_(0xED8C);
  set_interval(100, [this]() { tick_(); });
}

void VictronMPPT::dump_config() {
  ESP_LOGCONFIG(TAG, "SmartSolar GATT (experimental), %u registers", unsigned(registers_.size()));
}

void VictronMPPT::reset_() {
  if (phase_ == Phase::ACTIVE && capturing()) ESP_LOGI(TAG, "VMP1 RESET");
  phase_ = Phase::IDLE;
  pending_ = 0;
  decoder_.reset();
  fine_current_ = {};
  coarse_current_ = {};
  battery_voltage_updated_ = false;
  for (auto &item : bindings_) invalidate(item.target);
  for (auto &row : rows_) invalidate(row.target);
  for (auto *pair : {&pv_, &battery_, &load_}) {
    pair->voltage = pair->other = NAN;
    invalidate(pair->target);
  }
}

void VictronMPPT::fail_(const char *reason) {
  ESP_LOGW(TAG, "%s. Disabling MPPT client until switched on again", reason);
  reset_();
  parent()->set_enabled(false);
}

void VictronMPPT::discover_() {
  for (unsigned i = 0; i < 3; ++i) {
    auto *chr = parent()->get_characteristic(uuid(0), uuid(i + 1));
    if (!chr || !(chr->properties & (ESP_GATT_CHAR_PROP_BIT_NOTIFY | ESP_GATT_CHAR_PROP_BIT_INDICATE)))
      return fail_("Missing Victron notification characteristic");
    auto *descriptor = chr->get_descriptor(0x2902);
    if (!descriptor) return fail_("Missing notification descriptor");
    handles_[i] = chr->handle;
    descriptors_[i] = descriptor->handle;
    if (i < 2) {
      if (chr->properties & ESP_GATT_CHAR_PROP_BIT_WRITE)
        write_types_[i] = ESP_GATT_WRITE_TYPE_RSP;
      else if (chr->properties & ESP_GATT_CHAR_PROP_BIT_WRITE_NR)
        write_types_[i] = ESP_GATT_WRITE_TYPE_NO_RSP;
      else
        return fail_("Missing Victron request channel");
    }
  }
  subscribing_ = 0;
  if (parent()->is_paired()) return subscribe_();
  phase_ = Phase::AUTH;
  waiting_since_ = millis();
  if (parent()->pair() != ESP_OK) fail_("Cannot start BLE pairing");
}

void VictronMPPT::subscribe_() {
  waiting_since_ = millis();
  if (subscribing_ < 3) {
    phase_ = Phase::SUBSCRIBE;
    // ESPHome writes the CCCD. Wait for its completion before starting the next one.
    if (parent()->register_for_notify(handles_[subscribing_]) != ESP_OK) fail_("Cannot subscribe");
    return;
  }
  node_state = esp32_ble_tracker::ClientState::ESTABLISHED;
  phase_ = Phase::ACTIVE;
  startup_ = next_ = 0;
  ping_due_ = false;
  last_poll_ = last_refresh_ = last_data_ = waiting_since_;
  last_archive_ = waiting_since_;
  read_archive_ = true;
  ESP_LOGI(TAG, "All three GATT channels ready");
}

void VictronMPPT::gap_event_handler(esp_gap_ble_cb_event_t event, esp_ble_gap_cb_param_t *p) {
  if (event != ESP_GAP_BLE_AUTH_CMPL_EVT || !parent()->check_addr(p->ble_security.auth_cmpl.bd_addr)) return;
  if (!p->ble_security.auth_cmpl.success) return fail_("Pairing failed, check the device PIN");
  if (phase_ == Phase::AUTH) subscribe_();
}

void VictronMPPT::gattc_event_handler(esp_gattc_cb_event_t event, esp_gatt_if_t,
                                      esp_ble_gattc_cb_param_t *p) {
  switch (event) {
    case ESP_GATTC_SEARCH_CMPL_EVT:
      if (p->search_cmpl.status != ESP_GATT_OK) return fail_("Service discovery failed");
      discover_();
      break;
    case ESP_GATTC_REG_FOR_NOTIFY_EVT:
      if (phase_ == Phase::SUBSCRIBE && p->reg_for_notify.handle == handles_[subscribing_] &&
          p->reg_for_notify.status != ESP_GATT_OK)
        fail_("Notification registration failed");
      break;
    case ESP_GATTC_WRITE_DESCR_EVT:
      if (phase_ == Phase::SUBSCRIBE && p->write.handle == descriptors_[subscribing_]) {
        if (p->write.status != ESP_GATT_OK) return fail_("CCCD write failed");
        ++subscribing_;
        subscribe_();
      }
      break;
    case ESP_GATTC_WRITE_CHAR_EVT:
      if (pending_ && p->write.handle == pending_) {
        pending_ = 0;
        if (p->write.status != ESP_GATT_OK) fail_("GATT request failed");
      }
      break;
    case ESP_GATTC_NOTIFY_EVT:
      if (phase_ != Phase::ACTIVE) break;
      for (unsigned i = 0; i < 3; ++i) {
        if (p->notify.handle != handles_[i]) continue;
        trace_("RX", i, p->notify.value, p->notify.value_len);
        decoder_.receive(i + 2, millis(), p->notify.value, p->notify.value_len,
                         [this](uint16_t reg, const uint8_t *data, size_t n) { received_(reg, data, n); });
        break;
      }
      break;
    case ESP_GATTC_DISCONNECT_EVT:
    case ESP_GATTC_CLOSE_EVT:
      reset_();
      break;
    default:
      break;
  }
}

bool VictronMPPT::capturing() const { return log_packets_ && millis() - capture_started_ < 120000; }

void VictronMPPT::set_log_packets(bool enabled) {
  log_packets_ = enabled;
  if (enabled) {
    capture_started_ = millis();
    packet_number_ = 0;
    ESP_LOGI(TAG, "VMP1 BEGIN");
  } else {
    ESP_LOGI(TAG, "VMP1 END");
  }
}

void VictronMPPT::trace_(const char *direction, unsigned channel, const uint8_t *data, size_t size) {
  if (!capturing()) return;
  constexpr char HEX[] = "0123456789ABCDEF";
  const unsigned stamp = millis() - capture_started_;
  const unsigned number = ++packet_number_;
  for (size_t offset = 0; offset < size; offset += 48) {
    char text[97];
    const size_t count = std::min<size_t>(48, size - offset);
    for (size_t i = 0; i < count; ++i) {
      text[2 * i] = HEX[data[offset + i] >> 4];
      text[2 * i + 1] = HEX[data[offset + i] & 15];
    }
    text[2 * count] = 0;
    ESP_LOGI(TAG, "VMP1 %u %u %s %u %u/%u %s", number, stamp, direction, channel + 2, unsigned(offset),
             unsigned(size), text);
  }
}

void VictronMPPT::send_(Packet packet) {
  trace_("TX", packet.channel, packet.data, packet.length);
  pending_ = handles_[packet.channel];
  waiting_since_ = millis();
  if (esp_ble_gattc_write_char(parent()->get_gattc_if(), parent()->get_conn_id(), pending_, packet.length,
                               packet.data, write_types_[packet.channel], ESP_GATT_AUTH_REQ_NONE) != ESP_OK)
    fail_("Cannot queue GATT request");
}

bool VictronMPPT::inputs_fresh_(const Derived &pair, uint32_t now) const {
  if (now - pair.other_at > 30000 || !std::isfinite(pair.other)) return false;
  if (&pair == &pv_ && pair.other == 0.0f) return true;
  return now - pair.voltage_at <= 30000 && std::isfinite(pair.voltage);
}

void VictronMPPT::publish_derived_(Derived &pair, uint32_t now) {
  if (!inputs_fresh_(pair, now)) return invalidate(pair.target);
  const float result = &pair == &pv_ ? pv_current(pair.other, pair.voltage) : pair.voltage * pair.other;
  pair.target->publish_state(result);
}

void VictronMPPT::update_battery_(uint32_t now) {
  // ED8F often precedes ED8C in the same notification. Select once per tick.
  for (auto *sample : {&fine_current_, &coarse_current_}) {
    if (std::isfinite(sample->amps) && now - sample->at > 30000) {
      sample->amps = NAN;
      sample->updated = true;
    }
  }
  const bool fine = std::isfinite(fine_current_.amps);
  const bool changed = fine_current_.updated || (!fine && coarse_current_.updated);
  fine_current_.updated = coarse_current_.updated = false;
  if (changed) {
    const auto &selected = fine ? fine_current_ : coarse_current_;
    battery_.other = selected.amps;
    battery_.other_at = selected.at;
    for (auto &item : bindings_) {
      if (item.reg != battery_.other_reg) continue;
      item.updated = selected.at;
      if (std::isfinite(selected.amps))
        item.target->publish_state(selected.amps);
      else
        invalidate(item.target);
    }
  }
  if (battery_.target && (changed || battery_voltage_updated_)) publish_derived_(battery_, now);
  battery_voltage_updated_ = false;
}

void VictronMPPT::tick_() {
  const uint32_t now = millis();
  if (log_packets_ && !capturing()) set_log_packets(false);
  if (phase_ == Phase::IDLE || !parent()->connected()) return;
  if (phase_ == Phase::ACTIVE) update_battery_(now);
  if (phase_ != Phase::ACTIVE || pending_) {
    if (now - waiting_since_ > 15000) fail_("BLE operation timed out");
    return;
  }
  if (now - last_data_ > 60000) return fail_("No supported records received in 60 seconds");
  for (auto &item : bindings_) {
    if (now - item.updated > expire_after(item.reg)) invalidate(item.target);
  }
  for (auto &row : rows_) {
    if (now - row.updated > expire_after(row.reg)) invalidate(row.target);
  }
  for (auto *pair : {&pv_, &battery_, &load_}) {
    if (!inputs_fresh_(*pair, now)) invalidate(pair->target);
  }
  if (startup_ < std::size(START)) return send_(START[startup_++]);
  if (ping_due_) {
    ping_due_ = false;
    return send_(PING);
  }
  if (now - last_refresh_ >= 3000) {
    last_refresh_ = now;
    ping_due_ = true;
    return send_(REFRESH);
  }
  if (next_ == registers_.size() && now - last_poll_ >= 20000) {
    next_ = 0;
    last_poll_ = now;
    // A configuration exposing only older days still needs a regular response.
    read_archive_ =
        now - last_archive_ >= 900000 || std::all_of(registers_.begin(), registers_.end(), archived);
    if (read_archive_) last_archive_ = now;
  }
  while (next_ < registers_.size() && !read_archive_ && archived(registers_[next_])) ++next_;
  if (next_ < registers_.size()) send_(request(registers_[next_++]));
}

void VictronMPPT::received_(uint16_t reg, const uint8_t *data, size_t size) {
  const uint32_t now = millis();
  const bool daily = reg >= 0x1050 && reg <= 0x106E;
  // Unrequested notifications must not keep an otherwise stale session alive.
  if (std::find(registers_.begin(), registers_.end(), reg) == registers_.end()) return;
  char mask[11];
  const bool is_mask = mask_text(mask, reg, data, size);
  const float value = measurement(reg, data, size);
  if (reg == 0xED8C || reg == battery_.other_reg) {
    if (size != (reg == 0xED8C ? 4u : 2u)) return;
    auto &sample = reg == 0xED8C ? fine_current_ : coarse_current_;
    sample = {value, now, true};
    if (std::isfinite(value)) last_data_ = now;
    return;
  }
  if (daily ? !valid_day(data, size) : !is_mask && !std::isfinite(value)) return;
  last_data_ = now;
  if (daily || is_mask) {
    for (auto &row : rows_) {
      if (row.reg != reg) continue;
      char csv[192];
      if (daily && !day_csv(csv, data, size)) continue;
      const char *text = daily ? csv : mask;
      row.updated = now;
      if (row.target->state != text) row.target->publish_state(text);
    }
    if (is_mask) return;
  }
  for (auto &item : bindings_) {
    if (item.reg == reg) {
      item.updated = now;
      item.target->publish_state(daily ? day_field(data, size, item.offset) : value);
    }
  }
  for (auto *pair : {&pv_, &battery_, &load_}) {
    if (!pair->target) continue;
    if (pair->voltage_reg == reg) {
      pair->voltage = value;
      pair->voltage_at = now;
    } else if (pair->other_reg == reg) {
      pair->other = value;
      pair->other_at = now;
    } else {
      continue;
    }
    if (pair == &battery_)
      battery_voltage_updated_ = true;
    else
      publish_derived_(*pair, now);
  }
}

}  // namespace esphome::victron_mppt_ble
