#pragma once

#include "core/json.hpp"

#include <string_view>

namespace cpcoach {

// The algorithm contests going on and still to come, read from AtCoder's contest page
// (https://atcoder.jp/contests/): [{"id": "abc487", "name": ..., "t": start in
// Unix seconds, "d": length in seconds}], in the page's order. Rows that do not
// have the expected shape are left out.
Json atcoder_upcoming(std::string_view html);

}  // namespace cpcoach
