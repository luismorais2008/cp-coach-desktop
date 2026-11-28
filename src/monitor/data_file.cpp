#include "monitor/data_file.hpp"

#include "helper/files.hpp"

#include <sys/stat.h>
#include <unistd.h>

#include <fstream>

namespace cpcoach {

namespace {

// The umask without changing it, which no other thread may see happen.
mode_t process_umask() {
    std::ifstream status("/proc/self/status");
    for (std::string line; std::getline(status, line);)
        if (line.starts_with("Umask:")) return static_cast<mode_t>(std::stoul(line.substr(6), nullptr, 8));
    return 077;
}

}  // namespace

std::optional<std::string> DataFile::read() const {
    try {
        return helper::read_file(path_);
    } catch (const std::system_error&) {
        return std::nullopt;
    }
}

void DataFile::replace(std::string_view contents) const {
    struct stat info {};
    const mode_t mode = ::stat(path_.c_str(), &info) == 0 ? info.st_mode & 0777u : 0666u & ~process_umask();
    helper::atomic_write(path_, contents, {mode, ::getuid(), ::getgid()});
}

void write_private(const std::filesystem::path& path, std::string_view contents) {
    helper::atomic_write(path, contents, {0600, ::getuid(), ::getgid()});
}

}  // namespace cpcoach
