#pragma once

#include <filesystem>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>

namespace cpcoach {

// cp-tools-data.json: the training data the page saves. The page (through
// the HTTP API) and the sync both replace it, so each holds `mutex` across
// its read-check-write.
class DataFile {
public:
    explicit DataFile(std::filesystem::path path) : path_(std::move(path)) {}

    std::mutex& mutex() { return mutex_; }
    const std::filesystem::path& path() const { return path_; }

    // The whole file; nothing when it does not exist or cannot be read.
    std::optional<std::string> read() const;
    // Replaces the file in one step, so it is never seen half-written.
    void replace(std::string_view contents) const;

private:
    std::filesystem::path path_;
    std::mutex mutex_;
};

// Atomic write of a file only its owner can read, whatever the umask.
void write_private(const std::filesystem::path& path, std::string_view contents);

// The first time this program runs in an app folder it copies the two data
// files, as it found them, to backups/antes-do-cpp/. Later runs leave that
// copy alone. Returns whether a copy was made now.
bool keep_first_run_copy(const std::filesystem::path& root);

}  // namespace cpcoach
