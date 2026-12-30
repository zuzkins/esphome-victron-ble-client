// Decode .vmp files on a host. No Bluetooth access or hardware writes.
#include "../components/victron_mppt_ble/protocol.h"
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

using namespace esphome::victron_mppt_ble;

static int nibble(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  return -1;
}

static bool replay(std::istream &input) {
  Decoder decoder;
  std::string line;
  unsigned frames = 0;
  while (std::getline(input, line)) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    if (line == "RESET") {
      decoder.reset();
      continue;
    }
    std::istringstream fields(line);
    uint32_t ms;
    unsigned channel;
    std::string direction, hex, extra;
    if (!(fields >> ms >> direction >> channel >> hex) || fields >> extra || ms > 120000 ||
        (direction != "TX" && direction != "RX") || channel < 2 || channel > 4 || hex.size() % 2 ||
        hex.size() > 1024)
      return false;
    uint8_t bytes[512];
    for (size_t i = 0; i < hex.size(); i += 2) {
      int high = nibble(hex[i]), low = nibble(hex[i + 1]);
      if (high < 0 || low < 0) return false;
      bytes[i / 2] = uint8_t(high * 16 + low);
    }
    if (direction == "TX") continue;
    decoder.receive(channel, ms, bytes, hex.size() / 2, [&](uint16_t reg, const uint8_t *data, size_t n) {
      ++frames;
      std::printf("%u ms  0x%04X  ", unsigned(ms), unsigned(reg));
      if (reg >= 0x1050 && reg <= 0x106E) {
        char row[192];
        if (day_csv(row, data, n)) {
          std::printf("D-%02u  %s\n", unsigned(reg - 0x1050), row);
          return;
        }
      }
      char mask[11];
      if (mask_text(mask, reg, data, n)) {
        std::puts(mask);
        return;
      }
      float value = measurement(reg, data, n);
      if (std::isfinite(value))
        std::printf("%.*f\n", reg == 0xED8C ? 3 : 2, double(value));
      else
        std::printf("unknown or unavailable (%zu bytes)\n", n);
    });
  }
  std::fprintf(stderr, "%u decoded records\n", frames);
  return !input.bad();
}

int main(int argc, char **argv) {
  if (argc > 2) {
    std::cerr << "Usage: replay [file.vmp]\n";
    return 2;
  }
  std::ifstream file;
  if (argc == 2) {
    file.open(argv[1]);
    if (!file) {
      std::cerr << "Cannot open capture\n";
      return 1;
    }
  }
  if (!replay(argc == 2 ? static_cast<std::istream &>(file) : std::cin)) {
    std::cerr << "Invalid or unreadable capture\n";
    return 1;
  }
  return 0;
}
