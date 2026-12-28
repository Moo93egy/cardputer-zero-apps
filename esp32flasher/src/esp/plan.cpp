#include "esp/plan.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <nlohmann/json.hpp>
#include <zlib.h>

#include "core/files.h"

namespace fs = std::filesystem;

namespace esp32flasher::esp {

namespace {

constexpr size_t kMaxFile = 64u << 20;

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::string load(Part& part, const std::string& path) {
  std::string text;
  std::error_code ec;
  const auto size = fs::file_size(path, ec);
  part.path = path;
  part.name = fs::path(path).filename().string();
  if (ec) return "Can't open " + part.name;
  if (size > kMaxFile) return part.name + " is too large for an ESP32's flash";
  if (!read_file(path, text, kMaxFile)) return "Can't read " + part.name;
  part.data = std::make_shared<const Bytes>(text.begin(), text.end());
  part.image = analyze(*part.data);
  return part.data->empty() ? part.name + " is empty" : "";
}

uint32_t usual_offset(const Part& part, const Target& t) {
  const Chip* c = part.image.chip ? part.image.chip : t.chip;
  switch (part.image.kind) {
    case Kind::Whole: return part.image.base;
    case Kind::Bootloader: return c ? c->boot_offset : 0;
    case Kind::Table: return kTableOffset;
    case Kind::OtaData:
      if (const Partition* p = ota_data(t.table)) return p->offset;
      return 0xE000;
    case Kind::App:
      if (c && c->id == ESP8266_CHIP) return 0;
      if (const Partition* p = program_slot(t.table, part.data->size())) return p->offset;
      if (const Partition* p = program_slot(t.table)) return p->offset;
      return 0x10000;
    default: {
      // A file system image: "littlefs.bin", "spiffs.bin", "fatfs.bin" or the partition's own name.
      const std::string n = lower(part.name);
      for (const auto& p : t.table) {
        if (p.type != 1) continue;
        const std::string label = lower(p.label);
        const bool files = p.subtype >= 0x81 && p.subtype <= 0x83;
        if ((!label.empty() && n == label + ".bin") ||
            (files && (n.find("littlefs") != std::string::npos || n.find("spiffs") != std::string::npos || n.find("fatfs") != std::string::npos)))
          return p.offset;
      }
      return 0;
    }
  }
}

const std::vector<Partition>* new_table(const Plan& plan) {
  for (const auto& p : plan.parts)
    if (!p.image.table.empty()) return &p.image.table;
  return nullptr;
}

const std::vector<Partition>& table_after(const Plan& plan, const Target& t) {
  static const std::vector<Partition> none;
  if (const auto* n = new_table(plan)) return *n;
  return plan.erase_all ? none : t.table;
}

bool ends_with(const std::string& s, const std::string& e) { return s.size() >= e.size() && s.compare(s.size() - e.size(), e.size(), e) == 0; }

}  // namespace

std::string add_file(Plan& plan, const std::string& path, const Target& t) {
  Part part;
  if (const std::string e = load(part, path); !e.empty()) return e;
  part.offset = usual_offset(part, t);
  plan.parts.push_back(std::move(part));
  return "";
}

std::string load_flasher_args(Plan& plan, const std::string& path, const Target&) {
  std::string text;
  if (!read_file(path, text, 1 << 20)) return "Can't read the build description";
  const auto j = nlohmann::json::parse(text, nullptr, false);
  if (!j.is_object() || !j.contains("flash_files") || !j["flash_files"].is_object()) return "This isn't an ESP-IDF build description";
  const Chip* c = nullptr;
  if (j.contains("extra_esptool_args") && j["extra_esptool_args"].is_object()) {
    const auto& a = j["extra_esptool_args"];
    if (a.contains("chip") && a["chip"].is_string()) c = chip_by_tool_name(a["chip"].get<std::string>());
  }
  for (const auto& [address, file] : j["flash_files"].items()) {
    Part part;
    if (!file.is_string()) return "This isn't an ESP-IDF build description";
    const std::string f = file.get<std::string>();
    uint32_t offset = 0;
    if (!parse_address(address, offset)) return "Bad address in the build description: " + address;
    if (const std::string e = load(part, fs::path(f).is_absolute() ? f : (fs::path(path).parent_path() / f).string()); !e.empty()) return e;
    part.offset = offset;
    part.fixed = true;
    if (!part.image.chip) part.image.chip = c;
    plan.parts.push_back(std::move(part));
  }
  return plan.parts.empty() ? "The build description lists no files" : "";
}

std::vector<std::string> companions(const std::string& program_path) {
  const fs::path program(program_path);
  const fs::path dir = program.parent_path();
  const std::string name = program.filename().string();
  const auto file = [&](const std::string& n) -> std::string {
    std::error_code ec;
    return fs::is_regular_file(dir / n, ec) ? (dir / n).string() : "";
  };
  if (!ends_with(lower(name), ".bin")) return {};
  const std::string stem = name.substr(0, name.size() - 4);
  for (const auto& [boot, table] : std::vector<std::pair<std::string, std::string>>{
           {stem + ".bootloader.bin", stem + ".partitions.bin"},   // Arduino: sketch.ino.bin
           {"bootloader.bin", "partitions.bin"},                    // PlatformIO: firmware.bin
           {"bootloader.bin", "partition-table.bin"},
           {"bootloader/bootloader.bin", "partition_table/partition-table.bin"}}) {  // ESP-IDF
    const std::string b = file(boot), t = file(table);
    if (b.empty() || t.empty() || b == program_path || t == program_path) continue;
    std::vector<std::string> out{b, t};
    for (const char* o : {"boot_app0.bin", "ota_data_initial.bin"})
      if (const std::string p = file(o); !p.empty()) {
        out.push_back(p);
        break;
      }
    return out;
  }
  return {};
}

void settle(Plan& plan, const Target& t) {
  const auto& table = table_after(plan, t);
  for (auto& p : plan.parts) {
    if (p.fixed) continue;
    if (p.image.kind == Kind::App && !(p.image.chip && p.image.chip->id == ESP8266_CHIP)) {
      const Partition* slot = program_slot(table, p.data->size());
      if (!slot) slot = program_slot(table);
      if (slot) p.offset = slot->offset;
    }
    if (p.image.kind == Kind::OtaData)
      if (const Partition* o = ota_data(table)) p.offset = o->offset;
  }
  std::stable_sort(plan.parts.begin(), plan.parts.end(), [](const Part& a, const Part& b) { return a.offset < b.offset; });

  plan.boot.clear();
  if (plan.restore) return;
  const Partition* ota = ota_data(table);
  if (!ota || ota->size < 2 * kSector || ota->size > 0x10000) return;
  for (const auto& p : plan.parts)
    if (p.offset < ota->offset + ota->size && p.end() > ota->offset) return;  // the files bring their own
  for (const auto& p : plan.parts) {
    if (p.image.kind != Kind::App) continue;
    for (const auto& slot : table) {
      if (slot.offset != p.offset || slot.type != 0) continue;
      if (slot.subtype != 0 && (slot.subtype < 0x10 || slot.subtype >= 0x20)) continue;
      // Blank starts the factory program. Else a record whose sequence number selects the OTA slot, with its CRC.
      Bytes data(ota->size, 0xFF);
      if (slot.subtype != 0) {
        const uint32_t sequence = slot.subtype - 0x10u + 1;
        uint8_t b[4];
        for (int i = 0; i < 4; ++i) data[static_cast<size_t>(i)] = b[i] = static_cast<uint8_t>(sequence >> (8 * i));
        const auto crc = static_cast<uint32_t>(crc32(0xFFFFFFFFu, b, 4));
        for (int i = 0; i < 4; ++i) data[28 + static_cast<size_t>(i)] = static_cast<uint8_t>(crc >> (8 * i));
      }
      Part boot;
      boot.name = "boot choice";
      boot.offset = ota->offset;
      boot.image.kind = Kind::OtaData;
      boot.data = std::make_shared<const Bytes>(std::move(data));
      plan.boot.push_back(std::move(boot));
      return;
    }
  }
}

std::string problem(const Plan& plan, const Target& t) {
  if (plan.parts.empty()) return "No file chosen";
  std::vector<const Part*> sorted;
  for (const auto& p : plan.parts) sorted.push_back(&p);
  std::sort(sorted.begin(), sorted.end(), [](const Part* a, const Part* b) { return a->offset < b->offset; });
  const auto& table = table_after(plan, t);
  for (size_t i = 0; i < sorted.size(); ++i) {
    const Part& p = *sorted[i];
    if (!plan.restore && !p.image.damage.empty()) return p.name + ": " + p.image.damage;
    if (p.image.chip && t.chip && p.image.chip != t.chip)
      return p.name + " is for the " + p.image.chip->name + ". This board has an " + t.chip->name + ".";
    if (!plan.restore && t.revision >= 0 && p.image.min_revision > t.revision)
      return p.name + " needs chip revision " + std::to_string(p.image.min_revision / 100) + "." + std::to_string(p.image.min_revision % 100) +
             " or newer. This chip is " + std::to_string(t.revision / 100) + "." + std::to_string(t.revision % 100) + ".";
    if (p.offset % kSector != 0) return p.name + ": the address must be a multiple of 0x1000";
    if (t.flash_size && static_cast<uint64_t>(p.offset) + p.data->size() > t.flash_size)
      return p.name + " doesn't fit: the board has " + size_text(t.flash_size) + " of flash";
    // Whole sectors are erased, so two files can't share one.
    if (i && (sorted[i - 1]->end() + kSector - 1) / kSector * kSector > p.offset) return sorted[i - 1]->name + " and " + p.name + " overlap";
    if (p.image.kind == Kind::App)
      for (const auto& e : table)
        if (e.is_app() && e.offset == p.offset && p.data->size() > e.size)
          return p.name + " is larger than its space (" + size_text(p.data->size()) + " of " + size_text(e.size) + ")";
  }
  return "";
}

std::vector<std::string> notes(const Plan& plan, const Target& t) {
  std::vector<std::string> out;
  if (plan.restore) {
    if (!plan.parts.empty() && !plan.parts[0].image.damage.empty()) out.push_back("The program in this backup looks damaged. It is written as it was on the board.");
    return out;
  }
  bool boots = plan.parts.empty();
  for (const auto& p : plan.parts) {
    if (p.image.kind == Kind::Whole || p.image.kind == Kind::Bootloader) boots = true;
    if (p.image.chip && p.image.chip->id == ESP8266_CHIP) boots = true;
  }
  if (plan.erase_all) {
    out.push_back("Everything on the board is erased first.");
    if (!boots) out.push_back("There is no bootloader in these files: the board won't start.");
  } else {
    // Which saved data on the board do the files cover?
    std::string lost;
    for (const auto& e : t.table) {
      if (e.type != 1 || e.is_ota_data() || e.subtype == 0x01) continue;
      for (const auto& p : plan.parts)
        if (p.offset < e.offset + e.size && p.end() > e.offset) {
          lost += (lost.empty() ? "" : ", ") + e.label;
          break;
        }
    }
    if (!lost.empty()) out.push_back("Overwrites saved data on the board: " + lost + ".");
    if (!boots && t.table.empty()) out.push_back("The board has no partition table: the program alone won't start.");
  }
  for (const auto& p : plan.parts)
    if (is_blank(*p.data)) out.push_back(p.name + " is empty, like erased flash.");
  if (!plan.boot.empty()) out.push_back("The board will start this program next.");
  const uint32_t limit = t.flash_size;
  for (const auto& p : plan.parts)
    if (limit && p.image.kind != Kind::App && p.image.flash_size > limit) {
      out.push_back("Built for " + size_text(p.image.flash_size) + " of flash, the board has " + size_text(limit) + ".");
      break;
    }
  return out;
}

bool parse_address(const std::string& raw, uint32_t& out) {
  std::string s;
  for (char c : raw)
    if (!std::isspace(static_cast<unsigned char>(c))) s += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  if (s.empty()) return false;
  uint64_t unit = 0;
  if (s.back() == 'k') unit = 1024;
  if (s.back() == 'm') unit = 1 << 20;
  if (unit) s.pop_back();
  if (!unit && s.rfind("0x", 0) == 0) s = s.substr(2);
  if (s.empty() || s.size() > 8) return false;
  uint64_t v = 0;
  for (char c : s) {
    if (unit ? !std::isdigit(static_cast<unsigned char>(c)) : !std::isxdigit(static_cast<unsigned char>(c))) return false;
    v = v * (unit ? 10 : 16) + static_cast<uint64_t>(c <= '9' ? c - '0' : c - 'a' + 10);
  }
  if (unit) v *= unit;
  if (v > 0xFFFFFFFFu) return false;
  out = static_cast<uint32_t>(v);
  return true;
}

}  // namespace esp32flasher::esp
