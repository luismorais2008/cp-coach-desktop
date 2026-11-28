#include "monitor/data_file.hpp"

#include "helper/files.hpp"

#include <sys/stat.h>
#include <unistd.h>

namespace cpcoach {

std::optional<std::string> DataFile::read() const {
    try {
        return helper::read_file(path_);
    } catch (const std::system_error&) {
        return std::nullopt;
    }
}

void DataFile::replace(std::string_view contents) const {
    struct stat info {};
    const mode_t mode = ::stat(path_.c_str(), &info) == 0 ? info.st_mode & 0777u : 0644u;
    helper::atomic_write(path_, contents, {mode, ::getuid(), ::getgid()});
}

void write_private(const std::filesystem::path& path, std::string_view contents) {
    helper::atomic_write(path, contents, {0600, ::getuid(), ::getgid()});
}

}  // namespace cpcoach
