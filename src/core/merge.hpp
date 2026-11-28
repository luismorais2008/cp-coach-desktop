#pragma once

#include "core/json.hpp"

#include <optional>
#include <string>
#include <string_view>

// Three-way merges used by the sync: the training data file and the list of finished sessions.
namespace cpcoach {

// Merges two edits of the value `base` (null pointer: there was no common version).
// Objects merge key by key and lists of records by their "id", "ts" or "key".
// When both sides changed the same plain value, `ours` wins and `conflicts` is incremented.
// Same rules as merge3 in cp-tools.html.
Json merge3(const Json* base, const Json& ours, const Json& theirs, int& conflicts);

struct MergedFile {
    std::string text;
    int conflicts = 0;
};

// Three-way merge of cp-tools-data.json texts. The result gets a new revision.
MergedFile merge_files(std::string_view base, std::string_view ours, std::string_view theirs);

// The "rev" of a cp-tools-data.json text, if it has one.
std::optional<std::string> file_revision(std::string_view text);

// `length` random hexadecimal digits; 32 of them identify a session or a computer.
std::string random_hex(std::size_t length);

// A fresh revision identifier: 14 random hexadecimal digits.
std::string new_revision();

// Union of two lists of finished sessions by id, ordered by start time.
// The copy from the computer that ran a session wins, and only that computer
// keeps the pending browser-history rescans of the session.
Json merge_sessions(const Json& local, const Json& cloud, std::string_view machine, std::string_view machine_id);

// Normalised "scheme://host[:port]" of a Firebase Realtime Database URL.
// Throws UserError when it is not one (a local emulator over http is accepted).
std::string validate_database_url(std::string_view url);

}  // namespace cpcoach
