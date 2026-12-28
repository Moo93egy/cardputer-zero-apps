// The serial monitor: what the board prints, and lines to send to it.
#include <ctime>
#include <deque>

#include "platform/platform.h"
#include "ui/form.h"

namespace esp32flasher::ui {

using namespace esp;

namespace {

constexpr size_t kMaxLines = 600;
constexpr size_t kWidth = 43;            // characters in a row
constexpr size_t kMaxLog = 4u << 20;

class MonitorScreen : public Screen {
 public:
  MonitorScreen(App& app, UsbPort port, bool restart) : Screen(app), header_(root_, app.fonts, "Serial monitor"), list_(root_, app.fonts, 0, 22, 320, 130, 14, true), keys_(root_, app.fonts), port_(std::move(port)) {
    if (app.board) {
      app.board->restart();  // lets go of the port
      port_ = app.board->usb();
    }
    connect(restart);
    if (!serial_.is_open()) note("-- " + error_ + " --");
  }

  bool connect(bool restart) {
    UsbPort now;
    if (!find_again(port_, now)) return error_ = "The board is unplugged", false;
    port_ = now;
    error_ = serial_.open(port_.path, app_.settings.monitor_baud);
    if (!error_.empty()) return false;
    if (restart) reset_to_program(serial_);
    else serial_.set_lines(false, false);
    dirty_ = true;
    return true;
  }

  void tick(uint32_t now) override {
    if (!serial_.is_open()) {
      if (now - retry_ > 700) {
        retry_ = now;
        if (connect(false)) note("-- connected --");
      }
    } else {
      uint8_t b[4096];
      for (int i = 0; i < 4; ++i) {
        const int n = serial_.read_some(b, sizeof b, 0);
        if (n < 0) {
          serial_.close();
          error_ = "The board is unplugged";
          note("-- the port is gone, waiting for it --");
          break;
        }
        if (n == 0) break;
        for (int k = 0; k < n; ++k) take(static_cast<char>(b[k]));
        dirty_ = true;
      }
    }
    if (dirty_ && !paused_ && now - drawn_ > 150) show(now);
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (k.key == Key::Enter) {
      app_.ask("Send to the board", "Text", "", "Sent with a line end (CR LF)", [this](const std::string& t) -> std::string {
        const std::string s = t + "\r\n";
        if (!serial_.is_open() || !serial_.write_all(reinterpret_cast<const uint8_t*>(s.data()), s.size(), 500)) return "The board doesn't take it";
        note("> " + t);
        return "";
      });
      return true;
    }
    if (k.key == Key::Char) {
      switch (std::tolower(static_cast<unsigned char>(k.ch))) {
        case 'p':
        case ' ': paused_ = !paused_; show(app_.now); return true;
        case 'r':
          if (serial_.is_open()) note("-- restart --"), reset_to_program(serial_);
          return true;
        case 'b': speed(); return true;
        case 's': save(); return true;
        default: return true;
      }
    }
    // Moving up stops the scrolling, so the lines can be read.
    if (k.key == Key::Up || k.key == Key::PageUp || k.key == Key::Home || k.key == Key::Left) {
      if (!paused_) paused_ = true, show(app_.now);
    }
    return list_.handle_key(k);
  }

 private:
  void speed() {
    static const std::vector<uint32_t> speeds = {9600, 19200, 38400, 57600, 74880, 115200, 230400, 460800, 921600};
    std::vector<std::string> names;
    int sel = 5;
    for (size_t i = 0; i < speeds.size(); ++i) {
      names.push_back(std::to_string(speeds[i]) + (speeds[i] == 74880 ? "  (ESP8266 boot messages)" : ""));
      if (speeds[i] == app_.settings.monitor_baud) sel = static_cast<int>(i);
    }
    app_.pick("Speed (baud)", names, [this](int i) {
      app_.settings.monitor_baud = speeds[static_cast<size_t>(i)];
      app_.settings.save();
      if (serial_.is_open()) serial_.set_baud(app_.settings.monitor_baud);
      dirty_ = true;
    }, sel);
  }

  void save() {
    app_.choose_volume("Save the log where?", [this](const Volume& v) {
      char stamp[48];
      const std::time_t t = std::time(nullptr);
      std::strftime(stamp, sizeof stamp, "serial_%Y-%m-%d_%H%M%S.txt", std::localtime(&t));
      const std::string e = write_file(v.dir() + "/logs/" + stamp, log_);
      if (!e.empty()) app_.error(e);
      else app_.toast->show("Saved to " + v.label + ": ESP32Flasher/logs/" + stamp, Toast::Kind::Info, 4500);
    });
  }

  // One received character. Colour codes and other terminal commands are left out.
  void take(char c) {
    if (log_.size() >= kMaxLog) log_.erase(0, kMaxLog / 4);
    if (escape_ == 1) {
      escape_ = c == '[' ? 2 : 0;
      return;
    }
    if (escape_ == 2) {
      if (c >= 0x40 && c <= 0x7E) escape_ = 0;
      return;
    }
    if (c == 0x1B) return void(escape_ = 1);
    if (c == '\r') return;
    log_ += c;
    if (c == '\n') return end_line();
    if (c == '\t') c = ' ';
    if (line_.size() >= kWidth) end_line();
    line_ += c >= 32 && c < 127 ? c : '.';
  }

  void end_line() {
    // An erased board says this again and again, without saying what it means.
    const bool empty = !told_ && line_.rfind("invalid header: 0xffffffff", 0) == 0;
    // After a start with the BOOT button, chips on their own USB port can stay in boot mode until the power is cut.
    const bool stuck = line_ == "waiting for download";
    lines_.push_back(line_);
    line_.clear();
    if (stuck) {
      lines_.push_back("-- still in flashing mode: unplug the  --");
      lines_.push_back("-- board and plug it in without BOOT.  --");
    }
    if (empty) {
      told_ = true;
      lines_.push_back("-- the flash is empty: write firmware or --");
      lines_.push_back("-- restore a backup. The board is fine. --");
      show(app_.now);
      paused_ = true;  // else it scrolls away at once
      show(app_.now);
    }
    while (lines_.size() > kMaxLines) lines_.pop_front();
  }

  void note(const std::string& s) {
    if (!line_.empty()) end_line();
    lines_.push_back(s);
    dirty_ = true;
  }

  void show(uint32_t now) {
    drawn_ = now;
    dirty_ = false;
    std::vector<ListView::Row> rows;
    rows.reserve(lines_.size() + 1);
    const auto add = [&](const std::string& s) {
      ListView::Row r{s, ""};
      if (s.rfind("E (", 0) == 0 || s.rfind("Guru", 0) == 0) r.fg = color::kBad;
      else if (s.rfind("W (", 0) == 0) r.fg = color::kWarn;
      else if (s.rfind("-- ", 0) == 0 || s.rfind("> ", 0) == 0) r.fg = color::kInfo;
      rows.push_back(std::move(r));
    };
    for (const auto& s : lines_) add(s);
    if (!line_.empty()) add(line_);
    list_.set_rows(std::move(rows), true);
    if (!paused_) list_.select(list_.size() - 1);
    list_.set_empty_text(serial_.is_open() ? "Waiting for the board to print something" : error_);
    header_.set_hint(std::string(paused_ ? LV_SYMBOL_PAUSE " paused   " : serial_.is_open() ? LV_SYMBOL_PLAY " live   " : "") + std::to_string(app_.settings.monitor_baud) + " baud");
    keys_.set({{"Enter", "send"}, {"P", paused_ ? "go on" : "pause"}, {"R", "restart"}, {"B", "speed"}, {"S", "save"}});
  }

  Header header_;
  ListView list_;
  KeyBar keys_;
  UsbPort port_;
  SerialPort serial_;
  std::string error_, line_, log_;
  std::deque<std::string> lines_;
  int escape_ = 0;
  bool told_ = false;  // that the flash is empty
  bool paused_ = false, dirty_ = true;
  uint32_t drawn_ = 0, retry_ = 0;
};

}  // namespace

std::unique_ptr<Screen> make_monitor_screen(App& app, const UsbPort& port, bool restart) { return std::make_unique<MonitorScreen>(app, port, restart); }

}  // namespace esp32flasher::ui
