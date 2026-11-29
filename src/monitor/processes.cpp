#include "monitor/processes.hpp"

#include "core/agents.hpp"
#include "core/text.hpp"
#include "helper/files.hpp"
#include "sys/fd.hpp"

#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <csignal>
#include <map>
#include <set>
#include <sstream>
#include <system_error>

namespace cpcoach {
namespace {

namespace fs = std::filesystem;
using helper::read_file;

std::optional<pid_t> parse_pid(std::string_view text) {
    pid_t pid = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), pid);
    if (text.empty() || error != std::errc() || end != text.data() + text.size() || pid <= 0) return std::nullopt;
    return pid;
}

std::vector<std::string> words(std::string_view text) {
    std::istringstream stream{std::string(text)};
    std::vector<std::string> result;
    for (std::string word; stream >> word;) result.push_back(std::move(word));
    return result;
}

// NUL-separated strings, as in /proc/<pid>/cmdline and environ.
std::vector<std::string> nul_separated(std::string text) {
    text.erase(text.find_last_not_of('\0') + 1);
    std::vector<std::string> result;
    for (const std::string_view part : split(text, '\0')) result.emplace_back(part);
    if (result.empty()) result.emplace_back();  // a kernel thread has no arguments at all
    return result;
}

// Outcome of reading something that an unprivileged user may be denied.
enum class Access { ok, denied, failed };

Access read_link(const fs::path& path, std::string& target) {
    std::error_code error;
    target = fs::read_symlink(path, error).string();
    if (!error) return Access::ok;
    target.clear();
    return error == std::errc::permission_denied ? Access::denied : Access::failed;
}

}  // namespace

std::string ProcessRecord::command_line() const {
    std::string line;
    for (std::size_t i = 0; i < argv.size(); ++i) line.append(i ? " " : "").append(argv[i]);
    return line.substr(0, 400);
}

ProcessTable::ProcessTable(fs::path root) : ProcessTable(std::move(root), ::getuid(), ::getpid()) {}
ProcessTable::ProcessTable(fs::path root, uid_t uid, pid_t self) : root_(std::move(root)), uid_(uid), self_(self) {}

std::optional<ProcessRecord> ProcessTable::read(pid_t pid) const {
    // A process can exit, or change owner, between any two of the reads below:
    // whatever cannot be read completely is treated as not there.
    try {
        return read_unchecked(pid);
    } catch (const std::exception&) {
        return std::nullopt;
    }
}

std::optional<ProcessRecord> ProcessTable::read_unchecked(pid_t pid) const {
    const fs::path folder = root_ / std::to_string(pid);
    struct stat info {};
    if (pid == self_ || ::stat(folder.c_str(), &info) != 0 || info.st_uid != uid_) return std::nullopt;

    // Every one of the real, effective, saved and filesystem uids must be ours.
    const auto status = read_file(folder / "status");
    if (!status) return std::nullopt;
    bool ours = false;
    for (const std::string_view line : split(*status, '\n')) {
        if (!line.starts_with("Uid:")) continue;
        const auto uids = words(line.substr(4));
        ours = std::ranges::all_of(uids, [&](const std::string& uid) { return uid == std::to_string(uid_); });
        break;
    }
    if (!ours) return std::nullopt;

    // "pid (name) state ppid ... starttime ...": the name may itself hold parentheses.
    const auto stat_line = read_file(folder / "stat");
    if (!stat_line) return std::nullopt;
    const auto close = stat_line->rfind(')');
    if (close == std::string::npos) return std::nullopt;
    const auto fields = words(std::string_view(*stat_line).substr(close + 1));
    if (fields.size() < 20 || fields[0] == "Z") return std::nullopt;
    const auto parent = parse_pid(fields[1]);

    ProcessRecord record;
    record.pid = pid;
    record.parent = parent.value_or(0);
    record.start = fields[19];
    const auto command = read_file(folder / "cmdline");
    if (!command) return std::nullopt;
    record.argv = nul_separated(*command);
    if (read_link(folder / "exe", record.executable) == Access::failed) return std::nullopt;
    try {
        const auto environment = read_file(folder / "environ");
        if (!environment) return std::nullopt;
        for (const std::string& entry : nul_separated(*environment))
            if (entry.starts_with("APPIMAGE=")) {
                record.appimage = entry.substr(9);
                break;
            }
    } catch (const std::system_error& error) {
        if (error.code() != std::errc::permission_denied) throw;  // e.g. a setuid program we started
    }
    return record;
}

std::vector<ProcessRecord> ProcessTable::all() const {
    std::vector<ProcessRecord> records;
    std::error_code error;
    for (const auto& entry : fs::directory_iterator(root_, error))
        if (const auto pid = parse_pid(entry.path().filename().string()))
            if (auto record = read(*pid)) records.push_back(std::move(*record));
    return records;
}

std::optional<TrackedProcess> ProcessTable::agent(pid_t pid) const {
    const auto record = read(pid);
    if (!record) return std::nullopt;
    auto name = match_agent(record->executable, record->argv, record->appimage);
    if (!name) return std::nullopt;
    return TrackedProcess{record->pid, record->start, std::move(*name), record->command_line(), false};
}

std::vector<TrackedProcess> ProcessTable::agents() const {
    std::vector<TrackedProcess> found;
    for (const ProcessRecord& record : all())
        if (auto name = match_agent(record.executable, record.argv, record.appimage))
            found.push_back({record.pid, record.start, std::move(*name), record.command_line(), false});
    return found;
}

std::vector<TrackedProcess> ProcessTable::tree(const TrackedProcess& agent) const {
    std::map<pid_t, ProcessRecord> records;
    for (ProcessRecord& record : all()) records.emplace(record.pid, std::move(record));
    const auto root = records.find(agent.pid);
    if (root == records.end() || root->second.start != agent.start) return {};

    std::set<pid_t> members{agent.pid};
    for (bool grew = true; grew;) {
        grew = false;
        for (const auto& [pid, record] : records)
            if (members.contains(record.parent)) grew |= members.insert(pid).second;
    }
    std::vector<TrackedProcess> result;
    for (const pid_t pid : members)
        if (pid != agent.pid) result.push_back({pid, records[pid].start, agent.agent, records[pid].command_line(), true});
    result.push_back(agent);
    return result;
}

bool ProcessTable::alive(const TrackedProcess& process) const {
    if (process.descendant) {
        const auto record = read(process.pid);
        return record && record->start == process.start;
    }
    const auto current = agent(process.pid);
    return current && current->start == process.start;
}

bool ProcessTable::signal(const TrackedProcess& process, int signal_number) const {
    if (!alive(process)) return false;
    // A pidfd keeps naming this process even if it exits and the pid is reused
    // between the check and the signal.
    const Fd handle(static_cast<int>(::syscall(SYS_pidfd_open, process.pid, 0)));
    if (!handle) {
        if (errno == ESRCH) return false;
        if (errno != ENOSYS) throw std::system_error(errno, std::generic_category());
        if (::kill(process.pid, signal_number) != 0) {
            if (errno == ESRCH) return false;
            throw std::system_error(errno, std::generic_category());
        }
        return true;
    }
    if (!alive(process)) return false;
    if (::syscall(SYS_pidfd_send_signal, handle.get(), signal_number, nullptr, 0) != 0) {
        if (errno == ESRCH) return false;
        throw std::system_error(errno, std::generic_category());
    }
    return true;
}

}  // namespace cpcoach
