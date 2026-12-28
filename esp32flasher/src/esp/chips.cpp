#include "esp/chips.h"

#include <cctype>

namespace esp32flasher::esp {

namespace {
const Chip kChips[] = {
    {ESP8266_CHIP, "ESP8266", -1, 0x0},      {ESP32_CHIP, "ESP32", 0, 0x1000},
    {ESP32S2_CHIP, "ESP32-S2", 2, 0x1000},   {ESP32C3_CHIP, "ESP32-C3", 5, 0x0},
    {ESP32S3_CHIP, "ESP32-S3", 9, 0x0},      {ESP32C2_CHIP, "ESP32-C2", 12, 0x0},
    {ESP32C5_CHIP, "ESP32-C5", 23, 0x2000},  {ESP32H2_CHIP, "ESP32-H2", 16, 0x0},
    {ESP32C6_CHIP, "ESP32-C6", 13, 0x0},     {ESP32P4_CHIP, "ESP32-P4", 18, 0x2000},
    {ESP32C61_CHIP, "ESP32-C61", 20, 0x0},   {ESP32S31_CHIP, "ESP32-S31", 32, 0x2000},
    {ESP32H21_CHIP, "ESP32-H21", 25, 0x0},   {ESP32H4_CHIP, "ESP32-H4", 28, 0x2000},
};
const Chip kUnknown;
}  // namespace

const Chip& chip(target_chip_t id) {
  for (const auto& c : kChips)
    if (c.id == id) return c;
  return kUnknown;
}

const Chip* chip_by_image_id(int image_id) {
  for (const auto& c : kChips)
    if (c.image_id >= 0 && c.image_id == image_id) return &c;
  return nullptr;
}

const Chip* chip_by_tool_name(std::string name) {
  const auto plain = [](const std::string& s) {
    std::string o;
    for (char c : s)
      if (c != '-') o += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return o;
  };
  name = plain(name);
  for (const auto& c : kChips)
    if (plain(c.name) == name) return &c;
  return nullptr;
}

}  // namespace esp32flasher::esp
