// One PROFINET device found on the network: its service data, and what can be changed on it.
#include <algorithm>
#include <cctype>
#include <filesystem>
#include <mutex>

#include "platform/platform.h"
#include "profinet/engines.h"
#include "profinet/service.h"
#include "ui/form.h"

namespace fieldrack::ui {

using namespace sim;
using profinet::Service;
using profinet::Station;
using profinet::Visit;

namespace {

std::vector<std::string> split_lines(const std::string& t) {
  std::vector<std::string> out(1);
  for (const char c : t) {
    if (c == '\n') out.emplace_back();
    else if (c != '\r') out.back() += c;
  }
  while (!out.empty() && out.back().empty()) out.pop_back();
  return out;
}

std::string hex(uint32_t v, int digits) {
  char b[16];
  snprintf(b, sizeof b, "%0*X", digits, v);
  return b;
}

class DeviceScreen : public Screen {
 public:
  DeviceScreen(App& app, std::string iface, Station s, std::function<void()> changed, const Profile* into, std::function<void(const Profile&)> use)
      : Screen(app), iface_(std::move(iface)), s_(std::move(s)), changed_(std::move(changed)), into_(into ? *into : Profile{}), use_(std::move(use)), plc_(use_ && into_.role == Role::PnController), header_(root_, app.fonts, ""), list_(root_, app.fonts, 0, kHeaderH + 34, 320, 99, 22), keys_(root_, app.fonts) {
    lv_obj_t* top = make_box(root_, 0, kHeaderH, platform::kScreenW, 33, color::kCard, 0);
    const auto line = [&](int y, uint32_t c) {
      lv_obj_t* l = make_label(top, app.fonts.small, c, "");
      lv_obj_set_size(l, platform::kScreenW - 16, lv_font_get_line_height(app.fonts.small));
      lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_DOTS);
      lv_obj_set_pos(l, 8, y);
      return l;
    };
    where_ = line(2, color::kText);
    state_ = line(17, color::kDim);
    keys_.set({{"Enter", "open"}, {"Esc", "back"}});
    visit_ = std::make_shared<Visit>(iface_, s_);
    refresh();
    if (use_) need([this] { make(plc_); });
    else if (s_.ip && visit_->reachable()) read(nullptr);
  }

  void tick(uint32_t) override {
    if (!busy_) return;
    std::lock_guard<std::mutex> l(progress_->m);
    state(progress_->text);
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (k.key == Key::Enter) {
      if (busy_) return app_.info("One moment, still working"), true;
      const auto run = actions_[static_cast<size_t>(list_.selected())];
      return run(), true;
    }
    return list_.handle_key(k);
  }

 private:
  struct Progress {
    std::mutex m;
    std::string text = "Reading...";
    bool stop = false;
  };

  void state(const std::string& t) {
    if (t != lv_label_get_text(state_)) lv_label_set_text(state_, t.c_str());
  }

  void refresh() {
    header_.set_title(s_.name.empty() ? "(no name)" : s_.name);
    header_.set_hint(s_.type);
    lv_label_set_text(where_, ((s_.ip ? ip_text(s_.ip) : "no IP address") + "   " + net::mac_text(s_.mac) + "   ID " + hex(s_.vendor, 4) + "/" + hex(s_.device, 4)).c_str());
    const auto& id = d_.id;
    state(busy_ ? "Reading..." : id.known ? id.order + "   serial " + id.serial + "   " + id.software : loaded_ ? "The device doesn't tell its order number" : "Service data not read yet");
    std::vector<ListView::Row> rows;
    actions_.clear();
    const auto add = [&](const char* icon, uint32_t c, const std::string& text, const std::string& right, std::function<void()> run, uint32_t right_color = 0) {
      ListView::Row r;
      r.text = text, r.right = right, r.icon = icon, r.icon_color = c, r.right_color = right_color;
      rows.push_back(std::move(r));
      actions_.push_back(std::move(run));
    };
    const auto count = [&](size_t n) { return loaded_ ? std::to_string(n) : std::string(); };
    // What it tells.
    add(LV_SYMBOL_FILE, color::kInfo, "All service data", loaded_ ? "" : "read", [this] {
      need([this] { app_.show_text("Service data", split_lines(profinet::report(s_, d_))); });
    });
    add(LV_SYMBOL_BARS, color::kInfo, "Modules", count(static_cast<size_t>(std::count_if(d_.plugged.begin(), d_.plugged.end(), [](const auto& p) { return !is_port(p); }))), [this] { need([this] { modules(); }); });
    add(LV_SYMBOL_WARNING, d_.problems.empty() ? color::kInfo : color::kWarn, "Diagnosis", !loaded_ ? "" : d_.problems.empty() ? "no problem" : std::to_string(d_.problems.size()),
        [this] { need([this] { list("Diagnosis", d_.problems, d_.log, "Log", "No problem reported"); }); }, d_.problems.empty() ? 0 : color::kWarn);
    add(LV_SYMBOL_SHUFFLE, color::kInfo, "Ports and neighbours", count(d_.ports.size()), [this] { need([this] { ports(); }); });
    add(LV_SYMBOL_EYE_OPEN, color::kInfo, "Read one record", "", [this] { need([this] { record(); }); });
    add(LV_SYMBOL_SAVE, color::kInfo, "Save the service data", "file", [this] { need([this] { save(); }); });
    // Using it.
    add(LV_SYMBOL_DOWNLOAD, color::kAccent, "GSDML file", gsdml_.empty() ? "find" : gsdml_, [this] { find_gsdml(nullptr); });
    if (plc_ || !use_) add(LV_SYMBOL_PLAY, color::kAccent, plc_ ? "Use this device" : "Control it with FieldRack", "", [this] { need([this] { make(true); }); });
    if (!plc_) add(LV_SYMBOL_COPY, color::kAccent, "Make a copy: the Zero acts as it", "", [this] { need([this] { make(false); }); });
    // Changing it.
    add(LV_SYMBOL_CHARGE, color::kWarn, "Flash its LED", "", [this] { send(profinet::flash_led(0), "Its LED flashes for 3 seconds", nullptr); });
    add(LV_SYMBOL_EDIT, color::kWarn, "Station name", s_.name.empty() ? "none" : s_.name, [this] { rename(); });
    add(LV_SYMBOL_EDIT, color::kWarn, "IP address", s_.ip ? ip_text(s_.ip) : "none", [this] { address(); });
    add(LV_SYMBOL_EDIT, color::kWarn, "Tag, location, description", d_.id.tag, [this] { need([this] { identity(); }); });
    add(LV_SYMBOL_REFRESH, color::kBad, "Reset to factory settings", "", [this] { reset(); });
    list_.set_rows(std::move(rows), true);
  }

  std::string who() const { return (s_.name.empty() ? "(no name)" : "\"" + s_.name + "\"") + ", " + net::mac_text(s_.mac); }

  // ---------- reading ----------

  // Runs `then` once the service data is here.
  void need(std::function<void()> then) {
    if (loaded_) return then();
    if (!s_.ip) return plc_ ? give_address(std::move(then)) : app_.error("The device has no IP address yet. Give it one first.");
    if (visit_->reachable()) return read(std::move(then));
    // The controller's own address, when it fits: it is what the port gets at the start anyway.
    uint32_t own = 0;
    if (plc_ && into_.set_ip && parse_ip(into_.ip, own) && own != s_.ip && (own & s_.mask) == (s_.ip & s_.mask)) {
      if (const std::string e = visit_->borrow(own); !e.empty()) return app_.error(e);
      own_ip_ = own;
      return read(std::move(then));
    }
    busy_ = true;
    progress_->text = "Looking for a free address...";
    app_.io->run(alive_, [v = visit_] { return v->free_address(); }, [this, then](uint32_t ip) {
      busy_ = false;
      refresh();
      if (!ip) return app_.error("The port has no address in the device's network, and no free one was found");
      const std::string why = "The Zero needs an address in the network of " + ip_text(s_.ip) + ". Nobody answered for this one. ";
      app_.confirm("Use " + ip_text(ip) + (plc_ ? " as own IP?" : " for now?"), why + (plc_ ? "It becomes the controller's IP address in this configuration." : "It goes away when you leave this page."), [this, ip, then] {
        if (const std::string e = visit_->borrow(ip); !e.empty()) return app_.error(e);
        own_ip_ = ip;
        read(then);
      });
    });
  }

  // Like a PLC does it for a device without an address: until it is switched off.
  void give_address(std::function<void()> then) {
    uint32_t own = 0;
    if (!into_.set_ip || !parse_ip(into_.ip, own)) return app_.error("The device has no IP address yet. Give it one first.");
    const uint32_t mask = ~0u << (32 - into_.prefix);
    busy_ = true;
    progress_->text = "Looking for a free address...";
    app_.io->run(alive_, [port = net::resolve(iface_), own, mask] { return net::free_address(port, own, mask, {own}); }, [this, then, mask](uint32_t ip) {
      busy_ = false;
      refresh();
      if (!ip) return app_.error("No free IP address for the device was found");
      app_.confirm("Give this device " + ip_text(ip) + "?", who() + ". It has no IP address. Nobody answered for this one. It forgets it when it is switched off.", [this, ip, mask, then] {
        send(profinet::set_ip(0, ip, mask, 0, false), "The device has an IP address now", [this, ip, mask, then] {
          s_.ip = ip, s_.mask = mask, moved();
          need(then);
        });
      });
    });
  }

  void read(std::function<void()> then) {
    busy_ = true;
    progress_->text = "Reading...";
    struct Result {
      std::string error;
      Service d;
      std::string gsdml;
    };
    app_.io->run(alive_, [v = visit_, p = progress_, dir = gsdml_dir(), s = s_] {
      Result r;
      r.error = v->read_all(r.d, [p](const std::string& t) {
        std::lock_guard<std::mutex> l(p->m);
        p->text = "Reading: " + t;
        return !p->stop;
      });
      r.gsdml = local_gsdml(s);
      return r;
    }, [this, then](Result r) {
      busy_ = false;
      d_ = std::move(r.d);
      gsdml_ = r.gsdml;
      loaded_ = r.error.empty();
      refresh();
      if (!r.error.empty()) return app_.error(r.error);
      if (then) then();
    });
  }

  void list(const std::string& title, const std::vector<std::string>& a, const std::vector<std::string>& b, const std::string& second, const std::string& none) {
    std::vector<std::string> t = a.empty() ? std::vector<std::string>{none} : a;
    if (!b.empty()) t.push_back(""), t.push_back(second), t.insert(t.end(), b.begin(), b.end());
    for (const auto& m : d_.missing) if (m.rfind(title, 0) == 0 || (!second.empty() && m.rfind(second, 0) == 0)) t.push_back(""), t.push_back(m);
    app_.show_text(title, t, false);
  }

  // The head's network interface and ports have a page of their own.
  static bool is_port(const profinet::Plugged& p) { return p.slot == 0 && p.subslot >= 0x8000; }
  void modules() {
    if (d_.plugged.empty()) return list("Modules", {}, {}, "", "The device doesn't tell its modules");
    std::vector<std::string> names;
    std::vector<profinet::Plugged> shown;
    for (const auto& p : d_.plugged) {
      if (is_port(p)) continue;
      shown.push_back(p);
      std::string n = "Slot " + std::to_string(p.slot) + (p.subslot > 1 ? "." + std::to_string(p.subslot) : "");
      n += p.order.empty() ? "  module " + hex(p.module, 8) : "  " + p.order;
      names.push_back(n);
    }
    app_.pick("Modules: read the inputs of", names, [this, shown](int i) {
      const auto& p = shown[static_cast<size_t>(i)];
      show_record("Inputs, slot " + std::to_string(p.slot), p.slot, p.subslot, 0x8028, true);
    });
  }

  void ports() {
    std::vector<std::string> t;
    for (const auto& p : d_.ports) {
      t.push_back(p.port + ": " + (p.state.empty() ? "?" : p.state));
      t.push_back(p.station.empty() ? "   no neighbour told" : "   to " + p.station + (p.peer_port.empty() ? "" : ", " + p.peer_port));
    }
    list("Neighbours", t, {}, "", "The device doesn't tell its ports");
  }

  void show_record(const std::string& title, uint16_t slot, uint16_t subslot, uint16_t index, bool inputs = false) {
    busy_ = true;
    progress_->text = "Reading...";
    struct Result {
      std::string error;
      Bytes data;
    };
    app_.io->run(alive_, [v = visit_, slot, subslot, index] {
      Result r;
      r.error = v->read(slot, subslot, index, r.data);
      return r;
    }, [this, title, inputs](Result r) {
      busy_ = false;
      refresh();
      Bytes data;
      bool good = false;
      if (inputs && !r.error.empty()) return app_.info("This module gives no input data");
      if (inputs && profinet::parse_inputs(r.data, data, good)) {
        auto lines = split_lines(profinet::hex_lines(data));
        lines.insert(lines.begin(), {std::to_string(data.size()) + (data.size() == 1 ? " byte, " : " bytes, ") + (good ? "good" : "marked as bad"), ""});
        return app_.show_text(title, lines);
      }
      if (!r.error.empty()) return app_.error(r.error);
      app_.show_text(title, r.data.empty() ? std::vector<std::string>{"The record is empty"} : split_lines(profinet::hex_lines(r.data)));
    });
  }

  void record() {
    static const uint16_t known[] = {0xaff0, 0x8028, 0x8029, 0x800c, 0xf000, 0xe000, 0};
    auto form_ptr = std::make_shared<FormScreen*>(nullptr);
    std::vector<Field> f;
    f.push_back(choice_field("what", "Record", {"Identity (I&M0)", "Inputs now", "Outputs now", "Diagnosis", "Plugged modules", "Expected modules", "By its number"}));
    f.push_back(text_field("index", "Number (hex)", "AFF0", "The device's manual lists its records"));
    f.back().visible = [form_ptr] { return (*form_ptr)->choice("what") == 6; };
    f.push_back(text_field("slot", "Slot", "0"));
    f.push_back(text_field("subslot", "Subslot", "1"));
    f.push_back(button_field("ok", "Read"));
    auto form = std::make_unique<FormScreen>(app_, "Read one record", std::vector<Field>{}, nullptr);
    *form_ptr = form.get();
    form->set_fields(std::move(f), [this](FormScreen& form, const std::string&) {
      double slot = 0, sub = 0;
      const auto fits16 = [](double v) { return v >= 0 && v <= 65535 && v == static_cast<int>(v); };
      if (!parse_value(form.value("slot"), slot) || !parse_value(form.value("subslot"), sub) || !fits16(slot) || !fits16(sub)) return form.set_status("Slot and subslot are whole numbers", true);
      unsigned index = known[form.choice("what")];
      char rest = 0;
      if (!index && (sscanf(form.value("index").c_str(), "%x%c", &index, &rest) != 1 || index > 0xffff)) return form.set_status("The number should look like AFF0", true);
      app_.nav->remove(&form);
      show_record("Record " + hex(index, 4), static_cast<uint16_t>(slot), static_cast<uint16_t>(sub), static_cast<uint16_t>(index));
    });
    app_.nav->push(std::move(form));
  }

  void save() {
    std::string n;
    for (const char c : s_.name.empty() ? net::mac_text(s_.mac) : s_.name) n += isalnum(static_cast<unsigned char>(c)) || c == '-' ? c : '_';
    app_.export_file(n + "_service.txt", profinet::report(s_, d_));
  }

  // ---------- the GSDML file ----------

  // A file for this device among those the Zero has. On a worker: it reads them all.
  static std::string local_gsdml(const Station& s) {
    if (s.vendor == profinet::kVendorId && s.device == profinet::kDeviceId)  // another FieldRack
      return write_file(gsdml_dir() + "/" + profinet::own_gsdml_name(), profinet::own_gsdml()).empty() ? profinet::own_gsdml_name() : "";
    std::vector<std::pair<std::string, std::string>> files;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(gsdml_dir(), ec)) files.push_back({e.path().string(), e.path().filename().string()});
    for (const auto& f : find_files(".xml")) files.push_back({f.path, f.name});
    for (const auto& [path, name] : files) {
      std::string text, e;
      profinet::Gsdml g;
      if (!read_file(path, text) || text.find("DeviceIdentity") == std::string::npos || !profinet::parse_gsdml(text, g, e) || !profinet::describes(g, s)) continue;
      const std::string own = gsdml_dir() + "/" + name;
      if (path != own && !write_file(own, text).empty()) continue;
      return name;
    }
    return "";
  }

  // `then` runs when there is one.
  void find_gsdml(std::function<void()> then) {
    if (!gsdml_.empty()) return then ? then() : app_.info("~/FieldRack/gsdml/" + gsdml_);
    busy_ = true;
    progress_->text = "Looking for its GSDML file...";
    const bool reach = s_.ip && visit_->reachable();
    struct Result {
      std::string error, name, saved;
    };
    app_.io->run(alive_, [s = s_, iface = iface_, reach] {
      Result r;
      if (r.name = local_gsdml(s); !r.name.empty()) return r;
      const std::string missing = "The device's GSDML file is missing. Put the maker's file (.xml) in ~/FieldRack or on a USB drive.";
      r.error = missing;
      if (!reach) return r;
      std::string content, e;
      if (const std::string web = profinet::web_gsdml(iface, s.ip, r.name, content); !web.empty()) {
        if (web.find("password") != std::string::npos || web.find("encrypted") != std::string::npos) r.error += " " + web;  // it may be there
        return r;
      }
      profinet::Gsdml g;
      if (content.rfind("PK", 0) == 0) {  // a ZIP archive
        r.error = write_file(home_dir() + "/FieldRack/" + r.name, content);
        r.saved = "Saved from the device: ~/FieldRack/" + r.name + ". Unpack it on a computer.";
        r.name.clear();
      } else if (!profinet::parse_gsdml(content, g, e) || !profinet::describes(g, s)) {
        r.error = "The device's web page has a GSDML file, but for another device";
        r.name.clear();
      } else {
        r.error = write_file(gsdml_dir() + "/" + r.name, content);
        r.saved = "Read from the device: " + r.name;
      }
      return r;
    }, [this, then](Result r) {
      busy_ = false;
      gsdml_ = r.error.empty() ? r.name : "";
      refresh();
      if (!r.error.empty()) return app_.error(r.error);
      if (!r.saved.empty()) app_.info(r.saved);
      if (then && !gsdml_.empty()) then();
      else if (r.saved.empty()) app_.info("~/FieldRack/gsdml/" + gsdml_);
    });
  }

  // A configuration that plays the PLC for this device, or one that plays the device itself. Both with its modules as they are plugged.
  void make(bool plc) {
    if ((s_.role & 3) == 2) return app_.error("This is a controller, not a device");
    if (plc && s_.name.empty()) return app_.error("Give the device a station name first");
    find_gsdml([this, plc] {
      std::string text, e;
      profinet::Gsdml g;
      store::Entry n;
      n.profile = use_ ? into_ : sample(plc ? Role::PnController : Role::PnDevice);
      if (!use_) n.profile.signals.clear();
      const auto before = n.profile.expected.modules;
      if (!read_file(gsdml_dir() + "/" + gsdml_, text) || !profinet::parse_gsdml(text, g, e)) return app_.error("The GSDML file can't be read");
      std::vector<Signal> signals;
      const std::string note = profinet::station_from_plugged(g, d_.plugged, n.profile.expected, signals);
      if (n.profile.expected.modules.empty()) return app_.error(note);
      n.profile.expected.file = gsdml_;
      const auto same = [](const PnModule& a, const PnModule& b) { return a.slot == b.slot && a.ident == b.ident; };
      const auto& now = n.profile.expected.modules;
      // With the modules it had, the signals stay as the person made them.
      if (n.profile.signals.empty() || !std::equal(before.begin(), before.end(), now.begin(), now.end(), same)) n.profile.signals = signals;
      n.profile.iface = iface_;
      if (!plc) return copy(n.profile, note);
      n.profile.peer = s_.name;
      n.profile.peer_ip = ip_text(s_.ip);
      uint32_t own = 0;
      const bool fits = plc_ && n.profile.set_ip && parse_ip(n.profile.ip, own) && own != s_.ip && (own & s_.mask) == (s_.ip & s_.mask);
      if (!fits) {
        n.profile.set_ip = own_ip_ != 0;  // else the port has an address there already
        if (own_ip_) n.profile.ip = ip_text(own_ip_), n.profile.prefix = __builtin_popcount(s_.mask);
      }
      finish(n.profile, note, "Start connects to it.");
    });
  }

  // The device's own part: the same name, address, IDs and modules, with the values its inputs have now.
  void copy(Profile p, const std::string& note) {
    app_.confirm("Make a copy of this device?", "The copy has the same name, IP address and IDs, so a PLC takes the Zero for the original. Unplug the original before you start the copy. For tests on a bench only.", [this, p, note] {
      busy_ = true;
      progress_->text = "Reading its values...";
      app_.io->run(alive_, [v = visit_, p]() mutable {
        v->read_inputs(p.expected, p.signals);
        return p;
      }, [this, note](Profile p) {
        busy_ = false;
        refresh();
        if (!s_.type.empty()) p.expected.product = s_.type;
        if (!d_.id.order.empty()) p.expected.order = d_.id.order;
        p.plugged.clear();
        p.station = s_.name;
        p.set_ip = s_.ip != 0;
        if (s_.ip) p.ip = ip_text(s_.ip), p.prefix = __builtin_popcount(s_.mask);
        if (s_.vendor == profinet::kVendorId && s_.device == profinet::kDeviceId) p.expected = {};  // another FieldRack
        finish(p, note, "The copy is ready. Unplug the original, then press Start.");
      });
    });
  }

  void finish(const Profile& p, const std::string& note, const std::string& next) {
    app_.toast->show(note.empty() ? next : note, note.empty() ? Toast::Kind::Info : Toast::Kind::Warning, 4500);
    if (use_) {
      const auto use = use_;
      app_.nav->remove(this);
      return use(p);
    }
    store::Entry n;
    n.profile = p;
    n.profile.name = store::free_name(s_.name.empty() ? "Copy" : p.role == Role::PnDevice ? s_.name + " copy" : s_.name, store::list());
    if (!app_.save(n)) return;
    app_.nav->push(make_config_screen(app_, n));
  }

  // ---------- changing the device ----------

  void send(const profinet::Dcp& request, const std::string& ok, std::function<void()> then) {
    work([iface = iface_, mac = s_.mac, request] { return profinet::configure(iface, mac, request); }, ok, std::move(then));
  }
  void work(std::function<std::string()> job, const std::string& ok, std::function<void()> then) {
    busy_ = true;
    progress_->text = "Asking the device...";
    app_.io->run(alive_, std::move(job), [this, ok, then](const std::string& e) {
      busy_ = false;
      if (e.empty() && then) then();
      refresh();
      if (!e.empty()) return app_.error(e);
      app_.info(ok);
    });
  }
  // The device has another name or address: the list behind this page is out of date.
  void moved() {
    visit_ = std::make_shared<Visit>(iface_, s_);
    own_ip_ = 0;
    loaded_ = false;
    if (changed_) changed_();
  }

  void rename() {
    app_.ask("Station name", "New name", s_.name, "Small letters, digits, - and .", [this](const std::string& t) -> std::string {
      if (const std::string e = check_station_name(t); !e.empty()) return e;
      app_.confirm("Rename this device to \"" + t + "\"?", who() + ". It keeps the name. A PLC that uses the old name loses it.", [this, t] {
        send(profinet::set_name(0, t, true), "The device is now \"" + t + "\"", [this, t] { s_.name = t, moved(); });
      }, true);
      return "";
    });
  }

  void address() {
    app_.ask("IP address", "New address", s_.ip ? ip_text(s_.ip) + "/" + std::to_string(__builtin_popcount(s_.mask)) : "192.168.0.20/24", "/24 is the subnet mask 255.255.255.0",
             [this](const std::string& t) -> std::string {
      uint32_t ip = 0;
      const size_t slash = t.find('/');
      double prefix = 24;
      if (!parse_ip(t.substr(0, slash), ip) || !ip || (slash != std::string::npos && !parse_value(t.substr(slash + 1), prefix)) || prefix < 1 || prefix > 30)
        return "It should look like 192.168.0.20/24";
      const uint32_t mask = ~0u << (32 - static_cast<int>(prefix));
      app_.confirm("Give this device " + ip_text(ip) + "?", who() + ". It keeps the address. Programs that use the old one lose it.", [this, ip, mask] {
        send(profinet::set_ip(0, ip, mask, 0, true), "The device has the new address", [this, ip, mask] { s_.ip = ip, s_.mask = mask, s_.gateway = 0, moved(); });
      }, true);
      return "";
    });
  }

  void identity() {
    const auto& id = d_.id;
    if (!(id.supported & 0x000e)) return app_.info("This device has no place for a tag or description");
    std::vector<Field> f;
    if (id.supported & 2) {
      f.push_back(text_field("tag", "Tag", id.tag, "What it is called in the plant. 32 characters"));
      f.push_back(text_field("location", "Location", id.location, "22 characters"));
    }
    if (id.supported & 4) f.push_back(text_field("date", "Installed", id.date, "Like 2026-12-26 14:30"));
    if (id.supported & 8) f.push_back(text_field("description", "Description", id.description, "54 characters"));
    f.push_back(button_field("ok", "Write to the device"));
    app_.nav->push(std::make_unique<FormScreen>(app_, "Tag and location", std::move(f), [this](FormScreen& form, const std::string&) {
      profinet::Identity n = d_.id;
      for (const auto& [id, text, most] : {std::tuple<const char*, std::string*, size_t>{"tag", &n.tag, 32}, {"location", &n.location, 22}, {"date", &n.date, 16}, {"description", &n.description, 54}}) {
        if (!form.field(id)) continue;
        *text = form.value(id);
        if (text->size() > most) return form.set_status(form.field(id)->label + ": at most " + std::to_string(most) + " characters", true);
        if (std::any_of(text->begin(), text->end(), [](char c) { return static_cast<unsigned char>(c) < 32 || static_cast<unsigned char>(c) > 126; })) return form.set_status("Plain letters only", true);
      }
      app_.nav->remove(&form);
      app_.confirm("Write these texts to the device?", who() + ". It keeps them. They don't change what it does.", [this, n] {
        work([v = visit_, now = d_.id, n] { return v->write_identity(now, n); }, "Written", [this, n] { d_.id = n; });
      }, true);
    }));
  }

  void reset() {
    app_.confirm("Reset this device?", who() + ". It loses its station name, IP address and stored settings. A machine that uses it stops.", [this] {
      app_.confirm("Really reset it?", "This can't be undone.", [this] {
        work([iface = iface_, mac = s_.mac] { return profinet::factory_reset(iface, mac); }, "The device was reset", [this] {
          s_.name.clear();
          s_.ip = s_.mask = s_.gateway = 0;
          moved();
        });
      }, true);
    }, true);
  }

  std::string iface_;
  Station s_;
  std::function<void()> changed_;
  Profile into_;  // with use_: the configuration that gets the device
  std::function<void(const Profile&)> use_;
  const bool plc_;  // and that configuration controls it
  Header header_;
  ListView list_;
  KeyBar keys_;
  lv_obj_t *where_, *state_;
  std::shared_ptr<Visit> visit_;
  std::shared_ptr<Progress> progress_ = std::make_shared<Progress>();
  std::vector<std::function<void()>> actions_;
  Service d_;
  std::string gsdml_;
  uint32_t own_ip_ = 0;
  bool loaded_ = false, busy_ = false;

 public:
  ~DeviceScreen() override {
    std::lock_guard<std::mutex> l(progress_->m);
    progress_->stop = true;
  }
};

}  // namespace

std::unique_ptr<Screen> make_device_screen(App& app, const std::string& iface, const profinet::Station& s, std::function<void()> changed, const Profile* into, std::function<void(const Profile&)> use) {
  return std::make_unique<DeviceScreen>(app, iface, s, std::move(changed), into, std::move(use));
}

}  // namespace fieldrack::ui
