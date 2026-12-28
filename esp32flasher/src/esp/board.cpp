#include "esp/board.h"

#include <fcntl.h>
#include <unistd.h>
#include <zlib.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "core/files.h"
#include "core/log.h"
extern "C" {
#include "md5_hash.h"
}

namespace esp32flasher::esp {

namespace {

constexpr uint32_t kStartBaud = 115200;
constexpr uint32_t kBlock = 0x4000;       // compressed bytes per packet
constexpr uint32_t kRomBlock = 0x400;     // the same without the helper program
constexpr uint32_t kReadChunk = 0x4000;   // bytes per read, the step of the progress bar

std::string hex_digest(const uint8_t* d) {
  static const char* const h = "0123456789abcdef";
  std::string s;
  for (int i = 0; i < 16; ++i) (s += h[d[i] >> 4]) += h[d[i] & 15];
  return s;
}

bool deflate_all(const Bytes& in, Bytes& out, const std::atomic<bool>& cancel) {
  z_stream z{};
  if (deflateInit(&z, 6) != Z_OK) return false;
  out.clear();
  out.reserve(in.size() / 2 + 1024);
  uint8_t chunk[16384];
  size_t at = 0;
  int r = Z_OK;
  while (r != Z_STREAM_END) {
    if (z.avail_in == 0 && at < in.size()) {
      const size_t n = std::min<size_t>(in.size() - at, 1 << 18);
      z.next_in = const_cast<Bytef*>(&in[at]);
      z.avail_in = static_cast<uInt>(n);
      at += n;
    }
    z.next_out = chunk;
    z.avail_out = sizeof chunk;
    r = deflate(&z, at == in.size() ? Z_FINISH : Z_NO_FLUSH);
    if (r == Z_STREAM_ERROR || cancel) break;
    out.insert(out.end(), chunk, chunk + (sizeof chunk - z.avail_out));
  }
  deflateEnd(&z);
  return r == Z_STREAM_END;
}

}  // namespace

std::string md5_hex(const Bytes& data) {
  MD5Context c;
  uint8_t d[16];
  MD5Init(&c);
  for (size_t at = 0; at < data.size(); at += 1 << 20) MD5Update(&c, &data[at], static_cast<unsigned>(std::min<size_t>(1 << 20, data.size() - at)));
  MD5Final(d, &c);
  return hex_digest(d);
}

void Progress::step(const std::string& text, uint64_t total_bytes) {
  std::lock_guard<std::mutex> lock(mutex_);
  text_ = text;
  done = 0;
  total = total_bytes;
  started_ = now_ms();
  log::info("%s", text.c_str());
}

std::string Progress::text() const {
  std::lock_guard<std::mutex> lock(mutex_);
  return text_;
}

Board::~Board() {
  if (io_.serial.is_open()) restart();
}

std::string Board::fail(const std::string& what, int error, const Progress& p) {
  if (p.cancel) return "Stopped";
  if (io_.gone) connected_ = false;
  if (io_.gone) return "The board was unplugged";
  std::string why;
  switch (error) {
    case ESP_LOADER_ERROR_TIMEOUT: why = "the board stopped answering"; break;
    case ESP_LOADER_ERROR_INVALID_MD5: why = "the flash doesn't match the file"; break;
    case ESP_LOADER_ERROR_IMAGE_SIZE: why = "it is outside the flash"; break;
    case ESP_LOADER_ERROR_FLASH_AREA_PROTECTED: why = "this part of the flash is protected by the chip's security settings"; break;
    case ESP_LOADER_ERROR_UNSUPPORTED_CHIP:
    case ESP_LOADER_ERROR_INVALID_TARGET: why = "this chip isn't supported"; break;
    default: why = io_.last_error.empty() ? "the board reported an error" : io_.last_error;
  }
  log::error("%s: %s (%d, %s)", what.c_str(), why.c_str(), error, io_.last_error.c_str());
  return what + ": " + why;
}

std::string Board::attempt(LoaderPort::Reset reset, int trials) {
  io_.reset = reset;
  io_.gone = false;
  io_.last_error.clear();
  io_.have = io_.used = 0;
  esp_loader_connect_args_t args = ESP_LOADER_CONNECT_DEFAULT();
  args.trials = trials;
  esp_loader_init_serial(&loader_, &io_.port);
  auto e = std::getenv("ESP32FLASHER_NO_HELPER") ? esp_loader_connect(&loader_, &args) : esp_loader_connect_with_stub(&loader_, &args);
  if (e != ESP_LOADER_SUCCESS && !io_.gone && esp_loader_get_target(&loader_) != ESP_UNKNOWN_CHIP && reset != LoaderPort::Reset::None) {
    // The chip answers but its helper program didn't start: the chip's own, slower boot code can do the work.
    log::warn("connect: helper program failed (%d), going on without it", e);
    e = esp_loader_connect(&loader_, &args);
  }
  if (e == ESP_LOADER_SUCCESS) return "";
  log::info("connect: reset %d, error %d %s", static_cast<int>(reset), e, io_.last_error.c_str());
  return e == ESP_LOADER_ERROR_TIMEOUT ? "timeout" : e == ESP_LOADER_ERROR_UNSUPPORTED_CHIP || e == ESP_LOADER_ERROR_INVALID_TARGET ? "chip" : "error";
}

std::string Board::connect(uint32_t speed, Progress& p) {
  using R = LoaderPort::Reset;
  connected_ = false;
  io_.cancel = &p.cancel;
  p.step("Connecting to the board");
  std::vector<R> ways;
  switch (usb_.kind) {
    case UsbPort::Kind::Jtag: ways = {R::Jtag, R::None, R::Jtag}; break;
    case UsbPort::Kind::Native: ways = {R::None, R::Jtag, R::None}; break;
    default: ways = {R::Classic, R::ClassicSlow, R::None, R::Classic};
  }
  std::string error;
  for (size_t i = 0; i < ways.size(); ++i) {
    if (p.cancel) return "Stopped";
    if (!io_.serial.is_open() || io_.gone) {
      // The port can vanish for a moment while the chip resets, and come back under another name.
      for (int k = 0; k < 30 && !p.cancel; ++k) {
        UsbPort again;
        if (find_again(usb_, again)) {
          usb_ = again;
          error = io_.serial.open(usb_.path, kStartBaud);
          if (error.empty() || error.rfind("No permission", 0) == 0) break;
        } else {
          error = "The board was unplugged";
        }
        usleep(100000);
      }
      if (!error.empty()) return error;
    }
    error = attempt(ways[i], 5);
    if (error.empty()) break;
    if (error == "chip") return "This chip isn't supported";
    if (io_.gone) io_.serial.close();
    // Programs with their own USB port (S2, S3) switch to boot mode when it is opened at 1200 baud.
    if (usb_.kind == UsbPort::Kind::Native && i == 1 && !io_.gone) {
      io_.serial.set_baud(1200);
      io_.serial.set_lines(false, true);
      usleep(100000);
      io_.serial.close();
      sleep(1);
    }
  }
  if (p.cancel) return "Stopped";
  if (!error.empty()) {
    io_.serial.close();
    return "The board doesn't answer. Hold its BOOT button (IO0), press RESET, let go of BOOT, then try again.";
  }

  p.step("Reading the chip");
  target = {};
  target.chip = &chip(esp_loader_get_target(&loader_));
  uint16_t revision = 0;
  if (esp_loader_get_chip_revision(&loader_, &revision) == ESP_LOADER_SUCCESS) target.revision = revision;
  uint8_t m[6];
  mac.clear();
  if (esp_loader_read_mac(&loader_, m) == ESP_LOADER_SUCCESS) {
    char b[24];
    snprintf(b, sizeof b, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
    mac = b;
  }
  esp_loader_security_state_t state{};
  encrypted = secure_boot = false;
  if (target.chip->id != ESP8266_CHIP && esp_loader_get_security_state(&loader_, &state) == ESP_LOADER_SUCCESS) {
    encrypted = state.flash_encryption;
    secure_boot = state.secure_boot_v1 || state.secure_boot_v2;
  }
  uint32_t size = 0;
  if (const auto e = esp_loader_flash_detect_size(&loader_, &size); e != ESP_LOADER_SUCCESS || size == 0) {
    const std::string why = fail("Can't read the flash chip", e, p);
    restart();
    return why;
  }
  target.flash_size = size;

  // Built-in USB has no baud rate. The C2 may run on another crystal, where the higher rates don't match.
  if (usb_.kind == UsbPort::Kind::Bridge && speed > kStartBaud && target.chip->id != ESP32C2_CHIP) {
    uint32_t reg = 0;
    if (esp_loader_change_transmission_rate(&loader_, speed) != ESP_LOADER_SUCCESS || esp_loader_flash_detect_size(&loader_, &reg) != ESP_LOADER_SUCCESS || reg != size) {
      if (p.cancel) return "Stopped";
      log::warn("%u baud doesn't work, back to %u", speed, kStartBaud);
      io_.serial.close();
      const std::string e = connect(kStartBaud, p);
      return e;
    }
  }
  connected_ = true;
  p.step("Reading the partition table");
  if (target.chip->id != ESP8266_CHIP) read_table();
  if (io_.gone) return fail("", 0, p);
  return "";
}

std::string Board::read_table() {
  target.table.clear();
  uint8_t b[kTableSize];
  if (const auto e = esp_loader_flash_read(&loader_, b, kTableOffset, sizeof b); e != ESP_LOADER_SUCCESS) return "Can't read the partition table";
  target.table = parse_partitions(b, sizeof b);
  return "";
}

std::string Board::write(const Plan& plan, Progress& p) {
  io_.cancel = &p.cancel;
  if (encrypted) return "This board encrypts its flash. Plain firmware would stop it from starting, so nothing was written.";
  if (const std::string e = problem(plan, target); !e.empty()) return e;
  if (plan.erase_all)
    if (const std::string e = erase_all(p); !e.empty()) return e;

  Bytes packed;
  int n = 0;
  std::vector<Part> parts = plan.parts;
  parts.insert(parts.end(), plan.boot.begin(), plan.boot.end());
  const uint32_t block = loader_._stub_running ? kBlock : kRomBlock;
  uint64_t all = 0;
  for (const auto& part : parts) all += part.data->size();
  p.before = 0;
  p.overall = all;
  for (const auto& part : parts) {
    const std::string which = parts.size() > 1 ? " (" + std::to_string(++n) + "/" + std::to_string(parts.size()) + ")" : "";
    const Bytes& data = *part.data;
    p.step("Preparing " + part.name + which);
    if (!deflate_all(data, packed, p.cancel)) return p.cancel ? "Stopped" : "Not enough memory";

    p.step("Writing " + part.name + which, data.size());
    p.writing = true;
    esp_loader_flash_deflate_cfg_t cfg{};
    cfg.offset = part.offset;
    cfg.image_size = static_cast<uint32_t>(data.size());
    cfg.compressed_size = static_cast<uint32_t>(packed.size());
    cfg.block_size = block;
    auto e = esp_loader_flash_deflate_start(&loader_, &cfg);
    for (size_t at = 0; e == ESP_LOADER_SUCCESS && at < packed.size(); at += block) {
      const auto size = static_cast<uint32_t>(std::min<size_t>(block, packed.size() - at));
      e = esp_loader_flash_deflate_write(&loader_, &cfg, &packed[at], size);
      p.done = data.size() * std::min(at + block, packed.size()) / packed.size();
    }
    if (e == ESP_LOADER_SUCCESS) e = esp_loader_flash_deflate_finish(&loader_, &cfg);
    if (e != ESP_LOADER_SUCCESS) return fail("Writing " + part.name + " failed", e, p);

    p.step("Checking " + part.name + which);
    const std::string sum = md5_hex(data);
    e = esp_loader_flash_verify_known_md5(&loader_, part.offset, static_cast<uint32_t>(data.size()), reinterpret_cast<const uint8_t*>(sum.c_str()));
    if (e != ESP_LOADER_SUCCESS) return fail("Checking " + part.name + " failed", e, p);
    p.before += data.size();
    p.done = 0;
  }
  p.writing = false;
  read_table();
  return "";
}

std::string Board::erase_all(Progress& p) {
  io_.cancel = &p.cancel;
  if (encrypted) return "This board encrypts its flash and may never start again after an erase. Nothing was changed.";
  p.step("Erasing the whole flash");
  p.writing = true;
  if (const auto e = esp_loader_flash_erase(&loader_); e != ESP_LOADER_SUCCESS) return fail("Erasing failed", e, p);
  p.writing = false;
  target.table.clear();
  return "";
}

std::string Board::erase(uint32_t offset, uint32_t size, Progress& p) {
  io_.cancel = &p.cancel;
  p.step("Erasing");
  p.writing = true;
  if (const auto e = esp_loader_flash_erase_region(&loader_, offset, size); e != ESP_LOADER_SUCCESS) return fail("Erasing failed", e, p);
  p.writing = false;
  return "";
}

std::string Board::save(uint32_t offset, uint32_t size, const std::string& path, Progress& p) {
  io_.cancel = &p.cancel;
  if (const std::string dir = path.substr(0, path.rfind('/')); !make_dirs(dir)) return "Can't create the folder " + dir;
  const std::string tmp = path + ".part";
  const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
  if (fd < 0) return "Can't write there: " + std::string(strerror(errno));
  p.step("Reading the board", size);
  MD5Context c;
  MD5Init(&c);
  std::string error;
  Bytes buffer(kReadChunk);
  bool blank = true;
  for (uint32_t at = 0; at < size && error.empty(); at += kReadChunk) {
    const uint32_t n = std::min(kReadChunk, size - at);
    if (const auto e = esp_loader_flash_read(&loader_, buffer.data(), offset + at, n); e != ESP_LOADER_SUCCESS) {
      error = fail("Reading failed", e, p);
      break;
    }
    MD5Update(&c, buffer.data(), n);
    if (blank) blank = std::all_of(buffer.begin(), buffer.begin() + n, [](uint8_t b) { return b == 0xFF; });
    for (uint32_t w = 0; w < n && error.empty();) {
      const ssize_t r = ::write(fd, buffer.data() + w, n - w);
      if (r <= 0) error = "Writing the file failed: " + std::string(strerror(errno));
      else w += static_cast<uint32_t>(r);
    }
    p.done = at + n;
  }
  if (error.empty() && blank && offset == 0 && size == target.flash_size)
    error = "The board is erased, there is nothing to back up. No file was saved.";
  if (error.empty()) {
    p.step("Comparing the file with the board");
    uint8_t d[16];
    MD5Final(d, &c);
    const std::string sum = hex_digest(d);
    if (const auto e = esp_loader_flash_verify_known_md5(&loader_, offset, size, reinterpret_cast<const uint8_t*>(sum.c_str())); e != ESP_LOADER_SUCCESS)
      error = fail("Checking the file failed", e, p);
  }
  if (error.empty() && fsync(fd) != 0) error = "Writing the file failed: " + std::string(strerror(errno));
  ::close(fd);
  if (error.empty() && rename(tmp.c_str(), path.c_str()) != 0) error = "Writing the file failed: " + std::string(strerror(errno));
  if (!error.empty()) unlink(tmp.c_str());
  return error;
}

void Board::restart() {
  if (io_.serial.is_open()) {
    reset_to_program(io_.serial);
    io_.serial.close();
  }
  connected_ = false;
}

}  // namespace esp32flasher::esp
