#include "helper/files.hpp"

#include "core/error.hpp"
#include "sys/fd.hpp"

#include <fcntl.h>
#include <unistd.h>

#include <cerrno>
#include <system_error>
#include <vector>

namespace cpcoach::helper {
namespace fs = std::filesystem;
namespace {

std::system_error os_error(const std::string& what) { return {errno, std::generic_category(), what}; }

bool loose(const struct stat& info, const System& system) {
    return info.st_uid != system.owner || (info.st_mode & 022) != 0;
}

// Folders from the top down to the parent of `path`, leaving out those above system.prefix.
std::vector<fs::path> folders_to(const System& system, const fs::path& path) {
    std::vector<fs::path> result;
    for (fs::path folder = path.parent_path();; folder = folder.parent_path()) {
        if (folder == system.prefix && !system.prefix.empty()) {
            result.push_back(folder);
            break;
        }
        result.push_back(folder);
        if (folder == folder.parent_path()) break;
    }
    return {result.rbegin(), result.rend()};
}

// Removes the temporary file unless the rename happened.
class Temporary {
public:
    explicit Temporary(const fs::path& folder) : name_((folder / ".cp-coach-XXXXXX").string()) {
        fd_.reset(::mkstemp(name_.data()));
        if (!fd_) throw os_error("mkstemp in " + folder.string());
    }
    ~Temporary() {
        if (!name_.empty()) ::unlink(name_.c_str());
    }
    Temporary(const Temporary&) = delete;
    Temporary& operator=(const Temporary&) = delete;

    int fd() const { return fd_.get(); }
    void rename_to(const fs::path& target) {
        if (::rename(name_.c_str(), target.c_str()) != 0) throw os_error("rename to " + target.string());
        name_.clear();
    }

private:
    std::string name_;
    Fd fd_;
};

}  // namespace

void require_trusted(const System& system, const fs::path& path, bool create) {
    for (const auto& folder : folders_to(system, path)) {
        struct stat info {};
        if (::stat(folder.c_str(), &info) != 0) {
            if (!create) continue;
            if (::mkdir(folder.c_str(), 0755) != 0 || ::stat(folder.c_str(), &info) != 0) throw os_error("mkdir " + folder.string());
        }
        if (!S_ISDIR(info.st_mode) || loose(info, system)) throw UserError("Diretório de políticas inseguro: " + folder.string());
        struct stat link {};
        if (::lstat(folder.c_str(), &link) == 0 && S_ISLNK(link.st_mode)) {
            if (link.st_uid != system.owner) throw UserError("Ligação de políticas insegura: " + folder.string());
            require_trusted(system, fs::canonical(folder) / ".cp-coach-check");
        }
    }
    struct stat info {};
    if (::lstat(path.c_str(), &info) == 0 && (!S_ISREG(info.st_mode) || loose(info, system)))
        throw UserError("Ficheiro de políticas inseguro: " + path.string());
}

void atomic_write(const fs::path& path, std::string_view contents, Ownership owner) {
    Temporary temporary(path.parent_path());
    if (::fchmod(temporary.fd(), owner.mode) != 0) throw os_error("chmod " + path.string());
    if (::fchown(temporary.fd(), owner.uid, owner.gid) != 0) throw os_error("chown " + path.string());
    while (!contents.empty()) {
        const ssize_t count = ::write(temporary.fd(), contents.data(), contents.size());
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) throw os_error("write " + path.string());
        contents.remove_prefix(static_cast<std::size_t>(count));
    }
    if (::fsync(temporary.fd()) != 0) throw os_error("fsync " + path.string());
    temporary.rename_to(path);
}

void trusted_write(const System& system, const fs::path& path, std::string_view contents, mode_t mode) {
    require_trusted(system, path, true);
    atomic_write(path, contents, {mode, system.owner, system.group});
}

std::optional<std::string> read_file(const fs::path& path) {
    const Fd file(::open(path.c_str(), O_RDONLY | O_CLOEXEC));
    if (!file) {
        if (errno == ENOENT) return std::nullopt;
        throw os_error("open " + path.string());
    }
    std::string contents;
    char buffer[65536];
    for (;;) {
        const ssize_t count = ::read(file.get(), buffer, sizeof buffer);
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) throw os_error("read " + path.string());  // never hand back part of a file
        if (count == 0) return contents;
        contents.append(buffer, static_cast<std::size_t>(count));
    }
}

std::optional<Json> read_trusted_json(const System& system, const fs::path& path) {
    require_trusted(system, path);
    const auto text = read_file(path);
    if (!text) return std::nullopt;
    auto value = parse_json(*text);
    if (!value) throw std::runtime_error(path.string() + ": JSON inválido");
    return value;
}

}  // namespace cpcoach::helper
