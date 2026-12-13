#pragma once

#include <memory>
#include <string>

#include "net/http.h"

namespace proxzero::demo {

// A pretend Proxmox VE cluster (two nodes, VMs, containers, storage, backups, snapshots, tasks)
// that answers the API in-process. Used by PROXZERO_DEMO=1, the store screenshots and the tests.
// Hosts: "demo.pve" (no TLS question), "selfsigned.demo" (asks to trust a self-signed certificate).
// Users: any user with password "demo"; "tfa@pve" also asks for a TOTP code (123456).
std::unique_ptr<net::Http> make_demo_server();

// True for the demo hosts' base URLs.
bool is_demo_url(const std::string& base_url);

}  // namespace proxzero::demo
