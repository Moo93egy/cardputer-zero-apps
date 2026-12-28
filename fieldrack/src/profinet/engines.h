#pragma once

#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "profinet/wire.h"
#include "sim/engine.h"

namespace fieldrack::profinet {

// The identity FieldRack uses on the wire: a development value, not an ID assigned by PI.
constexpr uint16_t kVendorId = 0xFFFF, kDeviceId = 0x0F1D;
constexpr const char* kProduct = "FieldRack simulator";

std::unique_ptr<sim::Engine> make_device(const sim::Profile& p);
std::unique_ptr<sim::Engine> make_controller(const sim::Profile& p);

// One question over DCP, outside a running role. They block, so call them on a worker.
std::string discover(const std::string& iface, std::vector<Station>& found);
// Sends a Set request to one station and waits for its answer.
std::string configure(const std::string& iface, const Mac& to, Dcp request);

}  // namespace fieldrack::profinet
