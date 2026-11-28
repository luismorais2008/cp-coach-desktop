#pragma once

#include "core/json.hpp"
#include "helper/system.hpp"

#include <sys/stat.h>

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace cpcoach::helper {

struct Ownership {
    mode_t mode = 0644;
    uid_t uid = 0;
    gid_t gid = 0;
};

// Throws UserError unless every existing folder on the way to `path`, and
// `path` itself if it exists, belongs to system.owner and is not writable by
// group or others. A symlinked folder must also resolve to such a place.
// With `create`, missing folders are made.
void require_trusted(const System& system, const std::filesystem::path& path, bool create = false);

// Replaces `path` in one step (temporary file in the same folder, fsync, rename).
void atomic_write(const std::filesystem::path& path, std::string_view contents, Ownership owner);
// The same after require_trusted(path, create), owned by system.owner.
void trusted_write(const System& system, const std::filesystem::path& path, std::string_view contents, mode_t mode = 0644);

// Contents of a file; nothing when it does not exist.
std::optional<std::string> read_file(const std::filesystem::path& path);
// JSON of a trusted file; nothing when it does not exist. Throws if it is not JSON.
std::optional<Json> read_trusted_json(const System& system, const std::filesystem::path& path);

}  // namespace cpcoach::helper
