// SPDX-License-Identifier: MIT
// Internal: what an open database keeps so it can be edited and written back.
// Not part of the public API (kdbx.h / edit.h).
#pragma once

#include "kdbx.h"

#include <pugixml.hpp>

#include <cstdint>
#include <ctime>
#include <string>
#include <vector>

namespace kdbx {

struct SaveState {
    // The whole XML document. Protected values are kept as plain text and marked with
    // WasProtected="True"; they are encrypted again when the file is written.
    pugi::xml_document doc;

    uint32_t major = 4;
    uint32_t minor = 0;
    uint8_t cipher_uuid[16] = {};
    uint32_t compression = 1;
    Bytes kdf_params;            // KDBX 4 header field 11, written back unchanged
    Bytes public_custom_data;    // KDBX 4 header field 12 (plugins), written back unchanged
    Bytes transform_seed;        // KDBX 3 AES-KDF seed
    uint64_t transform_rounds = 0;
    SecureBytes transformed_key; // 32 bytes: the result of the KDF, so saving needs no KDF run

    struct Binary {
        uint8_t flags = 0;       // bit 0: protected in memory
        SecureBytes data;
    };
    std::vector<Binary> binaries;  // KDBX 4 attachments (KDBX 3 keeps them in Meta/Binaries)

    ~SaveState();
};

// Makes sure pugixml frees memory through the wiping allocator.
void install_wiping_xml_allocator();

// Rebuilds the Database tree (groups, entries) from state->doc after an edit.
Result rebuild_tree(Database& db);

// Time as stored in this file's format (ISO 8601 for KDBX 3, base64 seconds for KDBX 4).
std::string time_text(uint32_t major, std::time_t t);
// Converts between the 32-character hex UUIDs used by the API and the XML's base64.
std::string uuid_b64(const std::string& hex);
std::string uuid_hex_of(const char* b64);
std::string new_uuid_b64();
// Fills a <Times> element (creation, modification, access, expiry, usage, location) with `now`.
void set_times(pugi::xml_node times, uint32_t major, std::time_t now);
// Sets an element's text; an empty string leaves the element empty (<X/>), as a reader sees it.
void set_text(pugi::xml_node node, const std::string& text);
// Sets or creates the child element `name` of `parent` with `text`.
pugi::xml_node set_child(pugi::xml_node parent, const char* name, const std::string& text);

}  // namespace kdbx
