#include "../components/victron_mppt_ble/protocol.h"
#include <cassert>
#include <cstdio>

using namespace esphome::victron_mppt_ble;

static void near(float actual, float expected) { assert(std::fabs(actual - expected) < 0.001f); }

static void live() {
  // Mixed replies, garbage, a malformed length, signed current and a boolean.
  const uint8_t bytes[] = {
      0xFF, 0x08, 0x08, 3,    0x19, 0x10, 0x50, 0x58, 0xFF, 8,    3,    0x19, 0xED, 0x8F,
      0x42, 0xF8, 0xFF, 8,    3,    0x19, 0xED, 0x8D, 0x42, 0x2F, 0x05, 8,    0,    0x19,
      0xED, 0xBB, 0x42, 0xD0, 0x07, 8,    3,    0x19, 0xED, 0xBC, 0x44, 0x10, 0x27, 0,
      0,    9,    3,    0x19, 0xED, 0xA8, 1,    8,    3,    0x19, 2,    1,    0x41, 5,
  };
  for (size_t split = 0; split <= sizeof(bytes); ++split) {
    Decoder decoder;
    int count = 0;
    auto read = [&](uint16_t reg, const uint8_t *data, size_t size) {
      const float value = measurement(reg, data, size);
      switch (count++) {
        case 0:
          near(value, -0.8f);
          break;
        case 1:
          near(value, 13.27f);
          break;
        case 2:
          near(value, 20.0f);
          break;
        case 3:
          near(value, 100.0f);
          break;
        case 4:
          near(value, 1.0f);
          break;
        case 5:
          near(value, 5.0f);
          break;
        default:
          assert(false);
      }
    };
    decoder.feed(bytes, split, read);
    decoder.feed(bytes + split, sizeof(bytes) - split, read);
    assert(count == 6);
  }
  near(pv_current(100, 20), 5);
  near(pv_current(0, 0), 0);
  near(pv_current(0, 20), 0);
  near(pv_current(0, NAN), 0);
  assert(std::isnan(pv_current(NAN, 0)));
  assert(std::isnan(pv_current(10, NAN)));
  assert(std::isnan(pv_current(10, 0)));
  const uint8_t missing[] = {0xFF, 0xFF, 0xFF, 0xFF};
  near(measurement(0xED8C, missing, 4), -0.001f);
  const uint8_t high_res[] = {0xD2, 0x04, 0, 0};
  near(measurement(0xED8C, high_res, 4), 1.234f);
  const uint8_t unavailable[] = {0xFF, 0xFF, 0xFF, 0x7F};
  assert(std::isnan(measurement(0xED8C, unavailable, 4)));
  assert(std::isnan(measurement(0xED8C, high_res, 2)));
  assert(std::isnan(measurement(0xEDBC, missing, 4)));
  assert(std::isnan(measurement(0xEDBC, missing, 2)));
  assert(std::isnan(measurement(0x1234, missing, 2)));
}

static void diagnostics() {
  const uint8_t mask_bytes[] = {0x21, 0x01, 0, 0};
  char text[11];
  assert(mask_text(text, 0x0150, mask_bytes, 4));
  assert(std::strcmp(text, "0x00000121") == 0);
  assert(!mask_text(text, 0x0202, mask_bytes, 2));
  assert(!mask_text(text, 0xEC5A, mask_bytes, 4));
  const uint8_t zero[] = {0, 0};
  near(measurement(0xEC89, zero, 1), 0);
  near(measurement(0xEC8A, zero, 2), 0);
  near(measurement(0x0200, zero, 1), 0);
  assert(std::isnan(measurement(0xEC89, zero, 2)));
  assert(std::isnan(measurement(0xEC8A, zero, 1)));
  assert(std::isnan(measurement(0x0200, zero, 2)));
}

static void daily() {
  // Synthetic day with distinct numbers to catch misaligned fields.
  uint8_t sample[40] = {8, 3, 0x19, 0x10, 0x6E, 0x58, 34};
  auto put = [&](size_t offset, uint32_t value, size_t width = 2) {
    for (size_t i = 0; i < width; ++i) sample[7 + offset + i] = uint8_t(value >> (8 * i));
  };
  put(1, 123, 4);
  put(5, 67, 4);
  put(9, 2880);
  put(11, 2460);
  put(14, 0x04030201, 4);
  put(18, 245);
  put(20, 33);
  put(22, 107);
  put(24, 321, 4);
  put(28, 122);
  put(30, 5432);
  put(32, 99, 1);
  static_assert(sizeof(sample) == 40);
  int count = 0;
  auto read = [&](uint16_t reg, const uint8_t *data, size_t n) {
    ++count;
    assert(reg == 0x106E && n == 33);
    near(day_field(data, n, 9), 28.80f);
    near(day_field(data, n, 30), 54.32f);
    char row[192];
    assert(day_csv(row, data, n));
    assert(
        std::strcmp(
            row, "99.00,1.23,0.67,28.80,24.60,321.00,12.20,54.32,245.00,33.00,107.00,1.00,2.00,3.00,4.00") ==
        0);
    assert(std::isnan(day_field(data, n - 1, 30)));
  };
  Decoder decoder;
  decoder.feed(sample, 20, read);
  decoder.feed(sample + 20, 19, read);
  assert(count == 0);
  decoder.feed(sample + 39, 1, read);
  assert(count == 1);
  decoder.feed(sample, 20, read);
  decoder.reset();
  decoder.feed(sample + 20, 20, read);
  assert(count == 1);
  for (uint8_t b : sample) decoder.feed(&b, 1, read);
  assert(count == 2);
  decoder.feed(sample, 20, read);
  decoder.feed(sample + 20, 20, read);
  assert(count == 3);
  uint8_t payload[34]{};
  std::memcpy(payload, sample + 7, 33);
  payload[33] = 1;
  near(day_field(payload, 34, 32), 355);
  payload[26] = 1;
  near(day_field(payload, 34, 24), 65857);
  std::memset(payload + 5, 0xFF, 4);
  char row[192];
  assert(day_csv(row, payload, 34));
  assert(std::strstr(row, "1.23,,28.80"));
  payload[0] = 1;
  assert(!day_csv(row, payload, 34));
  assert(std::isnan(day_field(payload, 34, 24)));
}

static void stream_boundaries() {
  const uint8_t bytes[] = {8, 3, 0x19, 0xED, 0xBB, 0x42, 0x10, 0x0E};
  Decoder decoder;
  int count = 0;
  auto read = [&](uint16_t reg, const uint8_t *data, size_t n) {
    ++count;
    near(measurement(reg, data, n), 36.0f);
  };
  decoder.receive(2, 1, bytes, 8, read);
  decoder.receive(4, 100, bytes, 5, read);
  decoder.receive(3, 1601, bytes + 5, 3, read);
  assert(count == 0);
  decoder.receive(4, UINT32_MAX - 100, bytes, 5, read);
  decoder.receive(3, 10, bytes + 5, 3, read);
  assert(count == 1);
}

int main() {
  live();
  diagnostics();
  daily();
  stream_boundaries();
  const Packet packet = request(0xEDBB);
  const uint8_t expected[] = {5, 3, 0x81, 0x19, 0xED, 0xBB};
  assert(packet.channel == 1 && packet.length == sizeof(expected));
  assert(std::memcmp(packet.data, expected, sizeof(expected)) == 0);
  std::puts("PASS: live telemetry, fragmentation, malformed frames, history, requests");
}
