#include "helper/helper.hpp"

#include "core/error.hpp"
#include "core/json.hpp"
#include "core/text.hpp"
#include "helper/allowed.hpp"
#include "helper/files.hpp"
#include "helper/firewall.hpp"
#include "helper/hosts.hpp"
#include "helper/policies.hpp"
#include "helper/restriction.hpp"
#include "sys/fd.hpp"
#include "sys/process.hpp"

#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <ostream>
#include <set>
#include <thread>

namespace cpcoach::helper {
namespace {

constexpr std::size_t kRequestLimit = 32768;
constexpr std::size_t kResolvers = 16;

uid_t caller_uid(const Invocation& invocation) {
    const std::string& text = invocation.caller;
    std::uint64_t value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (text.empty() || error != std::errc() || end != text.data() + text.size() || value == 0 || value >= 0xffffffffull)
        throw UserError("UID de origem indisponível; usa sudo ou pkexec como utilizador normal.");
    return static_cast<uid_t>(value);
}

std::optional<Json> read_request(int fd) {
    std::string body;
    std::array<char, 4096> buffer;
    while (!::isatty(fd) && body.size() <= kRequestLimit) {
        const ssize_t count = ::read(fd, buffer.data(), buffer.size());
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) break;
        body.append(buffer.data(), static_cast<std::size_t>(count));
    }
    if (body.size() > kRequestLimit) throw UserError("Lista permitida demasiado longa.");
    if (trim(body).empty()) return std::nullopt;
    auto request = parse_json(body);
    if (!request) throw UserError("Pedido inválido: não é JSON.");
    return request;
}

// Held for the whole change, so that two helpers never edit the system at once.
class ExclusiveLock {
public:
    explicit ExclusiveLock(const System& system) {
        const auto path = system.lock();
        fd_.reset(::open(path.c_str(), O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600));
        struct stat info {};
        if (!fd_ || ::fstat(fd_.get(), &info) != 0 || !S_ISREG(info.st_mode) || info.st_uid != system.owner || (info.st_mode & 022))
            throw UserError("Ficheiro de bloqueio inseguro em " + path.string());
        if (::flock(fd_.get(), LOCK_EX | LOCK_NB) != 0) throw UserError("Outra operação CP Coach está em curso; tente novamente.");
    }

private:
    Fd fd_;
};

std::string read_hosts(const System& system) {
    auto text = read_file(system.hosts());
    if (!text) throw std::runtime_error(system.hosts().string() + " não existe");
    return std::move(*text);
}

bool hosts_blocked(const System& system) { return read_hosts(system).find(hosts_block()) != std::string::npos; }

// ---- strict sessions: only the allowed hosts are reachable ----

std::optional<Json> strict_state(const System& system) {
    auto state = read_trusted_json(system, system.strict_state());
    if (!state || state->is_null()) return std::nullopt;
    return state;
}

void load_firewall(const System& system, uid_t uid, const std::vector<std::string>& allowed,
                   const std::vector<std::string>& addresses, const std::vector<std::string>& unresolved) {
    const Firewall firewall(system);
    firewall.load(uid, addresses);
    const Json state{{"uid", uid}, {"allowed", allowed}, {"addresses", addresses}, {"unresolved", unresolved},
                     {"fingerprint", firewall.fingerprint()}};
    trusted_write(system, system.strict_state(), dumps(state), 0600);
}

// Resolves the allowed hosts (a few at a time, DNS is slow) and reloads the firewall with their addresses.
void refresh_firewall(const System& system, uid_t uid, const std::vector<std::string>& allowed) {
    std::set<std::string> names;
    for (const std::string_view host : allowed) names.emplace(host.starts_with("*.") ? host.substr(2) : host);
    const std::vector<std::string> hosts(names.begin(), names.end());
    std::vector<std::vector<std::string>> found(hosts.size());
    {
        std::atomic<std::size_t> next{0};
        std::vector<std::jthread> workers;
        for (std::size_t i = 0; i < std::min(kResolvers, hosts.size()); ++i)
            workers.emplace_back([&] {
                for (std::size_t at; (at = next++) < hosts.size();) found[at] = system.resolve(hosts[at]);
            });
    }
    std::set<std::string> addresses;
    std::vector<std::string> unresolved;
    for (std::size_t i = 0; i < hosts.size(); ++i) {
        if (found[i].empty()) unresolved.push_back(hosts[i]);
        addresses.insert(found[i].begin(), found[i].end());
    }
    load_firewall(system, uid, allowed, {addresses.begin(), addresses.end()}, unresolved);
}

Json strict_status(const System& system, uid_t uid) {
    const auto state = strict_state(system);
    const bool ours = state && state->at("uid") == uid;
    const Firewall firewall(system);
    const bool nft = ours && firewall.exists() && state->at("fingerprint") == Json(firewall.fingerprint());
    const auto allowed = ours ? validate_allowed(state->at("allowed")) : std::vector<std::string>();
    const bool hosts = hosts_blocked(system);
    const bool policies = !allowed.empty() && policies_active(system, allowed);

    std::string reason = nft ? "" : "Firewall nftables ausente ou alterada.";
    if (!hosts || !policies) reason += " Hosts ou políticas ausentes.";
    if (const Json* unresolved = state ? find_value(*state, "unresolved") : nullptr; unresolved && !unresolved->empty()) {
        reason += " Sem DNS para: ";
        for (std::size_t i = 0; i < unresolved->size(); ++i) reason += (i ? ", " : "") + (*unresolved)[i].get<std::string>();
    }
    return Json{{"active", nft && hosts && policies}, {"nft", nft}, {"hosts", hosts}, {"policies", policies},
                {"allowed", allowed},                 {"uid", uid}, {"reason", trim(reason)}};
}

void remove_firewall(const System& system) {
    Firewall(system).remove();
    require_trusted(system, system.strict_state());
    std::filesystem::remove(system.strict_state());
}

// Prints "changed" whenever the nftables rules of CP Coach are touched, until
// the caller closes or writes to our input. Runs for the whole strict session.
void watch_firewall(const System& system, const Invocation& invocation, std::ostream& out) {
    const auto state = recorded_restriction(system);
    if (!state || state->at("uid") != caller_uid(invocation) || state->at("strict") != true) return;
    ChildProcess monitor({system.nft.string(), "monitor", "ruleset"});
    std::string pending;
    std::array<char, 4096> buffer;
    while (monitor.running()) {
        std::array<pollfd, 2> fds{{{invocation.input, POLLIN, 0}, {monitor.stdout_fd(), POLLIN, 0}}};
        if (::poll(fds.data(), fds.size(), 1000) <= 0) continue;
        if (fds[0].revents) return;
        if (!fds[1].revents) continue;
        const ssize_t count = ::read(monitor.stdout_fd(), buffer.data(), buffer.size());
        if (count <= 0) return;
        pending.append(buffer.data(), static_cast<std::size_t>(count));
        for (std::size_t end; (end = pending.find('\n')) != std::string::npos; pending.erase(0, end + 1))
            if (std::string_view(pending).substr(0, end).find("cp_coach") != std::string_view::npos) out << "changed" << std::endl;
    }
}

// ---- /etc/hosts ----

// /etc/hosts as it is now. Read before anything is changed, so that a file that
// cannot be rewritten stops a verb that applies a block while the system is still untouched.
struct HostsFile {
    std::string contents;
    Ownership owner;
};

HostsFile open_hosts(const System& system) {
    const auto path = system.hosts();
    struct stat info {};
    if (::lstat(path.c_str(), &info) != 0 || !S_ISREG(info.st_mode)) throw UserError(path.string() + " não é um ficheiro regular");
    return {read_hosts(system), {info.st_mode & 07777u, info.st_uid, info.st_gid}};
}

void rewrite_hosts(const System& system, const HostsFile& original, bool block, std::string_view extra) {
    std::string body = without_block(original.contents);
    if (block) {
        body.erase(body.find_last_not_of('\n') + 1);
        body.append("\n").append(hosts_block()).append(extra);
    }
    atomic_write(system.hosts(), body, original.owner);
}

}  // namespace

std::vector<std::string> resolve_host(const std::string& host) {
    addrinfo hints{};
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* list = nullptr;
    if (::getaddrinfo(host.c_str(), nullptr, &hints, &list) != 0) return {};
    const std::unique_ptr<addrinfo, decltype(&::freeaddrinfo)> owner(list, ::freeaddrinfo);
    std::set<std::string> addresses;
    for (const addrinfo* item = list; item; item = item->ai_next) {
        std::array<char, NI_MAXHOST> text{};
        if (::getnameinfo(item->ai_addr, item->ai_addrlen, text.data(), text.size(), nullptr, 0, NI_NUMERICHOST) == 0)
            addresses.emplace(text.data());
    }
    return {addresses.begin(), addresses.end()};
}

double unix_time() {
    return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
}

void run(const System& system, const Invocation& invocation, std::ostream& out) {
    static constexpr std::array<std::string_view, 10> verbs{"apply", "apply-strict", "refresh", "remove", "finish",
                                                           "interrupt", "journal", "watch", "status", "strict-status"};
    const std::string_view verb = invocation.verb;
    if (std::ranges::find(verbs, verb) == verbs.end()) throw UserError(std::string(kUsage));
    const auto answer = [&](const Json& value) { out << dumps(value) << std::endl; };

    if (verb == "status") {  // the only verb that works without privileges
        const bool hosts = hosts_blocked(system), policies = policies_active(system);
        return answer(Json{{"active", hosts && policies}, {"hosts", hosts}, {"policies", policies}});
    }
    if (::geteuid() != system.owner) throw UserError("São necessários privilégios de administrador");
    if (verb == "journal") return answer(journal_for(system, caller_uid(invocation)));
    if (verb == "watch") return watch_firewall(system, invocation, out);
    if (verb == "strict-status") return answer(strict_status(system, caller_uid(invocation)));

    const bool applying = verb == "apply" || verb == "apply-strict", strict = verb == "apply-strict";
    const bool ending = verb == "finish" || verb == "interrupt";
    const std::optional<Json> request = applying || ending ? read_request(invocation.input) : std::nullopt;
    const Json* fields = request && request->is_object() ? &*request : nullptr;
    std::vector<std::string> allowed;
    if (strict) allowed = validate_allowed(fields ? fields->value("allowed", Json()) : request.value_or(Json()));
    const uid_t uid = applying || verb == "refresh" ? caller_uid(invocation) : 0;

    const ExclusiveLock lock(system);
    if (applying) {
        record_restriction(system, uid, fields ? fields->value("restriction", Json()) : Json(), strict);
    } else if (ending) {
        if (!fields || !is_session_id(fields->value("id", Json()))) throw UserError("Identificador de sessão inválido.");
        const bool interrupted = verb == "interrupt";
        end_restriction(system, interrupted ? Ending::interrupted : Ending::normal,
                        interrupted ? "monitor gap or missing block" : "normal end", (*fields)["id"].get<std::string>(),
                        caller_uid(invocation));
    } else if (verb == "remove") {
        end_restriction(system, Ending::forced, "helper remove");
    } else {  // refresh
        const auto state = strict_state(system);
        if (!state || state->at("uid") != uid) throw UserError("Nenhuma firewall deste utilizador para atualizar.");
        refresh_firewall(system, uid, validate_allowed(state->at("allowed")));
        return answer(strict_status(system, uid));
    }

    std::optional<HostsFile> opened;
    try {
        opened = open_hosts(system);
    } catch (const UserError&) {
        if (applying) throw;
        // Ending a restriction: lift the firewall and the browser policies even though
        // the hosts file is left alone, and still report that it could not be handled.
        remove_firewall(system);
        restore_policies(system);
        throw;
    }
    const HostsFile& hosts = *opened;
    if (!strict) remove_firewall(system);
    const std::string noai = verb == "apply" ? noai_block(system) : std::string();
    if (applying)
        apply_policies(system, strict ? std::optional(allowed) : std::nullopt);
    else
        restore_policies(system);
    rewrite_hosts(system, hosts, applying, noai);
    if (!strict) return answer(Json{{"active", verb == "apply"}});
    load_firewall(system, uid, allowed, {}, {});  // block first, then open the hosts as they resolve
    refresh_firewall(system, uid, allowed);
    answer(strict_status(system, uid));
}

}  // namespace cpcoach::helper
