#include "helper/restriction.hpp"

#include "core/error.hpp"
#include "helper/files.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <random>

namespace cpcoach::helper {
namespace {

constexpr std::size_t kJournalLimit = 256;
constexpr std::string_view kDefaultMode = "practice-no-ai";

std::string random_id() {
    static constexpr std::string_view digits = "0123456789abcdef";
    std::random_device device;
    std::uniform_int_distribution<std::size_t> digit(0, 15);
    std::string id(32, '0');
    for (char& c : id) c = digits[digit(device)];
    return id;
}

double finite_number(const Json& value, const char* key) {
    const Json* number = find_value(value, key);
    if (!number || !number->is_number() || !std::isfinite(number->get<double>())) throw UserError("Prazo de sessão inválido.");
    return number->get<double>();
}

Json read_journal(const System& system) {
    auto events = read_trusted_json(system, system.journal());
    return events && events->is_array() ? std::move(*events) : Json::array();
}

void add_event(const System& system, const Json& state, std::string_view how) {
    Json events = read_journal(system);
    events.push_back(Json{{"id", random_id()},
                          {"session", state.at("id")},
                          {"uid", state.at("uid")},
                          {"start", state.at("start")},
                          {"deadline", state.at("deadline")},
                          {"mode", state.value("mode", Json(kDefaultMode))},
                          {"strict", state.at("strict")},
                          {"time", system.now()},
                          {"how", how}});
    if (events.size() > kJournalLimit) events.erase(events.begin(), events.end() - static_cast<std::ptrdiff_t>(kJournalLimit));
    trusted_write(system, system.journal(), dumps(events), 0600);
}

}  // namespace

bool is_session_id(const Json& value) {
    if (!value.is_string()) return false;
    const auto& id = value.get_ref<const std::string&>();
    return id.size() == 32 && std::ranges::all_of(id, [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

std::optional<Json> recorded_restriction(const System& system) {
    auto state = read_trusted_json(system, system.restriction_state());
    if (!state || state->is_null()) return std::nullopt;
    return state;
}

void record_restriction(const System& system, uid_t uid, const Json& requested, bool strict) {
    const double now = system.now();
    const Json value = requested.is_null() ? Json{{"id", random_id()}, {"start", now}, {"deadline", now + 86400}} : requested;
    if (!value.is_object() || !is_session_id(value.value("id", Json()))) throw UserError("Identificador de sessão inválido.");
    const double start = finite_number(value, "start"), deadline = finite_number(value, "deadline");
    // A session lasts at most a week; a minute of slack covers clock differences with the monitor.
    if (start > now + 60 || deadline <= now - 60 || deadline > now + 604860 || deadline <= start)
        throw UserError("Prazo de sessão inválido.");
    const Json mode = value.value("mode", Json(kDefaultMode));
    if (mode != "contest" && mode != kDefaultMode) throw UserError("Modo de restrição inválido.");

    if (const auto previous = recorded_restriction(system);
        previous && previous->at("id") != value["id"] && previous->at("deadline").get<double>() > now)
        add_event(system, *previous, "restriction replaced");
    const Json state{{"id", value["id"]}, {"start", value["start"]}, {"deadline", value["deadline"]},
                     {"uid", uid},        {"strict", strict},        {"mode", mode}};
    trusted_write(system, system.restriction_state(), dumps(state), 0600);
}

void end_restriction(const System& system, Ending ending, std::string_view how, const std::optional<std::string>& session,
                     uid_t uid) {
    const auto state = recorded_restriction(system);
    if (!state) return;
    if (session && (state->at("id") != *session || state->at("uid") != uid))
        throw UserError("A sessão não corresponde à restrição ativa.");
    const bool early = ending == Ending::forced && system.now() < state->at("deadline").get<double>();
    if (ending == Ending::interrupted || early) add_event(system, *state, how);
    std::filesystem::remove(system.restriction_state());
}

Json journal_for(const System& system, uid_t uid) {
    const auto state = recorded_restriction(system);
    Json events = Json::array();
    for (const auto& event : read_journal(system))
        if (event.at("uid") == uid) events.push_back(event);
    return Json{{"active", state && state->at("uid") == uid ? *state : Json()}, {"events", std::move(events)}};
}

}  // namespace cpcoach::helper
