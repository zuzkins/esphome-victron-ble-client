#pragma once

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace esphome::victron_mppt_ble {

// Values use a big-endian register ID and a little-endian payload.
// 306b0004 can carry a fragment whose tail arrives on 306b0003.
class Decoder {
 public:
  void reset() { used_ = 0; }

  // Both RX characteristics feed the same stream. Never join stale fragments.
  template <typename Callback>
  void receive(unsigned channel, uint32_t now, const uint8_t *data, size_t length, Callback emit) {
    if (channel != 3 && channel != 4) return;
    if (now - last_rx_ > 1500) reset();
    last_rx_ = now;
    feed(data, length, emit);
  }

  template <typename Callback>
  void feed(const uint8_t *data, size_t length, Callback emit) {
    for (size_t i = 0; i < length; ++i) {
      bytes_[used_++] = data[i];
      while (used_) {
        if (!valid_prefix_()) {
          discard_();
          continue;
        }
        if (used_ < 6) break;
        const uint16_t reg = (uint16_t(bytes_[3]) << 8) | bytes_[4];
        size_t header = 6;
        size_t width = bytes_[5] & 15;
        if (bytes_[0] == 0x09) {
          header = 5;
          width = 1;
        } else if (bytes_[5] == 0x58) {
          if (used_ < 7) break;
          header = 7;
          // The 0x58 count includes the length octet itself.
          width = bytes_[6] ? bytes_[6] - 1 : 0;
        } else if ((bytes_[5] & 0xF0) != 0x40 || (width != 1 && width != 2 && width != 4)) {
          discard_();
          continue;
        }
        if (!width || header + width > sizeof(bytes_)) {
          discard_();
          continue;
        }
        if (used_ < header + width) break;
        emit(reg, bytes_ + header, width);
        const size_t remaining = used_ - header - width;
        std::memmove(bytes_, bytes_ + header + width, remaining);
        used_ = remaining;
      }
    }
  }

 private:
  bool valid_prefix_() const {
    return (bytes_[0] == 8 || bytes_[0] == 9) && (used_ < 2 || bytes_[1] == 0 || bytes_[1] == 3) &&
           (used_ < 3 || bytes_[2] == 0x19);
  }
  void discard_() {
    --used_;
    std::memmove(bytes_, bytes_ + 1, used_);
  }
  uint8_t bytes_[64]{};
  size_t used_{0};
  uint32_t last_rx_{0};
};

inline uint32_t little_endian(const uint8_t *data, size_t size) {
  uint32_t value = 0;
  for (size_t i = 0; i < size; ++i) value |= uint32_t(data[i]) << (8 * i);
  return value;
}

inline float measurement(uint16_t reg, const uint8_t *data, size_t size) {
  if (size != 1 && size != 2 && size != 4) return NAN;
  const uint32_t raw = little_endian(data, size);
  switch (reg) {
    case 0xED8D:
      return size == 2 && raw != 0x7FFF ? int16_t(raw) * 0.01f : NAN;
    case 0xED8C:
      return size == 4 && raw != 0x7FFFFFFF ? float(int32_t(raw)) * 0.001f : NAN;
    case 0xED8F:
      return size == 2 && raw != 0x7FFF ? int16_t(raw) * 0.1f : NAN;
    case 0xEDBB:
    case 0xEDA9:
    case 0xEDF6:
    case 0xEDF7:
      return size == 2 && raw != 0xFFFF ? raw * 0.01f : NAN;
    case 0xEDAD:
    case 0xEDF0:
      return size == 2 && raw != 0xFFFF ? raw * 0.1f : NAN;
    case 0xEDBC:
    case 0xEDDC:
    case 0xEDDD:
      return size == 4 && raw != 0xFFFFFFFF ? raw * 0.01f : NAN;
    case 0x0207:
      return size == 4 ? float(raw) : NAN;
    // The trend scales are unknown. Preserve the full unsigned values.
    case 0xEC89:
      return size == 1 ? float(raw) : NAN;
    case 0xEC8A:
      return size == 2 ? float(raw) : NAN;
    case 0x0200:
    case 0x0201:
    case 0xEDB3:
    case 0xEDA8:
    case 0xEDDA:
      return size == 1 && raw != 0xFF ? float(raw) : NAN;
    default:
      return NAN;
  }
}

inline bool mask_text(char (&text)[11], uint16_t reg, const uint8_t *data, size_t size) {
  if ((reg != 0x0150 && reg != 0x0202) || size != 4) return false;
  return std::snprintf(text, sizeof(text), "0x%08X", unsigned(little_endian(data, size))) == 10;
}

// The sequence field may be one or two bytes wide.
inline bool valid_day(const uint8_t *data, size_t size) { return (size == 33 || size == 34) && data[0] == 0; }

inline float day_field(const uint8_t *data, size_t size, uint8_t offset) {
  if (!valid_day(data, size) || offset > 32) return NAN;
  if (offset == 32 && size == 33) return data[32];
  if (offset >= 14 && offset <= 17) return data[offset];
  if (offset == 1 || offset == 5 || offset == 24) {
    const uint32_t value = little_endian(data + offset, 4);
    return value == 0xFFFFFFFF ? NAN : value * (offset == 24 ? 1.0f : 0.01f);
  }
  const uint32_t value = little_endian(data + offset, 2);
  if (value == 0xFFFF) return NAN;
  switch (offset) {
    case 9:
    case 11:
    case 30:
      return value * 0.01f;
    case 28:
      return value * 0.1f;
    case 18:
    case 20:
    case 22:
    case 32:
      return float(value);
    default:
      return NAN;
  }
}

// CSV order is documented in README.md. Empty fields denote unavailable values.
inline bool day_csv(char (&row)[192], const uint8_t *data, size_t size) {
  if (!valid_day(data, size)) return false;
  constexpr uint8_t offsets[] = {32, 1, 5, 9, 11, 24, 28, 30, 18, 20, 22, 14, 15, 16, 17};
  size_t used = 0;
  for (uint8_t offset : offsets) {
    if (used) row[used++] = ',';
    const float value = day_field(data, size, offset);
    if (std::isfinite(value)) {
      const int count = std::snprintf(row + used, sizeof(row) - used, "%.2f", double(value));
      if (count < 0 || size_t(count) + 1 >= sizeof(row) - used) return false;
      used += count;
    }
  }
  row[used] = 0;
  return true;
}

inline float pv_current(float power, float voltage) {
  if (power == 0.0f) return 0.0f;
  return voltage > 0.0f ? power / voltage : NAN;
}

struct Packet {
  uint8_t channel;
  uint8_t length;
  uint8_t data[12];
};

// Start a read-only session.
constexpr Packet START[] = {
    {0, 3, {0xFA, 0x80, 0xFF}},
    {0, 2, {0xF9, 0x80}},
    {1, 1, {0x01}},
    {1, 2, {0x03, 0x00}},
    {1, 12, {0x06, 0x00, 0x82, 0x18, 0x93, 0x42, 0x10, 0x27, 0x03, 0x01, 0x03, 0x03}},
};
constexpr Packet PING{0, 2, {0xF9, 0x41}};
constexpr Packet REFRESH{1, 8, {0x06, 0x00, 0x82, 0x18, 0x93, 0x42, 0x10, 0x27}};

inline Packet request(uint16_t reg) {
  return {1, 6, {0x05, 0x03, 0x81, 0x19, uint8_t(reg >> 8), uint8_t(reg)}};
}

}  // namespace esphome::victron_mppt_ble
