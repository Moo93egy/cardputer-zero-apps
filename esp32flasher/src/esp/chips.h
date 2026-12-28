#pragma once

#include <cstdint>
#include <string>

#include "esp_loader.h"

namespace esp32flasher::esp {

struct Chip {
  target_chip_t id = ESP_UNKNOWN_CHIP;
  const char* name = "unknown chip";
  int image_id = -1;           // chip number in firmware images (-1: none, ESP8266)
  uint32_t boot_offset = 0;    // where the bootloader lives in flash
};

const Chip& chip(target_chip_t id);
const Chip* chip_by_image_id(int image_id);
const Chip* chip_by_tool_name(std::string name);  // "esp32s3", "ESP32-S3"

}  // namespace esp32flasher::esp
