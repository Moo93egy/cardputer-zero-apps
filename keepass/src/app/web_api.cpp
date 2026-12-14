// SPDX-License-Identifier: MIT
// Web console API. Runs on the UI thread (WebConsole::process), so it may use the vault freely.
// All answers are JSON except /api/download.
#include "app.h"
#include "edit.h"
#include "totp.h"
#include "web.h"

#include <cstdio>
#include <ctime>
#include <fstream>
#include <iterator>

namespace app {
namespace {

std::string json_str(const std::string& s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '<': out += "\\u003c"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof buf, "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    out += "\"";
    return out;
}

HttpResponse json(int status, const std::string& body) {
    HttpResponse r;
    r.status = status;
    r.body = body;
    r.headers.push_back("Cache-Control: no-store");
    return r;
}

HttpResponse error(int status, const std::string& msg) { return json(status, "{\"error\":" + json_str(msg) + "}"); }

std::string param(const HttpRequest& req, const std::string& name) {
    auto it = req.query.find(name);
    return it == req.query.end() ? std::string() : it->second;
}

std::string tags_text(const std::vector<std::string>& tags) {
    std::string out;
    for (const auto& t : tags) {
        if (!out.empty()) out += "; ";
        out += t;
    }
    return out;
}

std::string base_name(const std::string& path) {
    auto slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

// The TOTP setting shown in the edit form: the "otp" URI, or the first other TOTP field.
std::string otp_value(const kdbx::Entry& e) {
    if (const kdbx::Field* f = e.find("otp")) return f->value;
    for (const auto& f : e.custom)
        if (kdbx::is_totp_field(f.key)) return f.value;
    return {};
}

void add_groups(const kdbx::Group& g, const std::string& parent, int depth, bool in_bin, std::string& out) {
    bool bin = in_bin || g.is_recycle_bin;
    if (out.size() > 1) out += ",";
    out += "{\"id\":" + json_str(g.uuid) + ",\"name\":" + json_str(g.name) + ",\"parent\":" + json_str(parent) +
           ",\"depth\":" + std::to_string(depth) + ",\"bin\":" + (bin ? "true" : "false") +
           ",\"isBin\":" + (g.is_recycle_bin ? "true" : "false") + "}";
    for (const auto& child : g.groups) add_groups(*child, g.uuid, depth + 1, bin, out);
}

void add_entries(const kdbx::Group& g, std::time_t now, std::string& out) {
    for (const auto& e : g.entries) {
        kdbx::totp::Settings ts;
        bool has_totp = kdbx::totp::from_entry(*e, ts);
        if (out.size() > 1) out += ",";
        out += "{\"id\":" + json_str(e->uuid) + ",\"group\":" + json_str(g.uuid) + ",\"title\":" + json_str(e->title) +
               ",\"user\":" + json_str(e->username) + ",\"url\":" + json_str(e->url) +
               ",\"tags\":" + json_str(tags_text(e->tags)) + ",\"totp\":" + (has_totp ? "true" : "false") +
               ",\"modified\":" + std::to_string(static_cast<long long>(e->modified)) +
               ",\"expired\":" + (e->expired(now) ? "true" : "false") + "}";
    }
    for (const auto& child : g.groups) add_entries(*child, now, out);
}

std::string tree_json(const Vault& vault) {
    const kdbx::Database& db = *vault.db();
    std::string groups = "[";
    add_groups(*db.root, "", 0, false, groups);
    groups += "]";
    std::string entries = "[";
    add_entries(*db.root, std::time(nullptr), entries);
    entries += "]";
    return "{\"name\":" + json_str(db.name.empty() ? db.root->name : db.name) +
           ",\"file\":" + json_str(base_name(vault.path())) + ",\"dirty\":" + (vault.dirty() ? "true" : "false") +
           ",\"root\":" + json_str(db.root->uuid) + ",\"groups\":" + groups + ",\"entries\":" + entries + "}";
}

std::string entry_json(const kdbx::Database& db, const kdbx::Entry& e) {
    std::string custom = "[";
    for (const auto& f : e.custom) {
        if (kdbx::is_totp_field(f.key)) continue;
        if (custom.size() > 1) custom += ",";
        custom += "{\"key\":" + json_str(f.key) + ",\"value\":" + json_str(f.value) +
                  ",\"protected\":" + (f.is_protected ? "true" : "false") + "}";
    }
    custom += "]";
    std::string attachments = "[";
    for (const auto& a : e.attachments) {
        if (attachments.size() > 1) attachments += ",";
        attachments += json_str(a);
    }
    attachments += "]";
    kdbx::totp::Settings ts;
    bool has_totp = kdbx::totp::from_entry(e, ts);
    // Field references ({REF:P@I:...}) are resolved for display and copying; the form edits the raw value.
    return "{\"id\":" + json_str(e.uuid) + ",\"group\":" + json_str(e.parent ? e.parent->uuid : "") +
           ",\"title\":" + json_str(e.title) + ",\"user\":" + json_str(e.username) +
           ",\"password\":" + json_str(e.password) + ",\"passwordShown\":" + json_str(db.resolve(e.password)) +
           ",\"userShown\":" + json_str(db.resolve(e.username)) + ",\"url\":" + json_str(e.url) +
           ",\"notes\":" + json_str(e.notes) + ",\"tags\":" + json_str(tags_text(e.tags)) +
           ",\"otp\":" + json_str(otp_value(e)) + ",\"totp\":" + (has_totp ? "true" : "false") +
           ",\"custom\":" + custom + ",\"attachments\":" + attachments +
           ",\"modified\":" + std::to_string(static_cast<long long>(e.modified)) +
           ",\"expires\":" + (e.expires ? "true" : "false") +
           ",\"expiry\":" + std::to_string(static_cast<long long>(e.expiry)) + "}";
}

const char* const kReserved[] = {"Title", "UserName", "Password", "URL", "Notes"};

}  // namespace

HttpResponse WebConsole::api(App& app, HttpRequest& req) {
    Vault& vault = app.vault();
    if (vault.state() != Vault::State::Unlocked || !vault.db()) return error(423, "The vault is locked on the device.");
    if (vault.busy()) return error(503, "The device is busy, try again.");
    const std::string& path = req.path;
    const bool post = req.method == "POST";

    // Applies a change and saves it. Screens on the device notice it through the generation.
    // `body` is the JSON answer on success.
    auto change = [&](const std::function<kdbx::Result(kdbx::Database&)>& fn, const std::string& what,
                      const std::function<std::string()>& body) -> HttpResponse {
        std::string note;
        kdbx::Result r = vault.change(fn, &note);
        if (!r.ok()) return error(409, r.message.empty() ? "The change was not applied." : r.message);
        event("Web: " + what + (note.empty() ? "" : " (" + note + ")"));
        std::string b = body ? body() : "";
        return json(200, "{\"ok\":true,\"note\":" + json_str(note) + b + "}");
    };

    if (path == "/api/tree" && !post) return json(200, tree_json(vault));

    if (path == "/api/entry" && !post) {
        const kdbx::Entry* e = vault.db()->find_entry(param(req, "id"));
        if (!e) return error(404, "This entry no longer exists.");
        return json(200, entry_json(*vault.db(), *e));
    }

    if (path == "/api/totp" && !post) {
        const kdbx::Entry* e = vault.db()->find_entry(param(req, "id"));
        if (!e) return error(404, "This entry no longer exists.");
        kdbx::totp::Settings ts;
        if (!kdbx::totp::from_entry(*e, ts)) return error(404, "This entry has no 2FA key.");
        std::time_t now = std::time(nullptr);
        std::string code = kdbx::totp::code(ts, now);
        if (code.empty()) return error(500, "Could not compute the code.");
        return json(200, "{\"code\":" + json_str(code) + ",\"remaining\":" +
                             std::to_string(kdbx::totp::remaining(ts, now)) + ",\"period\":" +
                             std::to_string(ts.period) + "}");
    }

    if (path == "/api/download" && !post) {
        if (vault.dirty()) {
            std::string note;
            kdbx::Result r = vault.save_now(&note);
            if (!r.ok()) return error(500, "Could not save first: " + r.message);
        }
        std::ifstream in(vault.path(), std::ios::binary);
        if (!in) return error(500, "Could not read the database file.");
        HttpResponse r;
        r.type = "application/octet-stream";
        r.body.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        std::string safe;
        for (char c : base_name(vault.path()))
            safe.push_back((c == '"' || c == '\\' || static_cast<unsigned char>(c) < 0x20) ? '_' : c);
        r.headers.push_back("Content-Disposition: attachment; filename=\"" + safe + "\"");
        r.headers.push_back("Cache-Control: no-store");
        event("Web: database downloaded");
        return r;
    }

    if (!post) return error(404, "Not found.");

    if (path == "/api/entry") {
        const std::string id = param(req, "id");
        const std::string group = param(req, "group");
        const kdbx::Entry* old = id.empty() ? nullptr : vault.db()->find_entry(id);
        if (!id.empty() && !old) return error(404, "This entry no longer exists.");
        if (!old && !kdbx::find_group(*vault.db(), group)) return error(400, "Choose a group.");

        kdbx::EntryFields f;
        if (old) f = kdbx::fields_of(*old);
        f.title = param(req, "title");
        f.username = param(req, "user");
        f.password = param(req, "password");
        f.url = param(req, "url");
        f.notes = param(req, "notes");
        f.tags = param(req, "tags");
        if (f.title.empty()) return error(400, "The title is empty.");

        std::vector<kdbx::Field> totp_fields;
        std::vector<kdbx::Field> custom;
        for (const auto& c : f.custom) (kdbx::is_totp_field(c.key) ? totp_fields : custom).push_back(c);
        // Other fields: the form sends the complete list (without the TOTP fields).
        if (param(req, "custom") == "1") {
            custom.clear();
            for (int i = 0; i < 500; ++i) {
                auto k = req.query.find("ck" + std::to_string(i));
                if (k == req.query.end()) break;
                if (k->second.empty() || kdbx::is_totp_field(k->second)) continue;
                for (const char* r : kReserved)
                    if (k->second == r) return error(400, "\"" + k->second + "\" is a built-in field name.");
                for (const auto& c : custom)
                    if (c.key == k->second) return error(400, "Two fields are called \"" + k->second + "\".");
                kdbx::Field nf;
                nf.key = k->second;
                nf.value = param(req, "cv" + std::to_string(i));
                nf.is_protected = param(req, "cp" + std::to_string(i)) == "1";
                custom.push_back(std::move(nf));
            }
        }
        // 2FA: unchanged keeps the old fields, empty removes them, anything else becomes an "otp" URI.
        const std::string otp = param(req, "otp");
        if (old && otp == otp_value(*old)) {
            for (auto& t : totp_fields) custom.push_back(t);
        } else if (!otp.empty()) {
            std::string uri = kdbx::otp_uri(otp, f.title, f.username);
            if (uri.empty()) return error(400, "The 2FA key is not a valid base32 secret or otpauth:// link.");
            kdbx::Field nf;
            nf.key = "otp";
            nf.value = uri;
            nf.is_protected = true;
            custom.push_back(std::move(nf));
        }
        f.custom = std::move(custom);

        if (!old) {
            std::string new_id;
            return change([&](kdbx::Database& db) { return kdbx::add_entry(db, group, f, &new_id); },
                          "added \"" + f.title + "\"", [&] { return ",\"id\":" + json_str(new_id); });
        }
        const bool move = !group.empty() && old->parent && group != old->parent->uuid;
        if (move && !kdbx::find_group(*vault.db(), group)) return error(400, "That group no longer exists.");
        return change(
            [&](kdbx::Database& db) {
                kdbx::Result r = kdbx::update_entry(db, id, f);
                if (r.ok() && move) r = kdbx::move_entry(db, id, group);
                return r;
            },
            "saved \"" + f.title + "\"", [&] { return ",\"id\":" + json_str(id); });
    }

    if (path == "/api/entry/delete") {
        const std::string id = param(req, "id");
        const kdbx::Entry* e = vault.db()->find_entry(id);
        if (!e) return error(404, "This entry no longer exists.");
        bool permanent = false;
        return change([&](kdbx::Database& db) { return kdbx::delete_entry(db, id, &permanent); },
                      "deleted \"" + e->title + "\"",
                      [&] { return std::string(",\"permanent\":") + (permanent ? "true" : "false"); });
    }

    if (path == "/api/entry/move") {
        const std::string id = param(req, "id");
        const std::string group = param(req, "group");
        const kdbx::Entry* e = vault.db()->find_entry(id);
        if (!e) return error(404, "This entry no longer exists.");
        if (!kdbx::find_group(*vault.db(), group)) return error(400, "That group no longer exists.");
        return change([&](kdbx::Database& db) { return kdbx::move_entry(db, id, group); },
                      "moved \"" + e->title + "\"", nullptr);
    }

    if (path == "/api/group") {
        const std::string id = param(req, "id");
        const std::string name = param(req, "name");
        if (name.empty()) return error(400, "The name is empty.");
        if (id.empty()) {
            const std::string parent = param(req, "parent");
            if (!kdbx::find_group(*vault.db(), parent)) return error(400, "That group no longer exists.");
            std::string new_id;
            return change([&](kdbx::Database& db) { return kdbx::add_group(db, parent, name, &new_id); },
                          "added group \"" + name + "\"", [&] { return ",\"id\":" + json_str(new_id); });
        }
        if (!kdbx::find_group(*vault.db(), id)) return error(404, "That group no longer exists.");
        return change([&](kdbx::Database& db) { return kdbx::rename_group(db, id, name); },
                      "renamed a group to \"" + name + "\"", nullptr);
    }

    if (path == "/api/group/delete") {
        const std::string id = param(req, "id");
        const kdbx::Group* g = kdbx::find_group(*vault.db(), id);
        if (!g) return error(404, "That group no longer exists.");
        bool permanent = false;
        return change([&](kdbx::Database& db) { return kdbx::delete_group(db, id, &permanent); },
                      "deleted group \"" + g->name + "\"",
                      [&] { return std::string(",\"permanent\":") + (permanent ? "true" : "false"); });
    }

    if (path == "/api/bin/empty")
        return change([](kdbx::Database& db) { return kdbx::empty_recycle_bin(db); }, "emptied the recycle bin", nullptr);

    return error(404, "Not found.");
}

}  // namespace app
