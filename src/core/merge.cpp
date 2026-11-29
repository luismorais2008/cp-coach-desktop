#include "core/merge.hpp"

#include "core/error.hpp"
#include "core/url.hpp"

#include <algorithm>
#include <utility>
#include <array>
#include <ctime>
#include <random>
#include <unordered_map>
#include <vector>

namespace cpcoach {
namespace {

// The field that identifies the records of a list, when every item is an object that has it.
std::optional<std::string_view> record_key(const Json& items) {
    if (!items.is_array() || items.empty()) return std::nullopt;
    if (!std::ranges::all_of(items, [](const Json& item) { return item.is_object(); })) return std::nullopt;
    for (const std::string_view key : {"id", "ts", "key"})
        if (std::ranges::all_of(items, [&](const Json& item) { return find_value(item, key) != nullptr; }))
            return key;
    return std::nullopt;
}

using Index = std::unordered_map<std::string, const Json*>;

Index index_records(const Json* items, std::string_view key) {
    Index index;
    if (!items || !items->is_array()) return index;
    for (const Json& item : *items)
        if (const Json* ident = find_value(item, key)) index[dumps(*ident)] = &item;
    return index;
}

const Json* lookup(const Index& index, const std::string& ident) {
    const auto found = index.find(ident);
    return found == index.end() ? nullptr : found->second;
}

bool unchanged_since(const Json* old, const Json& value) { return old && dumps(*old) == dumps(value); }

Json merge_objects(const Json* base, const Json& ours, const Json& theirs, int& conflicts) {
    const auto old = [&](const std::string& key) -> const Json* {
        if (!base || !base->is_object()) return nullptr;
        const auto found = base->find(key);
        return found == base->end() ? nullptr : &*found;
    };
    Json result = Json::object();
    for (const auto& [key, mine] : ours.items()) {
        if (const auto other = theirs.find(key); other != theirs.end())
            result[key] = merge3(old(key), mine, *other, conflicts);
        else if (!unchanged_since(old(key), mine))  // otherwise they deleted it
            result[key] = mine;
    }
    for (const auto& [key, other] : theirs.items())
        if (!ours.contains(key) && !unchanged_since(old(key), other)) result[key] = other;
    return result;
}

Json merge_records(const Json* base, const Json& ours, const Json& theirs, std::string_view key, int& conflicts) {
    const Index old = index_records(base, key), mine = index_records(&ours, key),
                other = index_records(&theirs, key);
    Json result = Json::array();
    for (const Json& item : ours) {
        const std::string ident = dumps(item.at(std::string(key)));
        if (const Json* theirs_item = lookup(other, ident))
            result.push_back(merge3(lookup(old, ident), item, *theirs_item, conflicts));
        else if (!unchanged_since(lookup(old, ident), item))
            result.push_back(item);
    }
    for (const Json& item : theirs) {
        const std::string ident = dumps(item.at(std::string(key)));
        if (!mine.contains(ident) && !unchanged_since(lookup(old, ident), item)) result.push_back(item);
    }
    // Records identified by a timestamp are kept newest first.
    const auto is_number = [](const Json& item) { return item["ts"].is_number() || item["ts"].is_boolean(); };
    if (key == "ts" && std::ranges::all_of(result, is_number)) {
        const auto when = [](const Json& item) {
            return item["ts"].is_boolean() ? double(item["ts"].get<bool>()) : item["ts"].get<double>();
        };
        std::stable_sort(result.begin(), result.end(),
                         [&](const Json& a, const Json& b) { return when(a) > when(b); });
    }
    return result;
}

Json data_of(std::string_view text) {
    if (text.empty()) return Json::object();
    const auto file = parse_json(text);
    if (!file || !file->is_object() || !file->contains("data") || !(*file)["data"].is_object()) return Json::object();
    return (*file)["data"];
}

std::string utc_now() {
    const std::time_t now = std::time(nullptr);
    std::tm parts{};
    gmtime_r(&now, &parts);
    std::array<char, 32> buffer{};
    std::strftime(buffer.data(), buffer.size(), "%Y-%m-%dT%H:%M:%S.000Z", &parts);
    return buffer.data();
}

bool truthy(const Json* value) {
    if (!value) return false;
    if (value->is_string()) return !value->get_ref<const std::string&>().empty();
    if (value->is_boolean()) return value->get<bool>();
    if (value->is_number()) return value->get<double>() != 0;
    return !value->empty();
}

bool is_text(const Json* value, std::string_view text) {
    return value && value->is_string() && value->get_ref<const std::string&>() == text;
}

}  // namespace

Json merge3(const Json* base, const Json& ours, const Json& theirs, int& conflicts) {
    const std::string text_ours = dumps(ours), text_theirs = dumps(theirs);
    const std::optional<std::string> text_base = base ? std::optional(dumps(*base)) : std::nullopt;
    if (text_ours == text_theirs || text_theirs == text_base) return ours;
    if (text_ours == text_base) return theirs;
    if (ours.is_object() && theirs.is_object()) return merge_objects(base, ours, theirs, conflicts);
    if (ours.is_array() && theirs.is_array()) {
        const auto key_ours = record_key(ours), key_theirs = record_key(theirs);
        const auto key = key_ours ? key_ours : key_theirs;
        if (key && (ours.empty() || key_ours == key) && (theirs.empty() || key_theirs == key))
            return merge_records(base, ours, theirs, *key, conflicts);
    }
    ++conflicts;
    return ours;
}

MergedFile merge_files(std::string_view base_text, std::string_view ours_text, std::string_view theirs_text) {
    const Json base = data_of(base_text), ours = data_of(ours_text), theirs = data_of(theirs_text);
    MergedFile merged;
    Json data = Json::object();
    // Each value is the text of one browser localStorage entry, itself JSON.
    const auto merge_entry = [&](const std::string& key) {
        const Json* mine = find_value(ours, key);
        const Json* other = find_value(theirs, key);
        const Json* old = find_value(base, key);
        if (mine && other) {
            if (*mine == *other || (old && *other == *old)) {
                data[key] = *mine;
            } else if (old && *mine == *old) {
                data[key] = *other;
            } else {
                std::optional<Json> old_value, mine_value, other_value;
                if (mine->is_string()) mine_value = parse_json(mine->get_ref<const std::string&>());
                if (other->is_string()) other_value = parse_json(other->get_ref<const std::string&>());
                if (old && old->is_string()) old_value = parse_json(old->get_ref<const std::string&>());
                if (mine_value && other_value && (!old || old_value)) {
                    data[key] = dumps(merge3(old ? &*old_value : nullptr, *mine_value, *other_value, merged.conflicts));
                } else {
                    ++merged.conflicts;
                    data[key] = *mine;
                }
            }
        } else {
            const Json* value = mine ? mine : other;
            if (!old || !value || *value != *old) data[key] = value ? *value : Json();
        }
    };
    for (const auto& [key, value] : ours.items()) merge_entry(key);
    for (const auto& [key, value] : theirs.items())
        if (!ours.contains(key)) merge_entry(key);
    merged.text = dumps(Json{{"cptools", 1}, {"rev", new_revision()}, {"saved", utc_now()}, {"data", std::move(data)}});
    return merged;
}

std::optional<std::string> file_revision(std::string_view text) {
    if (text.empty()) return std::nullopt;
    const auto file = parse_json(text);
    if (!file) return std::nullopt;
    const Json* rev = find_value(*file, "rev");
    if (!rev || !rev->is_string()) return std::nullopt;
    return rev->get<std::string>();
}

std::string random_hex(std::size_t length) {
    static constexpr std::string_view digits = "0123456789abcdef";
    std::random_device random;
    std::uniform_int_distribution<std::size_t> digit(0, digits.size() - 1);
    std::string text(length, '0');
    std::ranges::generate(text, [&] { return digits[digit(random)]; });
    return text;
}

std::string new_revision() { return random_hex(14); }

Json merge_sessions(const Json& local, const Json& cloud, std::string_view machine, std::string_view machine_id) {
    const auto ident = [](const Json& session) {
        const Json* id = find_value(session, "id");
        return id ? dumps(*id) : std::string("null");
    };
    std::vector<Json> merged;
    std::unordered_map<std::string, std::size_t> position;
    for (Json session : cloud) {
        // Only the computer that ran a session reads its browser history.
        if (!is_text(find_value(session, "machine_id"), machine_id)) session["history_rescans"] = Json::array();
        const auto [where, added] = position.try_emplace(ident(session), merged.size());
        if (added) merged.push_back(std::move(session));
        else merged[where->second] = std::move(session);
    }
    const auto cloud_ids = position;
    for (Json session : local) {
        const std::string id = ident(session);
        if (!cloud_ids.contains(id) && !truthy(find_value(session, "machine_id"))) {
            if (!truthy(find_value(session, "machine"))) session["machine"] = machine;
            session["machine_id"] = machine_id;
        }
        const bool own = is_text(find_value(session, "machine_id"), machine_id);
        const auto [where, added] = position.try_emplace(id, merged.size());
        if (added) merged.push_back(std::move(session));
        else if (own) merged[where->second] = std::move(session);
    }
    const auto start = [](const Json& session) {
        const Json* value = find_value(session, "start");
        return value && value->is_number() ? value->get<double>() : 0.0;
    };
    std::ranges::stable_sort(merged, {}, start);
    return Json(std::move(merged));
}

std::string validate_database_url(std::string_view text) {
    // Pasted text often carries no-break spaces (U+00A0) around it, besides ordinary blanks.
    static constexpr std::string_view blanks = " \t\r\n\v\f", no_break = "\xc2\xa0";
    for (bool trimmed = true; std::exchange(trimmed, false);) {
        if (!text.empty() && blanks.find(text.front()) != std::string_view::npos) text.remove_prefix(1), trimmed = true;
        if (!text.empty() && blanks.find(text.back()) != std::string_view::npos) text.remove_suffix(1), trimmed = true;
        if (text.starts_with(no_break)) text.remove_prefix(no_break.size()), trimmed = true;
        if (text.ends_with(no_break)) text.remove_suffix(no_break.size()), trimmed = true;
    }
    const auto url = parse_url(text);
    const bool remote = url && url->scheme == "https" &&
                        (url->host.ends_with(".firebaseio.com") || url->host.ends_with(".firebasedatabase.app"));
    const bool emulator = url && url->scheme == "http" && (url->host == "127.0.0.1" || url->host == "localhost");
    if (!(remote || emulator) || (url->path != "" && url->path != "/") || !url->query.empty() || !url->username.empty())
        throw UserError("URL da base de dados inválido. Exemplo: "
                        "https://o-teu-projeto-default-rtdb.europe-west1.firebasedatabase.app");
    return url->scheme + "://" + url->netloc;
}

}  // namespace cpcoach
