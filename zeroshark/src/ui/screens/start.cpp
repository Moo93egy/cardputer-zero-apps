// Start page (interface, capture filter, where to save), interface and drive pickers, settings,
// and the filter editor.
#include <cctype>
#include <csignal>
#include <cstdlib>
#include <pwd.h>
#include <unistd.h>

#include "platform/platform.h"
#include "cli/remote.h"
#include "ui/app.h"
#include "ui/form.h"

namespace zeroshark::ui {

namespace {

const char* const kCaptureFilterPresets[] = {
    "tcp port 80 or tcp port 443", "not port 22", "host 192.168.1.1", "udp", "arp or icmp", "dns", "dhcp",
    "not broadcast and not multicast", "tcp[tcpflags] & (tcp-syn|tcp-fin|tcp-rst) != 0",
};

uint32_t iface_dot(const cap::Interface& i) {
  if (i.kind == cap::Interface::Kind::Demo) return color::kInfo;
  if (!i.up) return color::kStopped;
  if (!i.carrier && i.kind != cap::Interface::Kind::Any && i.kind != cap::Interface::Kind::Loopback) return color::kWarn;
  return color::kGood;
}

std::string first_ipv4(const cap::Interface& i) {
  for (const auto& a : i.addresses)
    if (a.find(':') == std::string::npos) return a;
  return i.addresses.empty() ? "" : i.addresses.front();
}

// ---------- start ----------

class StartScreen : public Screen {
 public:
  explicit StartScreen(App& app)
      : Screen(app), header_(root_, app.fonts, "ZeroShark"), list_(root_, app.fonts, 0, 19, 320, 132, 22) {
    header_.set_hint("v" ZEROSHARK_VERSION "  H help");
    status_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_width(status_, platform::kScreenW - 10);
    lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(status_, lv_font_get_line_height(app.fonts.small));
    lv_obj_set_pos(status_, 5, platform::kScreenH - 16);
    lv_obj_t* rule = lv_obj_create(root_);
    lv_obj_remove_style_all(rule);
    lv_obj_set_size(rule, platform::kScreenW, 1);
    lv_obj_set_pos(rule, 0, platform::kScreenH - 18);
    lv_obj_set_style_bg_color(rule, lv_color_hex(color::kBorder), 0);
    lv_obj_set_style_bg_opa(rule, LV_OPA_COVER, 0);
  }

  void on_show() override {
    ifaces_ = cap::list_interfaces();
    if (app_.config.iface.empty()) app_.config.iface = cap::preferred_interface(ifaces_);
    refresh();
  }

  void refresh() {
    const cap::Interface* cur = nullptr;
    for (const auto& i : ifaces_)
      if (i.name == app_.config.iface) cur = &i;
    std::vector<ListView::Row> rows;
    ListView::Row start;
    start.text = app_.capture.running() && !app_.from_file ? "\xE2\x96\xA0  Back to the running capture"
                                                          : "\xE2\x96\xB6  Start capturing on " + app_.config.iface;
    start.bg = color::kStartRow;
    rows.push_back(start);
    ListView::Row iface;
    iface.text = "Interface";
    iface.right = app_.config.iface + (cur ? "  " + cur->kind_label() + (cur->state_label().empty() ? "" : ", " + cur->state_label()) : "  (not found)");
    iface.dot = cur ? iface_dot(*cur) : color::kBad;
    rows.push_back(iface);
    ListView::Row filter;
    filter.text = "Capture filter";
    filter.right = app_.config.capture_filter.empty() ? "none (everything)" : app_.config.capture_filter;
    rows.push_back(filter);
    const cap::Volume v = app_.save_volume();
    ListView::Row save;
    save.text = "Save to";
    save.right = (app_.config.record ? v.label + ", " + cap::human_bytes(v.free) + " free" : "off (memory only)");
    save.dot = app_.config.record ? (v.kind == cap::Volume::Kind::Removable ? color::kAccent : color::kGood) : color::kStopped;
    rows.push_back(save);
    ListView::Row tap;
    tap.text = "Network tap (two ports)";
    if (app_.tap.running()) {
      const auto st = app_.tap.status();
      tap.right = st.a + " \xE2\x86\x94 " + st.b + " running";
      tap.dot = color::kGood;
    } else {
      tap.right = "pass-through capture";
    }
    rows.push_back(tap);
    ListView::Row remote;
    remote.text = "Live view on a PC (Wireshark)";
    remote.right = "over SSH";
    rows.push_back(remote);
    ListView::Row open;
    open.text = "Open a capture file";
    rows.push_back(open);
    ListView::Row settings;
    settings.text = "Settings";
    rows.push_back(settings);
    list_.set_rows(rows, true);
    std::string s;
    if (cur) {
      s = cur->name;
      const std::string ip = first_ipv4(*cur);
      if (!ip.empty()) s += "  " + ip;
      if (!cur->mac.empty()) s += "  " + cur->mac;
      if (cur->kind == cap::Interface::Kind::Demo) s = "Demo: plays sample traffic of a home network";
      if (cur->kind == cap::Interface::Kind::Ethernet && !cur->carrier) s += "  (plug in the cable)";
    }
    lv_label_set_text(status_, s.c_str());
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Enter) {
      activate(list_.selected());
      return true;
    }
    if (k.key == Key::Char) {
      const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(k.ch)));
      if (c == 's' || c == ' ') return activate(0), true;
      if (c == 'i') return activate(1), true;
      if (c == 't') return activate(4), true;
      if (c == 'l') return activate(5), true;
      if (c == 'o') return activate(6), true;
      if (c == 'h' || c == '?') return help(), true;
      if (c == 'r') return on_show(), true;
    }
    if (k.key == Key::Esc) {
      // A scripted stress run (random keys) must not quit here.
      if (++esc_ >= 2 && !std::getenv("ZEROSHARK_SCRIPT")) std::raise(SIGTERM);
      else app_.info(app_.tap.busy()          ? "Press Esc again to stop the tap and quit"
                     : app_.capture.running() ? "Press Esc again to stop the capture and quit"
                                              : "Press Esc again to quit");
      return true;
    }
    esc_ = 0;
    return list_.handle_key(k);
  }

  void help() {
    app_.show_text("Help",
                   {"ZeroShark captures network packets, like",
                    "Wireshark, on the Cardputer Zero.",
                    "",
                    "Start page: Enter picks, S starts.",
                    "Packet list: Enter details, / display",
                    "filter, Tab columns, T statistics,",
                    "W save, Space stop/start, G follow,",
                    "V the conversation as text (Follow).",
                    "T on the start page: network tap. The",
                    "Zero sits between two devices on two",
                    "Ethernet ports and captures both ways.",
                    "Details: Enter folds a layer, Tab hex,",
                    "N / P next and previous packet.",
                    "F X Z C work as arrow keys.",
                    "",
                    "Captures are .pcap files: open them in",
                    "Wireshark on a computer. On the SD card",
                    "they are in ~/Captures, on a USB drive",
                    "in the ZeroShark folder.",
                    "",
                    "Filters use pcap syntax (tcp port 443,",
                    "host 10.0.0.2) and shortcuts like dns,",
                    "http, tls, dhcp, ip.addr==10.0.0.2.",
                    "Display filters also test fields and",
                    "contents: modbus.func_code == 3,",
                    "pn_dcp.name contains \"plc\",",
                    "frame contains \"GET\", opcua.",
                    "",
                    "Industrial: Modbus/TCP, PROFINET (DCP,",
                    "cyclic data, alarms, connect/read/",
                    "write) and OPC UA are decoded.",
                    "",
                    "Wireshark on a PC: Start page > Live",
                    "view on a PC shows the SSH settings.",
                    "",
                    "Unofficial app. Not affiliated with the",
                    "Wireshark Foundation."},
                   false);
  }

  // How to watch the Zero's capture live in Wireshark on a PC (sshdump runs our headless mode).
  void remote_help() {
    std::vector<std::string> ips;
    for (const auto& i : cap::list_interfaces()) {
      if (!i.up || i.kind == cap::Interface::Kind::Loopback || i.kind == cap::Interface::Kind::Demo ||
          i.name == cap::kTapBridge)
        continue;
      for (const auto& a : i.addresses)
        if (a.find(':') == std::string::npos) ips.push_back(a.substr(0, a.find('/')) + " (" + i.name + ")");
    }
    // Demo mode (screenshots, no real network): show what an installed Zero would show.
    const bool demo = app_.config.iface == "demo";
    if (demo) ips = {"192.168.1.42 (eth0)"};
    const char* u = std::getenv("USER");
    const passwd* pw = getpwuid(getuid());
    const std::string user = u && *u ? u : pw ? pw->pw_name : "your user";
    const bool tap = app_.tap.running();
    const std::string iface = tap ? "tap" : app_.config.iface.empty() || app_.config.iface == "demo" ? "eth0" : app_.config.iface;
    std::vector<std::string> l = {
        "Wireshark on a PC can show what the",
        "Zero captures, live, over SSH.",
        "",
        "1 Wireshark: Capture > Options, pick",
        "  SSH remote capture: sshdump, then",
        "  its settings (the cog).",
        "2 Server: the Zero's address, port 22"};
    for (const auto& ip : ips) l.push_back("    " + ip);
    if (ips.empty()) l.push_back("    (no network connection now)");
    l.insert(l.end(), {
        "3 Authentication: user " + user + ",",
        "  its password or an SSH key",
        "4 Capture: command selection Other,",
        "  remote capture command:",
        "",
        demo ? "/usr/share/APPLaunch/bin/zeroshark -i " + iface + " -w -" : cli::remote_command(iface),
        "",
        "5 Start. " + std::string(tap ? "The tap is running: both" : "For the network tap (both"),
        std::string(tap ? "  directions come to the PC." : "  directions) start the tap first, T,"),
        std::string(tap ? "" : "  and use -i tap in the command."),
        "",
        "Other interfaces: -i eth0, -i wlan0.",
        "A capture filter can follow: ... -w -",
        "  tcp port 502",
        "The PC's own SSH session is left out.",
        "Without Wireshark, to a file:",
        "  ssh " + user + "@ZERO '<command>' > x.pcap"});
    app_.show_text("Live view on a PC", l, false);
  }

  void activate(int row) {
    switch (row) {
      case 0:
        if (!(app_.capture.running() && !app_.from_file)) {
          if (!app_.start_capture().empty()) return;
        }
        app_.nav->push(make_capture_screen(app_));
        break;
      case 1: app_.nav->push(make_interfaces_screen(app_)); break;
      case 2: {
        std::vector<std::string> presets(app_.config.recent_filters);
        for (const char* p : kCaptureFilterPresets) presets.emplace_back(p);
        App& app = app_;
        app_.ask_filter(
            "Capture filter", app_.config.capture_filter, presets,
            [](const std::string& f) {
              cap::Filter t;
              std::string err;
              return t.compile(f, 1, err) ? std::string() : err;
            },
            [&app](const std::string& f) {
              app.config.capture_filter = f;
              app.config.remember_filter(f);
              app.save();
            });
        break;
      }
      case 3: app_.nav->push(make_storage_screen(app_)); break;
      case 4: app_.nav->push(make_tap_screen(app_)); break;
      case 5: remote_help(); break;
      case 6: app_.nav->push(make_files_screen(app_)); break;
      case 7: app_.nav->push(make_settings_screen(app_)); break;
      default: break;
    }
  }

 private:
  Header header_;
  ListView list_;
  lv_obj_t* status_;
  std::vector<cap::Interface> ifaces_;
  int esc_ = 0;
};

// ---------- interfaces ----------

class InterfacesScreen : public Screen {
 public:
  explicit InterfacesScreen(App& app)
      : Screen(app), header_(root_, app.fonts, "Interfaces"), list_(root_, app.fonts, 0, 19, 320, 114, 19) {
    header_.set_hint("Enter use  R refresh");
    detail_ = make_label(root_, app.fonts.small, color::kText, "");
    lv_obj_set_width(detail_, platform::kScreenW - 10);
    lv_label_set_long_mode(detail_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(detail_, 5, 136);
    list_.on_change = [this](int) { show_detail(); };
  }
  void on_show() override { load(); }
  void load() {
    ifaces_ = cap::list_interfaces();
    std::vector<ListView::Row> rows;
    int sel = 0;
    for (size_t n = 0; n < ifaces_.size(); ++n) {
      const auto& i = ifaces_[n];
      ListView::Row r;
      r.text = i.name + "   " + i.kind_label();
      r.right = i.state_label();
      r.dot = iface_dot(i);
      r.dim = !i.up;
      if (i.name == app_.config.iface) sel = static_cast<int>(n);
      rows.push_back(r);
    }
    list_.set_rows(rows);
    list_.select(sel);
    show_detail();
  }
  void show_detail() {
    if (ifaces_.empty()) return;
    const auto& i = ifaces_[static_cast<size_t>(list_.selected())];
    std::string s;
    if (!i.description.empty()) s += i.description + "\n";
    if (!i.mac.empty()) s += "MAC " + i.mac + "  ";
    std::string addrs;
    for (size_t n = 0; n < i.addresses.size() && n < 2; ++n) addrs += (n ? "  " : "") + i.addresses[n];
    s += addrs;
    if (s.empty()) s = i.kind == cap::Interface::Kind::Any ? "Every interface at once (Linux cooked capture)" : " ";
    lv_label_set_text(detail_, s.c_str());
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (k.key == Key::Enter && !ifaces_.empty()) {
      app_.config.iface = ifaces_[static_cast<size_t>(list_.selected())].name;
      app_.save();
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Char && (k.ch == 'r' || k.ch == 'R')) return load(), true;
    return list_.handle_key(k);
  }

 private:
  Header header_;
  ListView list_;
  lv_obj_t* detail_;
  std::vector<cap::Interface> ifaces_;
};

// ---------- storage ----------

class StorageScreen : public Screen {
 public:
  explicit StorageScreen(App& app)
      : Screen(app), header_(root_, app.fonts, "Save captures to"), list_(root_, app.fonts, 0, 19, 320, 95, 19) {
    header_.set_hint("Enter use  E eject  R refresh");
    detail_ = make_label(root_, app.fonts.small, color::kText, "");
    lv_obj_set_width(detail_, platform::kScreenW - 10);
    lv_label_set_long_mode(detail_, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_pos(detail_, 5, 118);
    list_.on_change = [this](int) { show_detail(); };
  }
  void on_show() override { load(); }
  void load() {
    vols_ = app_.volumes();
    std::vector<ListView::Row> rows;
    ListView::Row off;
    off.text = "Don't save (memory only)";
    off.dot = color::kStopped;
    rows.push_back(off);
    int sel = app_.config.record ? 1 : 0;
    for (size_t n = 0; n < vols_.size(); ++n) {
      const auto& v = vols_[n];
      ListView::Row r;
      r.text = v.label;
      r.right = v.mount.empty() ? "Enter: mount" : cap::human_bytes(v.free) + " free";
      r.dot = v.mount.empty() ? color::kStopped : v.writable ? color::kGood : color::kWarn;
      if (app_.config.record && !v.device.empty() && v.device == app_.config.save_device) sel = static_cast<int>(n) + 1;
      rows.push_back(r);
    }
    list_.set_rows(rows);
    list_.select(sel);
    show_detail();
  }
  const cap::Volume* current() const {
    const int i = list_.selected() - 1;
    return i >= 0 && i < static_cast<int>(vols_.size()) ? &vols_[static_cast<size_t>(i)] : nullptr;
  }
  void show_detail() {
    const cap::Volume* v = current();
    std::string s;
    if (!v) {
      s = "Packets are only kept in memory. Press W in the packet list to save them later.";
    } else if (v->mount.empty()) {
      s = v->device + " (" + (v->size ? cap::human_bytes(v->size) : std::string("?")) + ") is not mounted. Enter mounts it.";
    } else {
      s = "Folder: " + v->dir() + "\n" + cap::free_space_label(*v) + ", " + v->fstype;
      if (!v->writable) s += "\nRead-only for this user: remount it, or pick the SD card.";
      if (v->fstype == "vfat") s += "  (FAT32: files are split at 4 GB)";
    }
    lv_label_set_text(detail_, s.c_str());
  }
  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (k.key == Key::Enter) {
      const cap::Volume* v = current();
      if (!v) {
        app_.config.record = false;
        app_.save();
        app_.nav->pop();
        return true;
      }
      if (v->mount.empty()) {
        const cap::Volume copy = *v;
        app_.toast->show("Mounting " + copy.device + "...", Toast::Kind::Info, 2000);
        app_.io->run(alive_, [copy] { return cap::mount_volume(copy); }, [this](std::string err) {
          if (!err.empty()) app_.error(err);
          load();
        });
        return true;
      }
      if (!v->writable) {
        app_.error("Can't write to " + v->label + " as this user");
        return true;
      }
      app_.config.record = true;
      app_.config.save_device = v->device;
      if (v->kind == cap::Volume::Kind::Removable && app_.config.rotate_choice == 0 && v->fstype == "vfat") {
        app_.config.rotate_choice = 5;  // FAT32 cannot hold files over 4 GB
      }
      app_.save();
      app_.nav->pop();
      return true;
    }
    if (k.key == Key::Char) {
      const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(k.ch)));
      if (c == 'r') return load(), true;
      if (c == 'e') {
        const cap::Volume* v = current();
        if (!v || v->kind != cap::Volume::Kind::Removable || v->mount.empty()) return true;
        if (app_.capture.running() && app_.capture.status().file.rfind(v->mount, 0) == 0) {
          app_.error("Stop the capture first: it is writing to this drive");
          return true;
        }
        const cap::Volume copy = *v;
        app_.io->run(alive_, [copy] { return cap::eject_volume(copy); }, [this, copy](std::string err) {
          if (!err.empty()) app_.error(err);
          else app_.info(copy.label + " can be unplugged now");
          load();
        });
        return true;
      }
    }
    return list_.handle_key(k);
  }

 private:
  Header header_;
  ListView list_;
  lv_obj_t* detail_;
  std::vector<cap::Volume> vols_;
};

// ---------- filter editor ----------

class FilterScreen : public Screen {
 public:
  FilterScreen(App& app, const std::string& title, const std::string& initial, std::vector<std::string> presets,
               std::function<std::string(const std::string&)> check, std::function<void(const std::string&)> done)
      : Screen(app),
        header_(root_, app.fonts, title),
        field_(root_, app.fonts, 5, 20, 310, "Type a filter. Enter applies, empty clears it."),
        list_(root_, app.fonts, 0, 63, 320, 88, 15, true),
        presets_(std::move(presets)),
        display_(title.rfind("Display", 0) == 0),
        check_(std::move(check)),
        done_(std::move(done)) {
    header_.set_hint("Tab/Up/Down: examples");
    field_.set_text(initial);
    field_.set_focused(true);
    std::vector<ListView::Row> rows;
    for (const auto& p : presets_) {
      ListView::Row r;
      r.text = p;
      rows.push_back(r);
    }
    list_.set_rows(rows);
    list_.set_focused(false);
    list_.set_empty_text("");
    status_ = make_label(root_, app.fonts.small, color::kDim, "");
    lv_obj_set_width(status_, platform::kScreenW - 10);
    lv_label_set_long_mode(status_, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_height(status_, lv_font_get_line_height(app.fonts.small));
    lv_obj_set_pos(status_, 5, platform::kScreenH - 16);
    validate();
  }
  bool wants_text() const override { return true; }

  void validate() {
    const std::string err = check_ ? check_(field_.text()) : "";
    // Wireshark paints the filter bar green when the filter is valid, red when it is not.
    if (field_.text().empty()) {
      lv_label_set_text(status_, "No filter: every packet");
      lv_obj_set_style_text_color(status_, lv_color_hex(color::kDim), 0);
    } else if (err.empty() && display_ && cap::parse_field_filter(field_.text(), field_err_)) {
      lv_label_set_text(status_, "Valid: checks the decoded fields of each packet");
      lv_obj_set_style_text_color(status_, lv_color_hex(color::kGoodText), 0);
    } else if (err.empty()) {
      const std::string bpf = cap::to_bpf(field_.text());
      lv_label_set_text(status_, (bpf == field_.text() ? std::string("Valid filter") : "Valid: " + bpf).c_str());
      lv_obj_set_style_text_color(status_, lv_color_hex(color::kGoodText), 0);
    } else {
      lv_label_set_text(status_, err.c_str());
      lv_obj_set_style_text_color(status_, lv_color_hex(color::kBad), 0);
    }
    ok_ = err.empty();
  }

  bool on_key(const KeyEvent& k) override {
    if (k.key == Key::Esc) return app_.nav->pop(), true;
    if (k.key == Key::Enter) {
      if (!ok_) return true;
      auto done = done_;
      const std::string text = field_.text();
      app_.nav->pop();
      if (done) done(text);
      return true;
    }
    if (k.key == Key::Tab || k.key == Key::Down || k.key == Key::Up) {
      if (presets_.empty()) return true;
      if (!browsing_) {
        browsing_ = true;
        list_.set_focused(true);
        list_.select(k.key == Key::Up ? list_.size() - 1 : 0);
      } else {
        list_.handle_key(k.key == Key::Up ? KeyEvent{Key::Up} : KeyEvent{Key::Down});
      }
      field_.set_text(presets_[static_cast<size_t>(list_.selected())]);
      validate();
      return true;
    }
    if (field_.handle_key(k)) {
      browsing_ = false;
      list_.set_focused(false);
      validate();
      return true;
    }
    return false;
  }

 private:
  Header header_;
  TextField field_;
  ListView list_;
  lv_obj_t* status_;
  std::vector<std::string> presets_;
  bool display_ = false;
  std::string field_err_;
  std::function<std::string(const std::string&)> check_;
  std::function<void(const std::string&)> done_;
  bool ok_ = true;
  bool browsing_ = false;
};

}  // namespace

// ---------- settings ----------

std::unique_ptr<Screen> make_settings_screen(App& app) {
  const store::Config& c = app.config;
  std::vector<Field> fields{
      choice_field("theme", "Theme", {"Light (Wireshark)", "Dark"}, c.theme_choice, "Colours of every screen"),
      toggle_field("promisc", "Promiscuous", c.promiscuous, "Also capture packets for other devices on the link"),
      choice_field("snaplen", "Bytes / packet", {"All (262144)", "1518 (Ethernet)", "256 (headers)", "96 (tiny)"},
                   c.snaplen_choice, "Smaller keeps files small; payloads get cut"),
      choice_field("memory", "Keep in list", {"10 000 packets", "50 000 packets", "100 000 packets", "200 000 packets"},
                   c.memory_choice, "Older packets leave the list (files keep all)"),
      choice_field("rotate", "New file every", {"Never", "10 MB", "50 MB", "100 MB", "500 MB", "1 GB"}, c.rotate_choice,
                   "Long captures: split into several files"),
      choice_field("stop", "Stop after", {"Never", "1 minute", "10 minutes", "1 hour", "1 000 packets", "10 000 packets"},
                   c.stop_choice),
      choice_field("time", "Time column", {"Seconds since start", "Time of day", "Since previous packet"}, c.time_choice),
      toggle_field("autoscroll", "Follow new", c.autoscroll, "Keep the newest packet in view while capturing"),
      button_field("save", "Save"),
  };
  return std::make_unique<FormScreen>(app, "Settings", std::move(fields), [&app](FormScreen& f, const std::string&) {
    store::Config& c = app.config;
    c.promiscuous = f.on("promisc");
    c.snaplen_choice = f.choice("snaplen");
    c.memory_choice = f.choice("memory");
    c.rotate_choice = f.choice("rotate");
    c.stop_choice = f.choice("stop");
    c.time_choice = f.choice("time");
    c.autoscroll = f.on("autoscroll");
    const bool theme_changed = c.theme_choice != f.choice("theme");
    c.theme_choice = f.choice("theme");
    app.packets.set_limit(c.memory_limit());
    app.save();
    if (theme_changed) {
      // Screens take their colours when they are built, so rebuild from the start page.
      app.apply_theme();
      app.nav->reset(make_start_screen(app));
    } else {
      app.nav->pop();
    }
    app.info("Settings saved");
  });
}

std::unique_ptr<Screen> make_start_screen(App& app) { return std::make_unique<StartScreen>(app); }
std::unique_ptr<Screen> make_interfaces_screen(App& app) { return std::make_unique<InterfacesScreen>(app); }
std::unique_ptr<Screen> make_storage_screen(App& app) { return std::make_unique<StorageScreen>(app); }
std::unique_ptr<Screen> make_filter_screen(App& app, const std::string& title, const std::string& initial,
                                           std::vector<std::string> presets,
                                           std::function<std::string(const std::string&)> check,
                                           std::function<void(const std::string&)> done) {
  return std::make_unique<FilterScreen>(app, title, initial, std::move(presets), std::move(check), std::move(done));
}

}  // namespace zeroshark::ui
