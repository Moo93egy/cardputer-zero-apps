// Unit tests: firmware images, partition tables, plans, USB search. No board needed.
#include <unistd.h>
#include <zlib.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>

#include "core/files.h"
#include "esp/backup.h"
#include "esp/board.h"

namespace fs = std::filesystem;
using namespace esp32flasher;
using namespace esp32flasher::esp;

static int failed = 0, checks = 0;
#define CHECK(x) (++checks, (x) ? 0 : (++failed, printf("%s:%d: %s\n", __FILE__, __LINE__, #x)))
#define CHECK_EQ(a, b) (++checks, (a) == (b) ? 0 : (++failed, printf("%s:%d: %s is \"%s\"\n", __FILE__, __LINE__, #a, show(a).c_str())))
static std::string show(const std::string& s) { return s; }
static std::string show(uint32_t v) { return hex(v); }

static void put32(Bytes& b, size_t at, uint32_t v) {
  for (int i = 0; i < 4; ++i) b[at + static_cast<size_t>(i)] = static_cast<uint8_t>(v >> (8 * i));
}

// A program image with one segment, a description and a SHA-256, as ESP-IDF makes them.
static Bytes program(int chip_id, size_t payload, bool description = true, int min_rev = 0) {
  Bytes b(24 + 8 + payload, 0x11);
  std::fill(b.begin(), b.begin() + 24, 0);
  b[0] = 0xE9;
  b[1] = 1;
  b[3] = 0x20;  // 4 MB
  b[12] = static_cast<uint8_t>(chip_id);
  b[15] = static_cast<uint8_t>(min_rev);
  b[16] = static_cast<uint8_t>(min_rev >> 8);
  b[23] = 1;
  put32(b, 24, 0x3F400020);
  put32(b, 28, static_cast<uint32_t>(payload));
  if (description) {
    put32(b, 32, 0xABCD5432);
    std::memcpy(&b[32 + 16], "1.2.3", 6);
    std::memcpy(&b[32 + 48], "blinky", 7);
  }
  uint8_t sum = 0xEF;
  for (size_t i = 32; i < b.size(); ++i) sum ^= b[i];
  b.resize((b.size() | 15) + 1, 0);
  b.back() = sum;
  Sha256 sha;
  sha.update(b.data(), b.size());
  uint8_t d[32];
  sha.finish(d);
  b.insert(b.end(), d, d + 32);
  return b;
}

struct Row { uint8_t type, sub; uint32_t at, size; const char* label; };
static Bytes table(const std::vector<Row>& rows) {
  Bytes b(kTableSize, 0xFF);
  size_t p = 0;
  for (const auto& r : rows) {
    std::fill(&b[p], &b[p] + 32, 0);
    b[p] = 0xAA;
    b[p + 1] = 0x50;
    b[p + 2] = r.type;
    b[p + 3] = r.sub;
    put32(b, p + 4, r.at);
    put32(b, p + 8, r.size);
    std::strncpy(reinterpret_cast<char*>(&b[p + 12]), r.label, 16);
    p += 32;
  }
  b[p] = b[p + 1] = 0xEB;
  return b;
}
static const std::vector<Row> kOta = {{1, 2, 0x9000, 0x5000, "nvs"}, {1, 0, 0xE000, 0x2000, "otadata"}, {0, 0x10, 0x10000, 0x140000, "app0"}, {0, 0x11, 0x150000, 0x140000, "app1"}, {1, 0x82, 0x290000, 0x160000, "spiffs"}};
// A small rescue program in the factory slot and the real one in ota_0, as Tasmota does it.
static const std::vector<Row> kRescue = {{1, 2, 0x9000, 0x5000, "nvs"}, {1, 0, 0xE000, 0x2000, "otadata"}, {0, 0, 0x10000, 0x10000, "safeboot"}, {0, 0x10, 0x20000, 0x140000, "app0"}};

static std::string dir;
static std::string file(const std::string& name, const Bytes& b) {
  fs::create_directories(fs::path(dir + "/" + name).parent_path());
  std::ofstream(dir + "/" + name, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
  return dir + "/" + name;
}

static Target board(const std::vector<Row>& rows = {}, target_chip_t id = ESP32_CHIP) {
  Target t;
  t.chip = &chip(id);
  t.revision = 300;
  t.flash_size = 4 << 20;
  const Bytes b = table(rows);
  if (!rows.empty()) t.table = parse_partitions(b.data(), b.size());
  return t;
}

static void test_image() {
  Sha256 s;
  s.update(reinterpret_cast<const uint8_t*>("abc"), 3);
  uint8_t d[32];
  s.finish(d);
  CHECK(d[0] == 0xBA && d[1] == 0x78 && d[31] == 0xAD);
  const char* fox = "The quick brown fox jumps over the lazy dog";
  CHECK_EQ(md5_hex(Bytes(fox, fox + strlen(fox))), std::string("9e107d9d372bb6826bd81d3542a419d6"));

  Bytes app = program(9, 5000);
  Image i = analyze(app);
  CHECK(i.kind == Kind::App && i.chip && i.chip->id == ESP32S3_CHIP);
  CHECK_EQ(i.name, std::string("blinky"));
  CHECK_EQ(i.version, std::string("1.2.3"));
  CHECK_EQ(i.damage, std::string());
  Bytes bad = app;
  bad[3000] ^= 1;
  CHECK(!analyze(bad).damage.empty());
  bad = app;
  bad[20 + 32] ^= 1, bad[21 + 32] ^= 1;  // checksum still right, SHA-256 not
  CHECK(analyze(bad).damage.find("SHA-256") != std::string::npos);
  for (size_t n : {size_t{0}, size_t{1}, size_t{23}, size_t{40}, size_t{3000}, app.size() - 1}) {
    const Image cut = analyze(Bytes(app.begin(), app.begin() + static_cast<long>(n)));
    CHECK(n < 24 ? cut.kind == Kind::Data : !cut.damage.empty());
  }
  CHECK(analyze(program(0, 20000, false)).kind == Kind::Bootloader);
  CHECK(analyze(Bytes(5000, 0xFF)).kind == Kind::Data);

  // Whole images: from address 0, and from the bootloader's address.
  Bytes whole(0x10000, 0xFF);
  const Bytes boot = program(0, 18000, false), t = table(kOta), small = program(0, 9000);
  std::copy(boot.begin(), boot.end(), whole.begin() + 0x1000);
  std::copy(t.begin(), t.end(), whole.begin() + 0x8000);
  whole.insert(whole.end(), small.begin(), small.end());
  i = analyze(whole);
  CHECK(i.kind == Kind::Whole && i.base == 0 && i.chip && i.chip->id == ESP32_CHIP && i.table.size() == 5);
  CHECK_EQ(i.name, std::string("blinky"));
  i = analyze(Bytes(whole.begin() + 0x1000, whole.end()));
  CHECK(i.kind == Kind::Whole && i.base == 0x1000 && i.damage.empty());
  whole[0x10000 + 4000] ^= 4;
  {
    const std::string f = (fs::temp_directory_path() / "esp32flasher-peek.bin").string();
    const auto peek = [&f](const Bytes& b) {
      std::ofstream(f, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size()));
      const Chip* c = peek_chip(f);
      return std::string(c ? c->name : "none");
    };
    CHECK_EQ(peek(whole), std::string("ESP32"));
    CHECK_EQ(peek(program(9, 20000)), std::string("ESP32-S3"));
    CHECK_EQ(peek(Bytes(0x3000, 0xFF)), std::string("none"));
    CHECK_EQ(peek({}), std::string("none"));
    fs::remove(f);
  }
  CHECK(!analyze(whole).damage.empty());
  whole[0x10000 + 4000] ^= 4;

  // Flash settings changed in the bootloader's header without a new SHA-256: fine for a bootloader, on its
  // own and in a whole image, but not for a program. A wrong checksum is damage in all of them.
  {
    Bytes b = program(0, 18000, false), w = whole, a = program(0, 40000);
    b[2] ^= 1, w[0x1002] ^= 1, a[2] ^= 1;
    CHECK(analyze(b).kind == Kind::Bootloader && analyze(b).damage.empty() && analyze(b).old_hash);
    CHECK(analyze(w).kind == Kind::Whole && analyze(w).damage.empty() && analyze(w).old_hash);
    CHECK(!analyze(a).damage.empty());
    w[0x1000 + 400] ^= 1;
    CHECK(!analyze(w).damage.empty());
  }

  // Random bytes and random cuts must never crash.
  std::srand(1);
  for (int n = 0; n < 3000; ++n) {
    Bytes r(static_cast<size_t>(std::rand() % 400) + 1);
    for (auto& x : r) x = static_cast<uint8_t>(std::rand());
    r[0] = 0xE9;
    if (r.size() > 14) r[12] = static_cast<uint8_t>(std::rand() % 14), r[13] = 0;
    analyze(r);
    r[0] = 0xAA;
    parse_partitions(r.data(), r.size());
  }
}

static uint32_t at(const Bytes& b, size_t p) { return b[p] | b[p + 1] << 8 | b[p + 2] << 16 | static_cast<uint32_t>(b[p + 3]) << 24; }

static void test_plan() {
  const std::string app = file("one/fw.bin", program(0, 9000));
  Target t = board(kOta);
  Plan p;
  CHECK_EQ(add_file(p, app, t), std::string());
  settle(p, t);
  CHECK_EQ(p.parts[0].offset, 0x10000u);
  CHECK_EQ(problem(p, t), std::string());
  // The board starts the new program: a record for ota_0, the same as Arduino's boot_app0.bin.
  CHECK(p.boot.size() == 1 && p.boot[0].offset == 0xE000 && p.boot[0].data->size() == 0x2000);
  CHECK_EQ(at(*p.boot[0].data, 0), 1u);
  CHECK_EQ(at(*p.boot[0].data, 28), 0x4743989Au);
  p.parts[0].offset = 0x150000;
  p.parts[0].fixed = true;
  settle(p, t);
  CHECK_EQ(at(*p.boot[0].data, 0), 2u);

  // A board with a small rescue slot: a program that doesn't fit there goes to ota_0.
  t = board(kRescue);
  p = {};
  add_file(p, file("one/big.bin", program(0, 100000)), t);
  settle(p, t);
  CHECK_EQ(p.parts[0].offset, 0x20000u);
  p = {};
  add_file(p, app, t);
  settle(p, t);
  CHECK_EQ(p.parts[0].offset, 0x10000u);
  CHECK(p.boot.size() == 1 && at(*p.boot[0].data, 0) == 0xFFFFFFFFu);

  // Wrong chip, too old a chip, damaged, too large, overlapping, crooked address.
  t = board(kOta, ESP32S3_CHIP);
  CHECK(problem(p, t).find("ESP32-S3") != std::string::npos);
  t = board(kOta);
  Plan q;
  add_file(q, file("one/new.bin", program(0, 9000, true, 301)), t);
  settle(q, t);
  CHECK(problem(q, t).find("revision 3.1") != std::string::npos);
  q = {};
  add_file(q, file("one/huge.bin", program(0, 0x141000)), t);
  settle(q, t);
  CHECK(problem(q, t).find("larger than its space") != std::string::npos);
  q = {};
  add_file(q, app, t);
  add_file(q, app, t);
  q.parts[0].offset = 0x20000;
  q.parts[1].offset = 0x22000;  // the first one ends in this sector
  CHECK(problem(q, t).find("overlap") != std::string::npos);
  q.parts[1].offset = 0x23000;
  CHECK_EQ(problem(q, t), std::string());
  q.parts[1].offset = 0x23010;
  CHECK(!problem(q, t).empty());
  q.parts[1].offset = 0x3FF000;
  CHECK(problem(q, t).find("doesn't fit") != std::string::npos);
  q.parts[1].offset = 0xFFFFF000;
  CHECK(problem(q, t).find("doesn't fit") != std::string::npos);
  CHECK(!problem(Plan{}, t).empty());

  // Arduino: the files next to the sketch belong to it, and the plan uses their table.
  file("ino/a.ino.bootloader.bin", program(0, 18000, false));
  file("ino/a.ino.partitions.bin", table(kRescue));
  Bytes app0(0x2000, 0xFF);
  put32(app0, 0, 1);
  file("ino/boot_app0.bin", app0);
  const std::string sketch = file("ino/a.ino.bin", program(0, 100000));
  const auto more = companions(sketch);
  CHECK(more.size() == 3);
  CHECK(companions(app).empty());
  t = board();
  p = {};
  add_file(p, sketch, t);
  for (const auto& m : more) add_file(p, m, t);
  settle(p, t);
  CHECK(p.parts.size() == 4 && p.parts[0].offset == 0x1000 && p.parts[1].offset == 0x8000 && p.parts[2].offset == 0xE000 && p.parts[3].offset == 0x20000);
  CHECK(p.boot.empty());
  CHECK_EQ(problem(p, t), std::string());

  // Notes: what is lost, what won't start.
  t = board(kOta);
  q = {};
  Bytes blob(0x3000, 1);
  add_file(q, file("one/x.bin", blob), t);
  q.parts[0].offset = 0x9000;
  CHECK(notes(q, t)[0].find("nvs") != std::string::npos);
  q = {};
  add_file(q, app, t);
  q.erase_all = true;
  CHECK(notes(q, t).size() == 2);
  // A file system image goes to its partition.
  q = {};
  add_file(q, file("one/littlefs.bin", blob), t);
  CHECK_EQ(q.parts[0].offset, 0x290000u);

  // ESP-IDF
  file("idf/bootloader/bootloader.bin", program(9, 18000, false));
  file("idf/partition_table/partition-table.bin", table(kOta));
  file("idf/app.bin", program(9, 9000));
  const std::string args = R"({"flash_files":{"0x0":"bootloader/bootloader.bin","0x10000":"app.bin","0x8000":"partition_table/partition-table.bin"},"extra_esptool_args":{"chip":"esp32s3"}})";
  const std::string j = file("idf/flasher_args.json", Bytes(args.begin(), args.end()));
  t = board({}, ESP32S3_CHIP);
  p = {};
  CHECK_EQ(load_flasher_args(p, j, t), std::string());
  settle(p, t);
  CHECK(p.parts.size() == 3 && p.parts[0].offset == 0 && p.parts[2].offset == 0x10000);
  CHECK_EQ(problem(p, t), std::string());
  for (const char* broken : {"", "{", "[]", "{\"flash_files\":3}", "{\"flash_files\":{\"zz\":\"app.bin\"}}", "{\"flash_files\":{\"0\":7}}", "{\"flash_files\":{\"0\":\"none.bin\"}}"}) {
    p = {};
    const std::string s = broken;
    CHECK(!load_flasher_args(p, file("idf/bad.json", Bytes(s.begin(), s.end())), t).empty());
  }

  uint32_t v = 0;
  CHECK(parse_address("0x10000", v) && v == 0x10000);
  CHECK(parse_address(" 9000 ", v) && v == 0x9000);
  CHECK(parse_address("64K", v) && v == 0x10000);
  CHECK(!parse_address("", v) && !parse_address("0x", v) && !parse_address("xyz", v) && !parse_address("123456789", v) && !parse_address("9999M", v));
}

static void test_usb() {
  const std::string s = dir + "/sys", d = s + "/devices/usb1/1-1";
  const auto device = [&](const std::string& name, const char* vid, const char* pid, const char* product, const std::string& tty, bool acm) {
    const std::string p = d + "/" + name, i = p + "/" + name + ":1.0";
    fs::create_directories(i);
    std::ofstream(p + "/idVendor") << vid << "\n";
    std::ofstream(p + "/idProduct") << pid << "\n";
    std::ofstream(p + "/product") << product << "\n";
    fs::create_directories(s + "/bus/usb/devices");
    fs::create_symlink(p, s + "/bus/usb/devices/" + name);
    if (tty.empty()) return;
    fs::create_directories(i + "/driver");
    fs::create_directories(s + "/class/tty/" + tty);
    if (!acm) fs::create_directories(i + "/" + tty);
    fs::create_symlink(acm ? i : i + "/" + tty, s + "/class/tty/" + tty + "/device");
  };
  CHECK(!usb_hint(s).host_mode);
  device("1-1.2", "10c4", "ea60", "CP2102N USB to UART Bridge Controller", "ttyUSB0", false);
  device("1-1.3", "303a", "1001", "USB JTAG/serial debug unit", "ttyACM0", true);
  device("1-1.4", "303a", "4001", "My S3 gadget", "ttyACM1", true);
  const auto ports = list_ports(s);
  CHECK(ports.size() == 3);
  if (ports.size() == 3) {
    CHECK(ports[0].kind == UsbPort::Kind::Jtag && ports[0].usb == "1-1.3" && ports[0].path == "/dev/ttyACM0");
    CHECK(ports[1].kind == UsbPort::Kind::Native && ports[1].label == "My S3 gadget");
    CHECK(ports[2].kind == UsbPort::Kind::Bridge && ports[2].usb == "1-1.2" && ports[2].vid == 0x10C4);
  }
  CHECK(usb_hint(s).host_mode && usb_hint(s).no_driver.empty());
  device("1-1.1", "1a86", "7523", "USB Serial", "", false);
  CHECK(!usb_hint(s).no_driver.empty());
}

static void test_backups() {
  const fs::path dir = fs::temp_directory_path() / ("esp32flasher-backups-" + std::to_string(getpid()));
  fs::create_directories(dir / "sd/backups");
  fs::create_directories(dir / "usb/ZeroFlasher/backups");
  const auto put = [](const fs::path& p, const Bytes& b) { std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char*>(b.data()), static_cast<std::streamsize>(b.size())); };
  Target t;
  t.chip = chip_by_tool_name("esp32c3");
  t.flash_size = 1 << 20;
  const std::string mac = "10:20:30:66:31:34";
  Bytes blank(1 << 20, 0xFF), good = blank;
  const Bytes boot = program(5, 18000, false);
  std::copy(boot.begin(), boot.end(), good.begin());
  const std::string mine = backup_name(*t.chip, mac, "backup", "2026-12-27_124241");
  CHECK_EQ(mine, std::string("esp32-c3_663134_backup_2026-12-27_124241.bin"));
  put(dir / "sd/backups" / mine, good);
  put(dir / "sd/backups/esp32-c3_663134_backup_2026-12-27_131006.bin", blank);
  put(dir / "sd/backups/esp32-c3_663134_nvs_2026-12-27_131007.bin", blank);
  put(dir / "usb/ZeroFlasher/backups/esp32-c3_aaaaaa_backup_2026-12-28_000000.bin", good);
  put(dir / "usb/esp32-s3_663134_backup_2026-12-29_000000.bin", good);
  Volume sd, usb, closed;
  sd.label = "SD card", sd.mount = (dir / "sd").string();
  usb.label = "USB drive", usb.mount = (dir / "usb").string(), usb.removable = true;
  closed.removable = true;
  const auto b = find_backups({sd, usb, closed}, t, mac);
  CHECK(b.size() == 4);
  if (b.size() == 4) {
    CHECK_EQ(b[0].name, mine);
    CHECK_EQ(b[0].time, std::string("2026-12-27 12:42"));
    CHECK(b[0].fits(t) && b[0].same_board(mac) && b[1].fits(t) && !b[1].same_board(mac));
    CHECK_EQ(b[1].place, std::string("USB drive"));
    CHECK(!b[2].fits(t) && !b[3].fits(t) && b[3].blank);
    // Whatever is in it, a backup goes back as it was. Only an empty one, or one for another chip, doesn't.
    Plan p;
    good[600] ^= 1;
    put(b[0].path, good);
    CHECK_EQ(load_backup(p, b[0].path, t), std::string());
    settle(p, t);
    CHECK(p.parts.size() == 1 && p.parts[0].offset == 0 && p.boot.empty());
    CHECK_EQ(problem(p, t), std::string());
    CHECK(load_backup(p, b[3].path, t).find("empty") != std::string::npos);
    Target s3 = t;
    s3.chip = chip_by_tool_name("esp32s3");
    CHECK(!problem(p, s3).empty());
    t.flash_size = 1 << 19;
    CHECK(!problem(p, t).empty());
    put(dir / "sd/firmware.bin", boot);
    CHECK(!load_backup(p, (dir / "sd/firmware.bin").string(), t).empty());
  }
  fs::remove_all(dir);
}

// The app was called ZeroFlasher up to 0.1.3: its backups and settings move along, another app's don't.
static void test_old_name() {
  const fs::path home = fs::temp_directory_path() / ("esp32flasher-home-" + std::to_string(getpid()));
  const auto put = [&](const std::string& p, const std::string& text) {
    fs::create_directories((home / p).parent_path());
    std::ofstream(home / p) << text;
  };
  std::string text;
  const std::string log = "12:24:35 I ZeroFlasher 0.1.3 starting, data in " + (home / ".config/zeroflasher").string() + "\n12:24:36 I bye\n";
  put("ZeroFlasher/backups/a.bin", "backup");
  CHECK_EQ(adopt_old_name(home.string()), std::string());  // never ran: not our folder
  put(".config/zeroflasher/zeroflasher.log", "Zero Flasher 1.0 started\n");  // another app with the same names
  CHECK_EQ(adopt_old_name(home.string()), std::string());
  CHECK(fs::exists(home / "ZeroFlasher/backups/a.bin") && !fs::exists(home / "ESP32Flasher"));
  put(".config/zeroflasher/zeroflasher.log", log);
  put(".config/zeroflasher/settings.json", "{\"last_dir\": \"" + (home / "ZeroFlasher/backups").string() + "\"}");
  fs::create_directories(home / "ESP32Flasher");
  CHECK(!adopt_old_name(home.string()).empty());
  CHECK(read_file((home / "ESP32Flasher/backups/a.bin").string(), text, 100) && text == "backup");
  CHECK(read_file((home / ".config/esp32flasher/settings.json").string(), text, 1000) && text.find((home / "ESP32Flasher/backups").string()) != std::string::npos);
  CHECK(!fs::exists(home / "ZeroFlasher") && !fs::exists(home / ".config/zeroflasher"));
  CHECK_EQ(adopt_old_name(home.string()), std::string());  // once
  // Files under both names: nothing is replaced.
  fs::remove_all(home);
  put("ZeroFlasher/a.bin", "old");
  put("ESP32Flasher/a.bin", "new");
  put(".config/zeroflasher/zeroflasher.log", log);
  adopt_old_name(home.string());
  CHECK(read_file((home / "ESP32Flasher/a.bin").string(), text, 100) && text == "new");
  CHECK(read_file((home / "ZeroFlasher/a.bin").string(), text, 100) && text == "old");
  fs::remove_all(home);
}

int main() {
  test_backups();
  test_old_name();
  char tmp[] = "/tmp/esp32flasher-test-XXXXXX";
  dir = mkdtemp(tmp);
  test_image();
  test_plan();
  test_usb();
  fs::remove_all(dir);
  printf("%d checks, %d failed\n", checks, failed);
  return failed != 0;
}
