#pragma once

// Services added on the device. They live in their own file (services.json, next to config.json),
// so the app never rewrites a config.json that someone wrote by hand.
#include <memory>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/http.h"

namespace labdash {

using json = nlohmann::json;

// $LABDASH_SERVICES, else ~/.config/labdash/services.json ($XDG_CONFIG_HOME respected).
std::string services_path();

// The widget objects in services.json (an empty list when the file is missing).
bool load_services(const std::string& path, std::vector<json>& out, std::string& error);
// Writes atomically with mode 0600 (it holds tokens). Creates the folder.
bool save_services(const std::string& path, const std::vector<json>& services, std::string& error);

// "192.168.1.5" -> "https://192.168.1.5:8006". Keeps a scheme or port the user typed.
// default_port 0 adds none.
std::string normalize_url(const std::string& typed, const std::string& default_scheme, int default_port);

// ---- Setup flows: sign in to a service once and get a widget with a token or key. ----

// One field of a setup form. The form screen is built from these.
struct FormField {
  enum class Kind { Text, Secret, Choice };
  std::string key;
  std::string label;
  Kind kind = Kind::Text;
  std::string value;                  // Choice: one of options
  std::vector<std::string> options;   // Choice only
  std::string hint;                   // shown while empty
  std::string only_when;              // "mode=password": shown only when field mode has that value
};

struct EntityInfo {
  std::string id, name, state;
};

struct SetupResult {
  enum class Status { Done, NeedCode, Failed };
  Status status = Status::Failed;
  std::string message;   // the error, the code prompt, or what was found ("2 nodes, 14 guests")
  json widget;           // Done: the widget object to save
  std::vector<EntityInfo> entities;  // Home Assistant: entities to pick favourites from
};

class SetupFlow {
 public:
  virtual ~SetupFlow() = default;
  // The form, prefilled from an existing widget when editing one.
  virtual std::vector<FormField> fields(const json& existing) const = 0;
  // Signs in with the filled form. Blocks (run it on a thread).
  virtual SetupResult start(const std::vector<FormField>& form) = 0;
  // The 2FA code after NeedCode.
  virtual SetupResult submit_code(const std::string& code) = 0;
};

struct ServiceKind {
  std::string type;   // widget type
  std::string title;  // "Proxmox VE"
  std::string blurb;  // one line for the picker
};
const std::vector<ServiceKind>& service_kinds();

// http is used for every request of the flow; it must outlive the flow.
std::unique_ptr<SetupFlow> make_setup_flow(const std::string& type, Http& http);

std::string field_value(const std::vector<FormField>& form, const std::string& key);
// Whether a field is shown with the current values of the others.
bool field_visible(const std::vector<FormField>& form, const FormField& f);

}  // namespace labdash
