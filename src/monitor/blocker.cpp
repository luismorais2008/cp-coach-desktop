#include "monitor/blocker.hpp"

#include "core/domains.hpp"
#include "core/error.hpp"
#include "core/merge.hpp"
#include "core/text.hpp"
#include "core/url.hpp"
#include "helper/allowed.hpp"
#include "helper/files.hpp"
#include "helper/hosts.hpp"
#include "helper/policies.hpp"
#include "monitor/watcher.hpp"
#include "sys/sqlite.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <ctime>

namespace cpcoach {
namespace {

namespace fs = std::filesystem;
using namespace std::chrono_literals;

constexpr std::string_view kFreeMode = "practice-ai";  // the only mode in which AI is allowed

Json default_allowed_hosts() {
    Json hosts = Json::array();
    for (const std::string_view host : domains::default_allowed()) hosts.push_back(host);
    return validate_allowed(hosts);
}

std::string text_of(const Json& object, std::string_view key, std::string_view fallback = {}) {
    const Json* value = find_value(object, key);
    return value && value->is_string() ? value->get<std::string>() : std::string(fallback);
}

double number_of(const Json& object, std::string_view key, double fallback = 0) {
    const Json* value = find_value(object, key);
    return value && value->is_number() ? value->get<double>() : fallback;
}

bool truthy(const Json* value) {
    if (!value || value->is_null()) return false;
    if (value->is_boolean()) return value->get<bool>();
    if (value->is_number()) return value->get<double>() != 0;
    return !value->empty();
}

std::string local_time(double time) {
    const std::time_t seconds = static_cast<std::time_t>(time);
    std::tm parts{};
    ::localtime_r(&seconds, &parts);
    char buffer[32];
    std::strftime(buffer, sizeof buffer, "%Y-%m-%d %H:%M:%S", &parts);
    return buffer;
}

std::string fixed(double value, int digits) {
    char buffer[64];
    std::snprintf(buffer, sizeof buffer, "%.*f", digits, value);
    return buffer;
}

Json to_json(const TrackedProcess& process) {
    Json value{{"pid", process.pid}, {"start", process.start}, {"process", process.agent}, {"cmdline", process.command_line}};
    if (process.descendant) value["descendant"] = true;
    return value;
}

void check_options(const Json& mode, const Json& minutes) {
    if (!mode.is_string() || (mode != "practice-ai" && mode != "practice-no-ai" && mode != "contest")) throw UserError("Modo inválido.");
    if (!minutes.is_number() || !(minutes.get<double>() >= 1 && minutes.get<double>() <= 10080))
        throw UserError("Duração: entre 1 e 10080 minutos.");
}

void check_strictness(const Json& strictness) {
    if (!strictness.is_string() || (strictness != "strict" && strictness != "web"))
        throw UserError("Escolhe Só sites permitidos ou Pesquisa web permitida.");
}

}  // namespace

Blocker::Blocker(Environment environment) : environment_(std::move(environment)) {
    network_ = Json{{"active", false}, {"reason", "Ainda não verificado"}};
    state_ = Json{{"current", nullptr}, {"sessions", Json::array()}, {"idle", {{"mode", "practice-ai"}, {"minutes", 120}}}, {"allowed", default_allowed_hosts()}};
    if (const auto saved = helper::read_file(environment_.blocker_file())) {
        state_ = Json::parse(*saved);  // a damaged file must stop the monitor, not be silently replaced
        if (!state_.is_object()) throw std::runtime_error("cp-coach-blocker.json: formato inesperado");
    }
    if (!state_.contains("current")) state_["current"] = nullptr;
    if (!state_.contains("sessions")) state_["sessions"] = Json::array();
    if (!state_.contains("allowed")) state_["allowed"] = default_allowed_hosts();
    // Lists saved before AtCoder problems came to the trainer: AtCoder Problems (kenkoooo.com) is where the page
    // reads their submissions, so it joins a list that allows AtCoder. Once only: taking it out afterwards is respected.
    if (Json& allowed = state_["allowed"]; !state_.contains("allowed_rev") && allowed.is_array()) {
        const auto has = [&](std::string_view host) { return std::find(allowed.begin(), allowed.end(), Json(std::string(host))) != allowed.end(); };
        if (has("atcoder.jp") && !has("kenkoooo.com")) {
            Json longer = allowed;
            longer.push_back("kenkoooo.com");
            // kept in the order the helper reports it in; a list that is full or not valid stays as it is
            try { allowed = validate_allowed(longer); } catch (const UserError&) {}
        }
    }
    state_["allowed_rev"] = 1;
    if (!state_.contains("idle")) state_["idle"] = Json{{"mode", "practice-ai"}, {"minutes", 120}};
    state_["idle"].erase("strictness");
    if (Json& session = current(); truthy(&session)) {
        if (!session.contains("strictness")) session["strictness"] = "web";
        if (!session.contains("deadline") || session["deadline"].is_null()) {  // written by a version without deadlines
            if (!session.contains("minutes")) session["minutes"] = 120;
            session["deadline"] = session["start"].get<double>() + session["minutes"].get<double>() * 60;
        }
    } else {
        session = nullptr;
    }

    const std::lock_guard lock(mutex_);
    reconcile_emergencies(true);
    if (!current().is_null()) {
        poll();
    } else {
        network(Network::remove);
        reconcile_emergencies();
    }
    rescan_finished();
}

void Blocker::save() {
    const fs::path path = environment_.blocker_file();
    helper::atomic_write(path, state_.dump(2, ' ', false, Json::error_handler_t::replace), {0600, ::getuid(), ::getgid()});
}

bool Blocker::restricted() const {
    const Json& session = state_["current"];
    return !session.is_null() && text_of(session, "mode") != kFreeMode;
}

bool Blocker::strict_session() const { return restricted() && text_of(state_["current"], "strictness") == "strict"; }

// ---- the network block, through the root helper ----

bool Blocker::network_status() {
    const bool strict = strict_session();
    const Json allowed = strict ? (current().contains("allowed") ? current()["allowed"] : state_["allowed"]) : Json();
    std::error_code ignored;
    if (strict || fs::exists(environment_.system.strict_state(), ignored)) {
        try {
            const auto reply = environment_.helper->call(Elevation::sudo, "strict-status", {}, 5s);
            if (reply.exit_code != 0) throw std::runtime_error(std::string(trim(reply.err)));
            network_ = Json::parse(reply.out);
            if (!network_.is_object() || !network_.contains("active")) throw std::runtime_error("resposta inesperada do helper");
            if (strict && (find_value(network_, "allowed") == nullptr || network_["allowed"] != allowed || network_.value("uid", Json()) != environment_.processes.uid())) {
                network_["active"] = false;
                network_["reason"] = "A firewall não corresponde à lista desta sessão.";
            } else if (!strict) {
                network_["reason"] = "Bloqueio residual de uma sessão anterior. " + text_of(network_, "reason");
            }
        } catch (const std::exception& error) {
            network_ = Json{{"active", false}, {"nft", false}, {"reason", error.what()}};
        }
        if (!truthy(&network_["active"]) && !network_error_.empty()) network_["reason"] = text_of(network_, "reason") + " " + network_error_;
        return truthy(&network_["active"]);
    }
    try {
        const auto hosts_file = helper::read_file(environment_.system.hosts());
        if (!hosts_file) throw std::runtime_error(environment_.system.hosts().string() + ": ficheiro em falta");
        const bool hosts = hosts_file->find(helper::hosts_block()) != std::string::npos;
        const bool policies = helper::policies_active(environment_.system);
        network_ = Json{{"active", hosts && policies}, {"hosts", hosts}, {"policies", policies}, {"reason", ""}};
        if (hosts != policies)
            network_["reason"] = "Bloqueio incompleto: hosts ou políticas do navegador ausentes. Reinicia o navegador após a reposição.";
    } catch (const std::exception& error) {
        network_ = Json{{"active", false}, {"reason", error.what()}};
    }
    return truthy(&network_["active"]);
}

bool Blocker::network(Network action) {
    if (action == Network::status) return network_status();
    const bool strict = strict_session();
    const bool applying = action == Network::apply;
    const std::string verb = applying ? (strict ? "apply-strict" : "apply") : action == Network::refresh ? "refresh" : "remove";

    std::string request;
    if (applying && restricted()) {
        Json& session = current();
        Json payload{{"restriction", {{"id", session["id"]}, {"start", session["start"]}, {"deadline", session["deadline"]}, {"mode", session["mode"]}}}};
        if (strict) payload["allowed"] = session.contains("allowed") ? session["allowed"] : state_["allowed"];
        request = dumps(payload);
    }
    std::vector<std::string> errors;
    for (const Elevation how : {Elevation::sudo, Elevation::pkexec}) {
        if (!environment_.helper->available(how)) continue;
        try {
            const auto reply = environment_.helper->call(how, verb, request, 45s);
            if (reply.exit_code == 0) {
                network_error_.clear();
                if (!request.empty()) current()["restriction_recorded"] = true;
                network_status();
                if (verb == "apply-strict" || verb == "refresh") last_refresh_ = environment_.monotonic();
                return truthy(&network_["active"]) == (action != Network::remove);
            }
            const auto message = trim(reply.err);
            errors.emplace_back(message.empty() ? "Autorização recusada" : message);
        } catch (const std::exception& error) {
            errors.emplace_back(error.what());
        }
    }
    network_status();
    network_error_.clear();
    for (const std::string& error : errors) network_error_ += (network_error_.empty() ? "" : "; ") + error;
    if (errors.empty()) network_error_ = "Helper não instalado. Execute install.sh para ativar o bloqueio de rede.";
    network_["reason"] = network_error_;
    return false;
}

std::optional<Json> Blocker::session_control(std::string_view verb, const Json* request) {
    if (!environment_.helper->available(Elevation::sudo)) return std::nullopt;
    try {
        const auto reply = environment_.helper->call(Elevation::sudo, verb, request ? dumps(*request) : std::string(), 10s);
        if (reply.exit_code != 0) {
            const auto message = trim(reply.err);
            monitor_errors_ = {std::string(message.empty() ? "Não foi possível ler o diário de emergência." : message)};
            return std::nullopt;
        }
        return std::optional<Json>(verb == "journal" ? Json::parse(reply.out) : Json(true));
    } catch (const std::exception& error) {
        monitor_errors_ = {std::string(error.what())};
        return std::nullopt;
    }
}

// Turns what the root helper recorded behind the monitor's back (the block
// removed early, a reboot) into violations of the session it happened in.
void Blocker::reconcile_emergencies(bool startup) {
    const auto journal = session_control("journal");
    if (!state_.contains("journal_seen") || !state_["journal_seen"].is_array()) state_["journal_seen"] = Json::array();
    Json& seen = state_["journal_seen"];
    bool changed = false;
    const Json* events = journal ? find_value(*journal, "events") : nullptr;
    for (const Json& event : events && events->is_array() ? *events : Json::array()) {
        if (!event.is_object() || !event.contains("id") || !event.contains("session")) continue;
        if (std::ranges::find(seen, event["id"]) != seen.end()) continue;
        const Json& id = event["session"];
        const bool running = !current().is_null() && current()["id"] == id;
        Json* session = running ? &current() : nullptr;
        if (!session) {
            const auto found = std::ranges::find_if(state_["sessions"], [&](const Json& item) { return item.value("id", Json()) == id; });
            if (found != state_["sessions"].end()) session = &*found;
        }
        if (!session) {  // a session this file never knew about, e.g. after the state file was lost
            const double start = number_of(event, "start"), deadline = number_of(event, "deadline");
            state_["sessions"].push_back(Json{{"id", id},
                                              {"mode", text_of(event, "mode", "practice-no-ai")},
                                              {"strictness", truthy(find_value(event, "strict")) ? "strict" : "web"},
                                              {"start", event.value("start", Json(0))},
                                              {"deadline", event.value("deadline", Json(0))},
                                              {"minutes", (deadline - start) / 60},
                                              {"violations", Json::array()},
                                              {"history_rescans", Json::array()}});
            session = &state_["sessions"].back();
        }
        const double time = number_of(event, "time");
        violation(*session, "saída de emergência", "journal:" + text_of(event, "id"), Json{{"message", event.value("how", Json(""))}, {"event_time", time}});
        const double end = std::min(time, number_of(*session, "deadline"));
        if (running) {
            finish("emergency", end);
        } else {
            (*session)["end"] = end;
            (*session)["end_reason"] = "emergency";
        }
        state_["journal_seen"].push_back(event["id"]);
        changed = true;
    }
    if (Json& list = state_["journal_seen"]; list.size() > 256) list.erase(list.begin(), list.end() - 256);

    if (startup && restricted()) {
        Json& session = current();
        const bool known = session.contains("heartbeat") && session["heartbeat"].is_number() && session["heartbeat"].get<double>() != 0;
        const double now = environment_.now();
        const double since = known ? session["heartbeat"].get<double>() : number_of(session, "start");
        const double gap = known ? now - since : 0;
        const bool missing = !network(Network::status);
        if (missing || gap > 10) {
            const std::string interval = "Intervalo: " + local_time(since) + " — " + local_time(now) + "; " + fixed(gap, 1) + " s sem heartbeat.";
            const Json origin = known ? session["heartbeat"] : session["start"];
            violation(session, missing ? "saída de emergência" : "monitorização interrompida", "monitor-gap:" + dumps(origin),
                      Json{{"message", (missing ? "Bloqueio ausente ao retomar. " : "Bloqueio intacto; sessão continua. ") + interval},
                           {"gap_start", origin},
                           {"gap_end", now},
                           {"gap_seconds", gap}});
            if (!missing) session["broken"] = true;
            session["heartbeat"] = now;
            changed = true;
        }
        if (missing) {
            if (truthy(find_value(session, "restriction_recorded"))) {
                const Json request{{"id", session["id"]}};
                session_control("interrupt", &request);
            }
            finish("emergency");
        }
    }
    if (changed) save();
}

void Blocker::violation(Json& session, std::string_view kind, const std::string& key, Json details) {
    Json& violations = session["violations"];
    if (std::ranges::any_of(violations, [&](const Json& item) { return item.value("key", Json()) == key; })) return;
    Json entry{{"kind", kind}, {"key", key}, {"time", environment_.now()}};
    entry.update(details);
    violations.push_back(std::move(entry));
}

// ---- browser history ----

void Blocker::scan_history(Json& session, double end) {
    if (text_of(session, "mode") == kFreeMode) return;
    // Profiles seen earlier in the session stay on the list even if they are no longer found.
    std::set<HistorySource> sources;
    try {
        for (HistorySource& source : history_sources(environment_.home, environment_.processes)) sources.insert(std::move(source));
    } catch (const std::exception& error) {  // an unreadable profile folder must not keep a session from ending
        monitor_errors_.push_back(std::string("histórico: ") + error.what());
    }
    if (const Json* earlier = find_value(session, "history_sources"); earlier && earlier->is_array())
        for (const Json& item : *earlier)
            if (item.is_array() && item.size() == 2 && item[0].is_string() && item[1].is_string()) sources.insert(HistorySource{item[0].get<std::string>(), item[1].get<std::string>()});
    session["history_sources"] = Json::array();
    for (const HistorySource& source : sources) session["history_sources"].push_back(Json::array({source.path, source.browser}));

    const double start = number_of(session, "start");
    for (const HistorySource& source : sources) {
        try {
            auto visits = ai_visits(source.path, start, end);
            std::ranges::stable_sort(visits, {}, &Visit::time);
            const std::string family = browser_family(source.browser);
            for (const Visit& visit : visits) {
                const std::string domain = history_domain(visit.url);
                // One entry per site and browser every two minutes, however many pages were opened.
                const bool repeated = std::ranges::any_of(session["violations"], [&](const Json& item) {
                    return text_of(item, "kind") == "histórico" && browser_family(text_of(item, "browser")) == family &&
                           history_domain(text_of(item, "url")) == domain &&
                           std::abs(number_of(item, "visit_time", number_of(item, "time")) - visit.time) < 120;
                });
                if (repeated) continue;
                violation(session, "histórico", source.path + ":" + dumps(Json(visit.time)) + ":" + visit.url,
                          Json{{"browser", source.browser}, {"domain", domain}, {"url", visit.url}, {"visit_time", visit.time}});
            }
        } catch (const std::exception& error) {
            monitor_errors_.push_back(source.browser + ": " + error.what());
        }
    }
}

// Browsers write history late, so a finished session is read again 15 and 60 seconds after its end.
void Blocker::rescan_finished() {
    const double now = environment_.now();
    bool changed = false;
    for (Json& session : state_["sessions"]) {
        if (!session.is_object() || !session.contains("end") || session["end"].is_null()) continue;
        const double end = number_of(session, "end");
        if (!session.contains("history_rescans") || !session["history_rescans"].is_array()) {
            session["history_rescans"] = Json::array({end + 15, end + 60});
            changed = true;
        }
        Json& due = session["history_rescans"];
        const auto reached = [&](const Json& deadline) { return deadline.is_number() && deadline.get<double>() <= now; };
        if (std::ranges::none_of(due, reached)) continue;
        scan_history(session, end);
        Json& remaining = session["history_rescans"];
        remaining.erase(std::remove_if(remaining.begin(), remaining.end(), [&](const Json& deadline) { return !deadline.is_number() || reached(deadline); }), remaining.end());
        changed = true;
    }
    if (changed) save();
}

// ---- AI agents running on this computer ----

void Blocker::process_warning(const TrackedProcess& process, const std::string& error) {
    if (process_warnings_.emplace(process.pid, process.start, error).second)
        monitor_errors_.push_back("Não foi possível terminar " + std::to_string(process.pid) + ": " + error);
}

void Blocker::scan_processes() {
    const ProcessTable& processes = environment_.processes;
    Json& session = current();
    const std::string mode = session.is_null() ? std::string() : text_of(session, "mode");
    if ((mode != "practice-no-ai" && mode != "contest") || environment_.now() >= number_of(session, "deadline", HUGE_VAL)) {
        pending_.clear();
        return;
    }
    const double now = environment_.monotonic();
    if (now - last_process_scan_ >= 1) {
        last_process_scan_ = now;
        for (const TrackedProcess& agent : processes.agents()) {
            const std::string key = "process:" + std::to_string(agent.pid) + ":" + agent.start;
            if (pending_.contains(key)) continue;
            std::vector<TrackedProcess> members = processes.tree(agent);
            if (members.empty()) members = {agent};
            bool signalled = false;
            for (const TrackedProcess& member : members) {
                try {
                    signalled |= processes.signal(member, SIGTERM);
                } catch (const std::system_error& error) {
                    process_warning(member, error.code().message());
                }
            }
            if (!signalled) continue;
            members.pop_back();  // the agent itself comes last
            Json details = to_json(agent);
            details["tree"] = Json::array();
            for (const TrackedProcess& member : members) details["tree"].push_back(to_json(member));
            details["action"] = "SIGTERM enviado";
            details["message"] = "A terminar processo de IA.";
            violation(session, "processo", key, std::move(details));
            pending_[key] = {now + 3, agent, std::move(members)};
        }
    }
    // Follow each signalled tree until every member is verifiably gone; kill what ignores SIGTERM.
    const auto report = [&](const std::string& key, std::string_view action, std::string_view message) {
        for (Json& item : session["violations"])
            if (item.value("key", Json()) == key) item["action"] = action, item["message"] = message;
    };
    for (auto entry = pending_.begin(); entry != pending_.end();) {
        auto& [key, pending] = *entry;
        try {
            std::vector<TrackedProcess> tracked = pending.tree;
            tracked.push_back(pending.agent);
            for (std::size_t i = 0, known = tracked.size(); i < known; ++i)  // children started after the first look
                for (TrackedProcess& member : processes.tree(tracked[i]))
                    if (std::ranges::none_of(tracked, [&](const TrackedProcess& old) { return old.pid == member.pid; })) tracked.push_back(std::move(member));
            pending.tree.clear();
            for (const TrackedProcess& member : tracked)
                if (member.pid != pending.agent.pid) pending.tree.push_back(member);
            std::vector<TrackedProcess> alive;
            std::ranges::copy_if(tracked, std::back_inserter(alive), [&](const TrackedProcess& member) { return processes.alive(member); });
            if (alive.empty()) {
                report(key, "terminado", "Processo de IA e descendentes terminados (saída verificada em /proc).");
                entry = pending_.erase(entry);
                continue;
            }
            if (now >= pending.deadline) {
                for (const TrackedProcess& member : alive) processes.signal(member, SIGKILL);
                pending.deadline = now + 1;
                report(key, "SIGKILL enviado", "A verificar a saída de toda a árvore de processos.");
            }
        } catch (const std::system_error& error) {
            process_warning(pending.agent, error.code().message());
        }
        ++entry;
    }
}

// ---- the session ----

void Blocker::finish(std::string_view reason, std::optional<double> end_time) {
    const double now = environment_.now();
    const double end = end_time ? *end_time : std::min(now, number_of(current(), "deadline", now));
    monitor_errors_.clear();
    scan_history(current(), end);  // if this fails the session is still the current one, and ending it is tried again
    Json session = std::move(current());
    current() = nullptr;
    session["end"] = end;
    session["end_reason"] = reason;
    session["history_rescans"] = text_of(session, "mode") != kFreeMode ? Json::array({end + 15, end + 60}) : Json::array();
    if (sync_) {
        if (!session.contains("machine")) session["machine"] = sync_->machine();
        if (!session.contains("machine_id")) session["machine_id"] = sync_->machine_id();
    }
    const bool recorded = truthy(find_value(session, "restriction_recorded"));
    const Json request{{"id", session["id"]}};
    state_["sessions"].push_back(std::move(session));
    pending_.clear();
    if (recorded) {
        session_control("finish", &request);
        network(Network::status);
    } else {
        network(Network::remove);
    }
    save();
    if (sync_) sync_->trigger();
}

void Blocker::poll() {
    const std::lock_guard lock(mutex_);
    Json& session = current();
    if (session.is_null()) return;
    if (environment_.now() >= number_of(session, "deadline", HUGE_VAL)) return finish("time");
    if (text_of(session, "mode") == kFreeMode) {
        network(Network::status);
        last_poll_ = environment_.monotonic();
        return;
    }
    check_network();
    if (current().is_null()) return save();
    monitor_errors_.clear();
    scan_history(current(), environment_.now());
    last_poll_ = environment_.monotonic();
    save();
}

void Blocker::check_network() {
    reconcile_emergencies();
    if (current().is_null()) return;
    if (!environment_.helper->installed()) {
        network(Network::status);
        network_["reason"] = "Helper não instalado; bloqueio de rede indisponível. Execute install.sh.";
    } else if (!network(Network::status)) {
        violation(current(), "bloqueio", "tamper:" + std::to_string(static_cast<long long>(environment_.now() / 30)),
                  Json{{"message", "Hosts ou políticas de navegador ausentes; tentativa de reposição."}});
        network(Network::apply);
    } else if (text_of(current(), "strictness") == "strict" && environment_.monotonic() - last_refresh_ >= 180) {
        network(Network::refresh);
    }
}

void Blocker::tick(bool changed) {
    const std::lock_guard lock(mutex_);
    try {
        if (!current().is_null()) {
            const double now = environment_.now();
            current()["heartbeat"] = now;
            if (now >= number_of(current(), "deadline", HUGE_VAL) || environment_.monotonic() - last_poll_ >= 5)
                poll();
            else if (restricted() && (changed || text_of(current(), "strictness") == "strict"))
                check_network();
            scan_processes();
            save();
        }
        rescan_finished();
    } catch (const std::exception& error) {
        monitor_errors_ = {std::string(error.what())};
    }
}

void Blocker::run(std::stop_token stop) {
    NetworkWatcher watcher(environment_);
    while (!stop.stop_requested()) {
        const bool changed = watcher.wait(1s);
        if (stop.stop_requested()) break;
        tick(changed);
    }
}

bool Blocker::busy() {
    const std::lock_guard lock(mutex_);
    std::erase_if(clients_, [&](pid_t pid) {
        std::error_code error;
        return !fs::exists(environment_.processes.root() / std::to_string(pid), error);
    });
    const bool rescans = std::ranges::any_of(state_["sessions"], [](const Json& session) { return truthy(find_value(session, "history_rescans")); });
    return !current().is_null() || !clients_.empty() || rescans;
}

Json Blocker::status() {
    const std::lock_guard lock(mutex_);
    network(Network::status);
    Json result = state_;
    result["network"] = network_;
    result["monitor_errors"] = monitor_errors_;
    result["now"] = environment_.now();
    result["sync"] = sync_ ? sync_->status() : Json();
    return result;
}

void Blocker::set_preferences(const Json& mode, const Json& minutes, const Json& strictness) {
    const std::lock_guard lock(mutex_);
    if (!current().is_null()) throw UserError("Termine a sessão atual primeiro.");
    check_options(mode, minutes);
    check_strictness(strictness);
    state_["idle"] = Json{{"mode", mode}, {"minutes", minutes}};
    save();
}

void Blocker::set_allowed(const Json& hosts) {
    const std::lock_guard lock(mutex_);
    if (!current().is_null()) throw UserError("Termina a sessão atual antes de editar a lista permitida.");
    state_["allowed"] = validate_allowed(hosts);
    save();
}

void Blocker::start(const Json& mode, const Json& minutes, const Json& strictness) {
    const std::lock_guard lock(mutex_);
    if (!current().is_null()) throw UserError("Termine a sessão atual primeiro.");
    check_options(mode, minutes);
    check_strictness(strictness);
    state_["idle"] = Json{{"mode", mode}, {"minutes", minutes}};
    const double now = environment_.now();
    current() = Json{{"id", random_hex(32)},
                     {"mode", mode},
                     {"strictness", strictness},
                     {"allowed", state_["allowed"]},
                     {"start", now},
                     {"heartbeat", now},
                     {"minutes", minutes},
                     {"deadline", now + minutes.get<double>() * 60},
                     {"violations", Json::array()}};
    save();
    network(mode == kFreeMode ? Network::remove : Network::apply);
    current()["heartbeat"] = environment_.now();
    last_poll_ = environment_.monotonic();
    save();
}

void Blocker::stop(const Json& confirmation) {
    const std::lock_guard lock(mutex_);
    Json& session = current();
    if (session.is_null()) {
        network(Network::remove);
        return;
    }
    const bool over = environment_.now() >= number_of(session, "deadline", HUGE_VAL);
    const bool contest = text_of(session, "mode") == "contest";
    if (contest && !over) {
        if (confirmation != "TERMINAR CONTEST")
            throw UserError("Escreva TERMINAR CONTEST para terminar antecipadamente (fica registado como violação).");
        violation(session, "fim antecipado", "early-end", Json{{"message", "Contest terminado antecipadamente pelo utilizador."}});
    }
    finish(over ? "time" : contest ? "early" : "manual");
}

void Blocker::lifecycle(std::string_view event) {
    const std::lock_guard lock(mutex_);
    if (current().is_null()) return;
    if (!current().contains("lifecycle")) current()["lifecycle"] = Json::array();
    current()["lifecycle"].push_back(Json{{"event", event}, {"time", environment_.now()}});
    save();
}

void Blocker::add_client(pid_t pid) {
    const std::lock_guard lock(mutex_);
    struct stat info {};
    if (::stat((environment_.processes.root() / std::to_string(pid)).c_str(), &info) == 0 && info.st_uid == environment_.processes.uid())
        clients_.insert(pid);
}

}  // namespace cpcoach
