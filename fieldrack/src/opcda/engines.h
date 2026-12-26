#pragma once

#include <memory>
#include <string>
#include <vector>

#include "dcom/ndr.h"
#include "sim/browser.h"
#include "sim/engine.h"

// Classic OPC: Data Access (DA) and Alarms & Events (AE), as Windows programs speak it.
namespace fieldrack::opcda {

std::unique_ptr<sim::Engine> make_da_server(const sim::Profile& p);
std::unique_ptr<sim::Engine> make_da_client(const sim::Profile& p);
std::unique_ptr<sim::Engine> make_ae_client(const sim::Profile& p);
std::unique_ptr<sim::Browser> make_browser(const sim::Profile& p);

// The OPC servers that a computer has, asked from its OPCEnum service. Blocking.
struct Program {
  std::string clsid, prog_id, name;
};
std::string programs(const sim::Profile& p, std::vector<Program>& out);  // "" or what is wrong

}  // namespace fieldrack::opcda
