#pragma once

#include "core/json.hpp"
#include "helper/system.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace cpcoach::helper {

// The helper keeps its own root-owned record of the running no-AI session and
// a journal of sessions whose restriction was lifted early. The monitor runs
// as the user, so it cannot edit either.

bool is_session_id(const Json& value);  // 32 lower-case hex digits

// Records the restriction of session `value` ({id, start, deadline, mode});
// a missing value stands for an anonymous 24-hour one. Replacing a different
// session that has not reached its deadline is written to the journal.
void record_restriction(const System& system, uid_t uid, const Json& value, bool strict);

enum class Ending { normal, interrupted, forced };

// Forgets the recorded restriction. `forced` (plain "remove", no session
// named) is journalled when the deadline has not passed; `interrupted` always.
// A named session must be the recorded one, started by `uid`.
void end_restriction(const System& system, Ending ending, std::string_view how,
                     const std::optional<std::string>& session = std::nullopt, uid_t uid = 0);

// {"active": the caller's recorded restriction or null, "events": the caller's journal entries}
Json journal_for(const System& system, uid_t uid);

std::optional<Json> recorded_restriction(const System& system);

}  // namespace cpcoach::helper
