#pragma once

#include <string>

namespace zeroshark::cli {

// True when the command line asks for the headless capture (any argument at all).
bool wanted(int argc, char** argv);

// Headless capture for Wireshark on a PC (sshdump's "remote capture command"): writes a pcap
// stream to stdout, like "tcpdump -U -i IFACE -w -". Accepts tcpdump's options:
//   zeroshark -i IFACE -w - [-U] [-p] [-s SNAPLEN] [-c COUNT] [filter words...]
//   zeroshark -i tap -w -      the running network tap (both directions)
//   zeroshark -D               list the interfaces
int run(int argc, char** argv);

// The command to type into Wireshark, for this binary and `iface`.
std::string remote_command(const std::string& iface);

}  // namespace zeroshark::cli
