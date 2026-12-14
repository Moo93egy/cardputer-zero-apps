// SPDX-License-Identifier: MIT
// Database editing on the XML document, following what KeePass 2 and KeePassXC write:
// element order inside Entry and Group, History before changes, recycle bin, DeletedObjects.
#include "edit.h"

#include "crypto.h"
#include "state.h"
#include "totp.h"

#include <cstring>
#include <functional>

namespace kdbx {
namespace {

Result fail(Status s, const std::string& msg) { return Result{s, msg}; }

bool is_true(const char* s) { return s && (!std::strcmp(s, "True") || !std::strcmp(s, "true") || !std::strcmp(s, "1")); }

const char* const kStandard[] = {"Title", "UserName", "Password", "URL", "Notes"};

bool is_standard(const std::string& key) {
    for (const char* k : kStandard)
        if (key == k) return true;
    return false;
}

pugi::xml_node file_node(Database& db) { return db.state->doc.child("KeePassFile"); }
pugi::xml_node meta_node(Database& db) { return file_node(db).child("Meta"); }
pugi::xml_node root_group(Database& db) { return file_node(db).child("Root").child("Group"); }

bool same_uuid(pugi::xml_node n, const std::string& hex) { return uuid_hex_of(n.child_value("UUID")) == hex; }

// Finds a group or entry (not history copies) by hex UUID.
pugi::xml_node find_node(pugi::xml_node group, const std::string& hex, const char* kind) {
    if (!std::strcmp(kind, "Group") && same_uuid(group, hex)) return group;
    for (pugi::xml_node c = group.first_child(); c; c = c.next_sibling()) {
        if (!std::strcmp(c.name(), "Entry")) {
            if (!std::strcmp(kind, "Entry") && same_uuid(c, hex)) return c;
        } else if (!std::strcmp(c.name(), "Group")) {
            if (pugi::xml_node f = find_node(c, hex, kind)) return f;
        }
    }
    return {};
}

std::string now_text(Database& db) { return time_text(db.state->major, std::time(nullptr)); }

bool protect_default(Database& db, const std::string& key) {
    pugi::xml_node mp = meta_node(db).child("MemoryProtection");
    const std::string name = key == "UserName" ? "ProtectUserName" : "Protect" + key;
    if (pugi::xml_node n = mp.child(name.c_str())) return is_true(n.child_value());
    return key == "Password";
}

// Inserts `name` before the first child named in `before` (or appends).
pugi::xml_node insert_before_any(pugi::xml_node parent, const char* name, std::initializer_list<const char*> before) {
    for (pugi::xml_node c = parent.first_child(); c; c = c.next_sibling())
        for (const char* b : before)
            if (!std::strcmp(c.name(), b)) return parent.insert_child_before(name, c);
    return parent.append_child(name);
}

void set_value(pugi::xml_node value, const std::string& text, bool is_protected) {
    set_text(value, text);
    value.remove_attribute("WasProtected");
    value.remove_attribute("ProtectInMemory");
    if (is_protected) value.append_attribute("WasProtected") = "True";
}

void set_string(pugi::xml_node entry, const std::string& key, const std::string& value, bool is_protected) {
    pugi::xml_node s;
    for (pugi::xml_node c : entry.children("String"))
        if (key == c.child_value("Key")) {
            s = c;
            break;
        }
    if (!s) {
        s = insert_before_any(entry, "String", {"Binary", "AutoType", "History", "CustomData"});
        set_text(s.append_child("Key"), key);
        s.append_child("Value");
    }
    pugi::xml_node v = s.child("Value");
    if (!v) v = s.append_child("Value");
    set_value(v, value, is_protected);
}

std::string normalize_tags(const std::string& tags) {
    std::string out, cur;
    auto flush = [&] {
        while (!cur.empty() && cur.back() == ' ') cur.pop_back();
        if (!cur.empty()) out += (out.empty() ? "" : ";") + cur;
        cur.clear();
    };
    for (char c : tags) {
        if (c == ';' || c == ',') flush();
        else if (!(cur.empty() && c == ' ')) cur.push_back(c);
    }
    flush();
    return out;
}

void write_fields(Database& db, pugi::xml_node entry, const EntryFields& f) {
    const std::string* std_values[] = {&f.title, &f.username, &f.password, &f.url, &f.notes};
    for (int i = 0; i < 5; ++i) {
        // Keep an existing field's protection; new ones follow the database's memory protection.
        bool prot = protect_default(db, kStandard[i]);
        for (pugi::xml_node c : entry.children("String"))
            if (!std::strcmp(c.child_value("Key"), kStandard[i]))
                prot = is_true(c.child("Value").attribute("WasProtected").value()) || prot;
        set_string(entry, kStandard[i], *std_values[i], prot);
    }
    // Remove custom fields that are no longer present.
    for (pugi::xml_node c = entry.child("String"); c;) {
        pugi::xml_node next = c.next_sibling("String");
        const std::string key = c.child_value("Key");
        bool keep = is_standard(key);
        for (const auto& cf : f.custom)
            if (cf.key == key) keep = true;
        if (!keep) entry.remove_child(c);
        c = next;
    }
    for (const auto& cf : f.custom)
        if (!cf.key.empty() && !is_standard(cf.key)) set_string(entry, cf.key, cf.value, cf.is_protected);

    pugi::xml_node tags = entry.child("Tags");
    if (!tags) tags = insert_before_any(entry, "Tags", {"Times", "String"});
    set_text(tags, normalize_tags(f.tags));

    pugi::xml_node times = entry.child("Times");
    if (!times) times = insert_before_any(entry, "Times", {"String"});
    const std::string now = now_text(db);
    set_child(times, "LastModificationTime", now);
    set_child(times, "LastAccessTime", now);
    set_child(times, "Expires", f.expires ? "True" : "False");
    if (f.expires && f.expiry > 0) set_child(times, "ExpiryTime", time_text(db.state->major, f.expiry));
}

void add_deleted_object(Database& db, const char* uuid_b64_text) {
    pugi::xml_node root = file_node(db).child("Root");
    pugi::xml_node del = root.child("DeletedObjects");
    if (!del) del = root.append_child("DeletedObjects");
    pugi::xml_node d = del.append_child("DeletedObject");
    d.append_child("UUID").text().set(uuid_b64_text);
    d.append_child("DeletionTime").text().set(now_text(db).c_str());
}

void record_deleted_tree(Database& db, pugi::xml_node node) {
    add_deleted_object(db, node.child_value("UUID"));
    if (!std::strcmp(node.name(), "Group"))
        for (pugi::xml_node c = node.first_child(); c; c = c.next_sibling())
            if (!std::strcmp(c.name(), "Entry") || !std::strcmp(c.name(), "Group")) record_deleted_tree(db, c);
}

bool bin_enabled(Database& db) {
    pugi::xml_node n = meta_node(db).child("RecycleBinEnabled");
    return !n || is_true(n.child_value());
}

pugi::xml_node find_bin(Database& db) {
    const std::string hex = uuid_hex_of(meta_node(db).child_value("RecycleBinUUID"));
    if (hex.empty() || hex == std::string(32, '0')) return {};
    return find_node(root_group(db), hex, "Group");
}

pugi::xml_node new_group_node(Database& db, pugi::xml_node parent, const std::string& name, int icon) {
    pugi::xml_node g = parent.append_child("Group");
    g.append_child("UUID").text().set(new_uuid_b64().c_str());
    set_text(g.append_child("Name"), name);
    g.append_child("Notes");
    g.append_child("IconID").text().set(icon);
    set_times(g.append_child("Times"), db.state->major, std::time(nullptr));
    g.append_child("IsExpanded").text().set("True");
    g.append_child("DefaultAutoTypeSequence");
    g.append_child("EnableAutoType").text().set("null");
    g.append_child("EnableSearching").text().set("null");
    g.append_child("LastTopVisibleEntry").text().set("AAAAAAAAAAAAAAAAAAAAAA==");
    return g;
}

pugi::xml_node ensure_bin(Database& db) {
    if (pugi::xml_node b = find_bin(db)) return b;
    pugi::xml_node b = new_group_node(db, root_group(db), "Recycle Bin", 43);
    b.child("EnableAutoType").text().set("false");
    b.child("EnableSearching").text().set("false");
    pugi::xml_node meta = meta_node(db);
    set_child(meta, "RecycleBinUUID", b.child_value("UUID"));
    set_child(meta, "RecycleBinChanged", now_text(db));
    return b;
}

bool is_inside(pugi::xml_node node, pugi::xml_node ancestor) {
    for (pugi::xml_node p = node; p; p = p.parent())
        if (p == ancestor) return true;
    return false;
}

// Moves an entry or group into `target` keeping KeePass's order (entries before groups).
void move_node(Database& db, pugi::xml_node node, pugi::xml_node target) {
    if (!std::strcmp(node.name(), "Entry")) {
        if (pugi::xml_node first_group = target.child("Group")) target.insert_move_before(node, first_group);
        else target.append_move(node);
    } else {
        target.append_move(node);
    }
    pugi::xml_node times = node.child("Times");
    if (!times) times = node.append_child("Times");
    set_child(times, "LocationChanged", now_text(db));
}

Result delete_node(Database& db, pugi::xml_node node, bool* permanent) {
    pugi::xml_node bin = find_bin(db);
    const bool to_bin = bin_enabled(db) && !(bin && is_inside(node, bin));
    if (to_bin) {
        pugi::xml_node b = ensure_bin(db);
        if (node == b) return fail(Status::Corrupt, "cannot move the recycle bin into itself");
        move_node(db, node, b);
    } else {
        record_deleted_tree(db, node);
        if (bin && node == bin) {
            set_child(meta_node(db), "RecycleBinUUID", "AAAAAAAAAAAAAAAAAAAAAA==");
            set_child(meta_node(db), "RecycleBinChanged", now_text(db));
        }
        node.parent().remove_child(node);
    }
    if (permanent) *permanent = !to_bin;
    return rebuild_tree(db);
}

Result need_state(const Database& db) {
    if (!db.state || !db.root) return fail(Status::Io, "the database is not open");
    return {};
}

void wipe_fields(std::vector<Field>& v) {
    for (auto& f : v) {
        wipe_string(f.key);
        wipe_string(f.value);
    }
    v.clear();
}

std::string url_encode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.' ||
            c == '_' || c == '~' || c == '@') {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 15]);
        }
    }
    return out;
}

const Group* find_group_in(const Group& g, const std::string& uuid) {
    if (g.uuid == uuid) return &g;
    for (const auto& sub : g.groups)
        if (const Group* f = find_group_in(*sub, uuid)) return f;
    return nullptr;
}

}  // namespace

EntryFields::~EntryFields() {
    wipe_string(title);
    wipe_string(username);
    wipe_string(password);
    wipe_string(url);
    wipe_string(notes);
    wipe_string(tags);
    wipe_fields(custom);
}

EntryFields fields_of(const Entry& e) {
    EntryFields f;
    f.title = e.title;
    f.username = e.username;
    f.password = e.password;
    f.url = e.url;
    f.notes = e.notes;
    for (const auto& t : e.tags) f.tags += (f.tags.empty() ? "" : ";") + t;
    f.custom = e.custom;
    f.expires = e.expires;
    f.expiry = e.expiry;
    return f;
}

Result add_entry(Database& db, const std::string& group_uuid, const EntryFields& fields, std::string* new_uuid) {
    Result r = need_state(db);
    if (!r.ok()) return r;
    pugi::xml_node group = find_node(root_group(db), group_uuid, "Group");
    if (!group) return fail(Status::Corrupt, "group not found");
    pugi::xml_node e = insert_before_any(group, "Entry", {"Group"});
    const std::string id = new_uuid_b64();
    e.append_child("UUID").text().set(id.c_str());
    e.append_child("IconID").text().set("0");
    e.append_child("ForegroundColor");
    e.append_child("BackgroundColor");
    e.append_child("OverrideURL");
    e.append_child("Tags");
    set_times(e.append_child("Times"), db.state->major, std::time(nullptr));
    pugi::xml_node at = e.append_child("AutoType");
    at.append_child("Enabled").text().set("True");
    at.append_child("DataTransferObfuscation").text().set("0");
    e.append_child("History");
    write_fields(db, e, fields);
    if (new_uuid) *new_uuid = uuid_hex_of(id.c_str());
    return rebuild_tree(db);
}

Result update_entry(Database& db, const std::string& uuid, const EntryFields& fields) {
    Result r = need_state(db);
    if (!r.ok()) return r;
    pugi::xml_node e = find_node(root_group(db), uuid, "Entry");
    if (!e) return fail(Status::Corrupt, "entry not found");

    // Keep the old version in History, as KeePass does.
    pugi::xml_node history = e.child("History");
    if (!history) history = insert_before_any(e, "History", {"CustomData"});
    pugi::xml_node copy = history.append_copy(e);
    copy.remove_child("History");
    int max_items = 10;
    if (pugi::xml_node m = meta_node(db).child("HistoryMaxItems")) max_items = m.text().as_int(10);
    if (max_items >= 0) {
        int count = 0;
        for (pugi::xml_node h : history.children("Entry")) (void)h, ++count;
        while (count > max_items) {
            history.remove_child(history.child("Entry"));
            --count;
        }
    }
    write_fields(db, e, fields);
    return rebuild_tree(db);
}

Result delete_entry(Database& db, const std::string& uuid, bool* permanent) {
    Result r = need_state(db);
    if (!r.ok()) return r;
    pugi::xml_node e = find_node(root_group(db), uuid, "Entry");
    if (!e) return fail(Status::Corrupt, "entry not found");
    return delete_node(db, e, permanent);
}

Result move_entry(Database& db, const std::string& uuid, const std::string& group_uuid) {
    Result r = need_state(db);
    if (!r.ok()) return r;
    pugi::xml_node e = find_node(root_group(db), uuid, "Entry");
    pugi::xml_node g = find_node(root_group(db), group_uuid, "Group");
    if (!e || !g) return fail(Status::Corrupt, "entry or group not found");
    if (e.parent() == g) return {};
    move_node(db, e, g);
    return rebuild_tree(db);
}

Result add_group(Database& db, const std::string& parent_uuid, const std::string& name, std::string* new_uuid) {
    Result r = need_state(db);
    if (!r.ok()) return r;
    pugi::xml_node parent = find_node(root_group(db), parent_uuid, "Group");
    if (!parent) return fail(Status::Corrupt, "group not found");
    pugi::xml_node g = new_group_node(db, parent, name, 48);
    if (new_uuid) *new_uuid = uuid_hex_of(g.child_value("UUID"));
    return rebuild_tree(db);
}

Result rename_group(Database& db, const std::string& uuid, const std::string& name) {
    Result r = need_state(db);
    if (!r.ok()) return r;
    pugi::xml_node g = find_node(root_group(db), uuid, "Group");
    if (!g) return fail(Status::Corrupt, "group not found");
    set_child(g, "Name", name);
    pugi::xml_node times = g.child("Times");
    if (!times) times = g.append_child("Times");
    set_child(times, "LastModificationTime", now_text(db));
    if (g == root_group(db)) {
        set_child(meta_node(db), "DatabaseName", name);
        set_child(meta_node(db), "DatabaseNameChanged", now_text(db));
    }
    return rebuild_tree(db);
}

Result delete_group(Database& db, const std::string& uuid, bool* permanent) {
    Result r = need_state(db);
    if (!r.ok()) return r;
    pugi::xml_node g = find_node(root_group(db), uuid, "Group");
    if (!g) return fail(Status::Corrupt, "group not found");
    if (g == root_group(db)) return fail(Status::Corrupt, "the top group cannot be deleted");
    return delete_node(db, g, permanent);
}

Result empty_recycle_bin(Database& db) {
    Result r = need_state(db);
    if (!r.ok()) return r;
    pugi::xml_node bin = find_bin(db);
    if (!bin) return {};
    for (pugi::xml_node c = bin.first_child(); c;) {
        pugi::xml_node next = c.next_sibling();
        if (!std::strcmp(c.name(), "Entry") || !std::strcmp(c.name(), "Group")) {
            record_deleted_tree(db, c);
            bin.remove_child(c);
        }
        c = next;
    }
    return rebuild_tree(db);
}

const Group* find_group(const Database& db, const std::string& uuid) {
    return db.root ? find_group_in(*db.root, uuid) : nullptr;
}

bool in_recycle_bin(const Group* g) {
    for (; g; g = g->parent)
        if (g->is_recycle_bin) return true;
    return false;
}

bool is_totp_field(const std::string& key) {
    return key == "otp" || key == "TOTP Seed" || key == "TOTP Settings" || key.rfind("TimeOtp-", 0) == 0;
}

std::string otp_uri(const std::string& input, const std::string& issuer, const std::string& account) {
    std::string s;
    for (char c : input)
        if (c != ' ' && c != '\t' && c != '\n' && c != '\r') s.push_back(c);
    if (s.rfind("otpauth://", 0) == 0) {
        totp::Settings t;
        return totp::parse_uri(s, t) ? s : std::string();
    }
    SecureBytes raw;
    if (!crypto::base32_decode(s, raw) || raw.size() < 5) return {};
    std::string secret = crypto::base32_encode(raw.data(), raw.size());
    std::string label = url_encode(issuer.empty() ? "KeeZero" : issuer);
    if (!account.empty()) label += ":" + url_encode(account);
    std::string uri = "otpauth://totp/" + label + "?secret=" + secret + "&period=30&digits=6";
    if (!issuer.empty()) uri += "&issuer=" + url_encode(issuer);
    wipe_string(secret);
    return uri;
}

}  // namespace kdbx
