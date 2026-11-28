#pragma once

#include <stdexcept>

namespace cpcoach {

// A request that cannot be honoured because of what the user supplied.
// The message is in Portuguese and is shown as-is in the app.
class UserError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

}  // namespace cpcoach
