#include "esp/image.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>

namespace esp32flasher::esp {

namespace {

uint32_t le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | static_cast<uint32_t>(p[3]) << 24; }
uint16_t le16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | p[1] << 8); }

std::string text(const uint8_t* p, size_t max) {
  std::string s;
  for (size_t i = 0; i < max && p[i]; ++i) s += p[i] >= 32 && p[i] < 127 ? static_cast<char>(p[i]) : '?';
  return s;
}

constexpr uint8_t kImageMagic = 0xE9;
constexpr uint32_t kAppDescription = 0xABCD5432;

// The part of a file that is one program image, starting at `at`.
struct Program {
  bool ok = false;
  bool esp8266 = false;
  const Chip* chip = nullptr;
  std::string damage;
  int min_revision = 0;
  uint32_t flash_size = 0;
  bool has_description = false;
  size_t end = 0;
  bool wrong_hash = false;  // the only thing wrong is the SHA-256
};

// Follows the segments of an image and checks its checksum. `header` is 24 bytes, or 8 on the ESP8266.
bool walk(const Bytes& d, size_t at, size_t header, size_t& end, std::string& damage) {
  const int segments = d[at + 1];
  size_t p = at + header;
  uint8_t sum = 0xEF;
  for (int i = 0; i < segments; ++i) {
    if (p + 8 > d.size()) return damage = "The file is cut short", false;
    const uint32_t size = le32(&d[p + 4]);
    p += 8;
    if (size > 32u << 20) return damage = "The program inside is damaged", false;
    if (p + size > d.size()) return damage = "The file is cut short", false;
    for (size_t k = 0; k < size; ++k) sum ^= d[p + k];
    p += size;
  }
  p = at + (((p - at) | 15) + 1);  // the checksum is the last byte of a 16-byte block
  if (p > d.size()) return damage = "The file is cut short", false;
  if (d[p - 1] != sum) return damage = "The program inside is damaged (wrong checksum)", false;
  end = p;
  return true;
}

Program read_program(const Bytes& d, size_t at) {
  Program r;
  if (at + 24 > d.size() || d[at] != kImageMagic) return r;
  const int segments = d[at + 1];
  if (segments < 1 || segments > 16) return r;
  static const uint32_t sizes[] = {1, 2, 4, 8, 16, 32, 64, 128};
  const uint32_t first_address = le32(&d[at + 8]);
  // ESP8266 images have a short header: the first segment's address follows directly.
  if (first_address >= 0x40100000 && first_address < 0x40110000) {
    std::string damage;
    size_t end = 0;
    if (walk(d, at, 8, end, damage) || le16(&d[at + 12]) > 40) {
      r.ok = r.esp8266 = true;
      r.chip = &chip(ESP8266_CHIP);
      r.damage = damage;
      r.end = end;
      return r;
    }
  }
  r.chip = chip_by_image_id(le16(&d[at + 12]));
  if (!r.chip) return r;
  r.ok = true;
  r.min_revision = le16(&d[at + 15]);
  if (r.min_revision == 0 && d[at + 14] != 0) r.min_revision = d[at + 14] * 100;
  if ((d[at + 3] >> 4) < 8) r.flash_size = sizes[d[at + 3] >> 4] << 20;
  r.has_description = at + 36 <= d.size() && le32(&d[at + 32]) == kAppDescription;
  if (!walk(d, at, 24, r.end, r.damage)) return r;
  if (d[at + 23] == 1) {  // a SHA-256 of everything before it follows
    if (r.end + 32 > d.size()) return r.damage = "The file is cut short", r;
    Sha256 sha;
    sha.update(&d[at], r.end - at);
    uint8_t digest[32];
    sha.finish(digest);
    if (std::memcmp(digest, &d[r.end], 32) != 0) r.damage = "The program inside is damaged (wrong SHA-256)", r.wrong_hash = true;
    r.end += 32;
  }
  return r;
}

// Flashing tools write the flash settings of the board into the bootloader's header. Some leave the SHA-256 behind
// it as it was. The chip starts such a bootloader all the same, so only the checksum decides here. For programs
// the bootloader does check the SHA-256.
void excuse_bootloader(Program& p, Image& out) {
  if (!p.wrong_hash) return;
  p.damage.clear();
  out.old_hash = true;
}

void read_description(const Bytes& d, size_t at, Image& out) {
  const size_t p = at + 32;
  if (p + 256 > d.size() || le32(&d[p]) != kAppDescription) return;
  out.version = text(&d[p + 16], 32);
  out.name = text(&d[p + 48], 32);
  const std::string time = text(&d[p + 80], 16), date = text(&d[p + 96], 16);
  out.built = date.empty() ? "" : date + " " + time;
}

bool all_blank(const Bytes& d, size_t from, size_t to) {
  for (size_t i = from; i < to && i < d.size(); ++i)
    if (d[i] != 0xFF) return false;
  return true;
}

}  // namespace

std::string Partition::type_name() const {
  char b[40];
  if (type == 0) {
    if (subtype == 0) return "program (factory)";
    if (subtype >= 0x10 && subtype < 0x20) return "program (ota_" + std::to_string(subtype - 0x10) + ")";
    if (subtype == 0x20) return "program (test)";
  } else if (type == 1) {
    switch (subtype) {
      case 0x00: return "boot choice (otadata)";
      case 0x01: return "radio data (phy)";
      case 0x02: return "settings (nvs)";
      case 0x03: return "crash dump";
      case 0x04: return "keys (nvs_keys)";
      case 0x05: return "eFuse emulation";
      case 0x81: return "files (FAT)";
      case 0x82: return "files (SPIFFS)";
      case 0x83: return "files (LittleFS)";
      default: break;
    }
  } else if (type == 2) {
    return "bootloader";
  } else if (type == 3) {
    return "partition table";
  }
  snprintf(b, sizeof b, "type %u/%u", type, subtype);
  return b;
}

std::vector<Partition> parse_partitions(const uint8_t* d, size_t size) {
  std::vector<Partition> out;
  for (size_t p = 0; p + 32 <= size && p < kTableSize; p += 32) {
    if (d[p] == 0xEB && d[p + 1] == 0xEB) continue;  // the table's MD5
    if (d[p] == 0xFF && d[p + 1] == 0xFF) break;
    if (d[p] != 0xAA || d[p + 1] != 0x50) return {};
    Partition e;
    e.type = d[p + 2];
    e.subtype = d[p + 3];
    e.offset = le32(d + p + 4);
    e.size = le32(d + p + 8);
    e.label = text(d + p + 12, 16);
    e.encrypted = le32(d + p + 28) & 1;
    out.push_back(std::move(e));
  }
  return out;
}

const Partition* program_slot(const std::vector<Partition>& table, uint64_t size) {
  const Partition* best = nullptr;
  for (const auto& p : table) {
    const bool slot = p.type == 0 && (p.subtype == 0 || (p.subtype >= 0x10 && p.subtype < 0x20));
    if (slot && p.size >= size && (!best || p.subtype < best->subtype)) best = &p;
  }
  return best;
}

const Partition* ota_data(const std::vector<Partition>& table) {
  for (const auto& p : table)
    if (p.is_ota_data()) return &p;
  return nullptr;
}

std::string Image::kind_name() const {
  switch (kind) {
    case Kind::App: return "program";
    case Kind::Bootloader: return "bootloader";
    case Kind::Table: return "partition table";
    case Kind::OtaData: return "boot choice";
    case Kind::Whole: return "complete image";
    default: return "data";
  }
}

Image analyze(const Bytes& d) {
  Image out;
  if (d.empty()) return out.damage = "The file is empty", out;

  // A whole image holds a bootloader and a partition table. Its first byte belongs at 0, or at the
  // bootloader's address when the blank start was left out.
  for (const uint32_t base : {0x0u, 0x1000u, 0x2000u}) {
    const size_t table_at = kTableOffset - base;
    if (table_at + 64 > d.size()) continue;
    auto table = parse_partitions(&d[table_at], std::min<size_t>(d.size() - table_at, kTableSize));
    if (table.empty()) continue;
    const Chip* found = nullptr;
    Program boot;
    for (const uint32_t boot_at : {0x0u, 0x1000u, 0x2000u}) {
      if (boot_at < base) continue;
      const Program p = read_program(d, boot_at - base);
      if (!p.ok || p.esp8266 || p.chip->boot_offset != boot_at) continue;
      if (base != 0 && base != boot_at) continue;
      found = p.chip;
      boot = p;
      break;
    }
    if (!found) continue;
    excuse_bootloader(boot, out);
    out.kind = Kind::Whole;
    out.chip = found;
    out.base = base;
    out.damage = boot.damage;
    out.flash_size = boot.flash_size;
    out.min_revision = boot.min_revision;
    out.table = std::move(table);
    if (const Partition* app = program_slot(out.table); app && app->offset >= base && app->offset - base < d.size()) {
      const size_t at = app->offset - base;
      const Program p = read_program(d, at);
      if (p.ok) {
        if (out.damage.empty()) out.damage = p.damage;
        out.min_revision = std::max(out.min_revision, p.min_revision);
        read_description(d, at, out);
      }
    }
    return out;
  }

  if (auto table = parse_partitions(d.data(), d.size()); !table.empty()) {
    out.kind = Kind::Table;
    out.table = std::move(table);
    return out;
  }

  Program p = read_program(d, 0);
  if (p.ok) {
    if (!p.esp8266 && !p.has_description && d.size() <= kTableOffset) excuse_bootloader(p, out);
    out.chip = p.chip;
    out.damage = p.damage;
    out.min_revision = p.min_revision;
    out.flash_size = p.flash_size;
    // Programs carry a description; very old ones don't, but a bootloader always fits before the table.
    out.kind = p.esp8266 || p.has_description || d.size() > kTableOffset ? Kind::App : Kind::Bootloader;
    read_description(d, 0, out);
    return out;
  }
  if (d[0] == kImageMagic) out.damage = "It starts like ESP firmware, but for a chip this app doesn't know";

  // boot_app0.bin: two 32-byte records in two sectors, the first with sequence number 1.
  if (d.size() == 2 * kSector && le32(&d[0]) == 1 && all_blank(d, 32, kSector)) out.kind = Kind::OtaData;
  return out;
}

bool is_blank(const Bytes& d) { return all_blank(d, 0, d.size()); }

const Chip* peek_chip(const std::string& path) {
  Bytes d(0x2000 + 64);
  std::ifstream f(path, std::ios::binary);
  f.read(reinterpret_cast<char*>(d.data()), static_cast<std::streamsize>(d.size()));
  d.resize(static_cast<size_t>(std::max<std::streamsize>(0, f.gcount())));
  // A complete image can start with a blank stretch before the bootloader.
  for (const size_t at : {size_t{0}, size_t{0x1000}, size_t{0x2000}}) {
    if (at && !all_blank(d, 0, 0x1000)) break;
    if (const Program p = read_program(d, at); p.ok) return p.chip;
  }
  return nullptr;
}

// ---------- SHA-256 (FIPS 180-4) ----------

namespace {
constexpr uint32_t kRound[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be,
    0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa,
    0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85,
    0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3,
    0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f,
    0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
uint32_t rotr(uint32_t x, int n) { return x >> n | x << (32 - n); }
}  // namespace

Sha256::Sha256()
    : h_{0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19}, buf_{} {}

void Sha256::block(const uint8_t* p) {
  uint32_t w[64];
  for (int i = 0; i < 16; ++i) w[i] = static_cast<uint32_t>(p[i * 4]) << 24 | p[i * 4 + 1] << 16 | p[i * 4 + 2] << 8 | p[i * 4 + 3];
  for (int i = 16; i < 64; ++i)
    w[i] = w[i - 16] + (rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ w[i - 2] >> 10);
  uint32_t v[8];
  std::copy(h_, h_ + 8, v);
  for (int i = 0; i < 64; ++i) {
    const uint32_t t1 = v[7] + (rotr(v[4], 6) ^ rotr(v[4], 11) ^ rotr(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + kRound[i] + w[i];
    const uint32_t t2 = (rotr(v[0], 2) ^ rotr(v[0], 13) ^ rotr(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
    for (int k = 7; k > 0; --k) v[k] = v[k - 1];
    v[4] += t1;
    v[0] = t1 + t2;
  }
  for (int i = 0; i < 8; ++i) h_[i] += v[i];
}

void Sha256::update(const uint8_t* d, size_t n) {
  while (n) {
    const size_t used = total_ % 64;
    if (used == 0 && n >= 64) {
      block(d);
      total_ += 64;
      d += 64;
      n -= 64;
      continue;
    }
    const size_t take = std::min(n, 64 - used);
    std::memcpy(buf_ + used, d, take);
    total_ += take;
    d += take;
    n -= take;
    if (total_ % 64 == 0) block(buf_);
  }
}

void Sha256::finish(uint8_t out[32]) {
  const uint64_t bits = total_ * 8;
  const uint8_t one = 0x80, zero = 0;
  update(&one, 1);
  while (total_ % 64 != 56) update(&zero, 1);
  uint8_t length[8];
  for (int i = 0; i < 8; ++i) length[i] = static_cast<uint8_t>(bits >> (56 - 8 * i));
  update(length, 8);
  for (int i = 0; i < 32; ++i) out[i] = static_cast<uint8_t>(h_[i / 4] >> (24 - 8 * (i % 4)));
}

std::string size_text(uint64_t b) {
  char s[32];
  if (b >= 1u << 20) {
    const double m = static_cast<double>(b) / (1 << 20);
    snprintf(s, sizeof s, b % (1u << 20) == 0 ? "%.0f MB" : "%.1f MB", m);
  } else if (b >= 1024) {
    snprintf(s, sizeof s, "%.0f KB", static_cast<double>(b) / 1024);
  } else {
    snprintf(s, sizeof s, "%u bytes", static_cast<unsigned>(b));
  }
  return s;
}

std::string hex(uint32_t v) {
  char s[16];
  snprintf(s, sizeof s, "0x%x", v);
  return s;
}

}  // namespace esp32flasher::esp
