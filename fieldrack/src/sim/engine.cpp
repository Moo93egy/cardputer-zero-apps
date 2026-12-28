#include "sim/engine.h"

#include <ctime>

#include "core/log.h"
#include "modbus/engines.h"
#include "opcda/engines.h"
#include "opcua/engines.h"
#include "profinet/engines.h"

namespace fieldrack::sim {

int64_t now_ms() {
  timespec t{};
  clock_gettime(CLOCK_MONOTONIC, &t);
  return static_cast<int64_t>(t.tv_sec) * 1000 + t.tv_nsec / 1000000;
}

void EventLog::add(const std::string& text) {
  char stamp[16];
  const time_t t = time(nullptr);
  tm lt{};
  localtime_r(&t, &lt);
  strftime(stamp, sizeof stamp, "%H:%M:%S ", &lt);
  log::info("%s", text.c_str());
  std::lock_guard<std::mutex> l(m_);
  lines_.push_back(stamp + text);
  if (lines_.size() > 300) lines_.pop_front();
  ++count_;
}

std::vector<std::string> EventLog::lines() const {
  std::lock_guard<std::mutex> l(m_);
  return {lines_.begin(), lines_.end()};
}

uint64_t EventLog::count() const {
  std::lock_guard<std::mutex> l(m_);
  return count_;
}

std::unique_ptr<Browser> make_browser(const Profile& p) { return p.role == Role::UaClient ? opcua::make_browser(p) : p.role == Role::DaClient ? opcda::make_browser(p) : nullptr; }

std::unique_ptr<Engine> make_engine(const Profile& p) {
  switch (p.role) {
    case Role::TcpServer:
    case Role::RtuSlave: return modbus::make_slave(p);
    case Role::TcpClient:
    case Role::RtuMaster: return modbus::make_master(p);
    case Role::PnDevice: return profinet::make_device(p);
    case Role::PnController: return profinet::make_controller(p);
    case Role::UaServer: return opcua::make_server(p);
    case Role::UaClient: return opcua::make_client(p);
    case Role::DaServer: return opcda::make_da_server(p);
    case Role::DaClient: return opcda::make_da_client(p);
    case Role::AeClient: return opcda::make_ae_client(p);
    case Role::AeServer: break;
  }
  return nullptr;
}

}  // namespace fieldrack::sim
