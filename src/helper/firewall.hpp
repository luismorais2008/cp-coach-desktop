#pragma once

#include "helper/system.hpp"

#include <optional>
#include <string>
#include <vector>

namespace cpcoach::helper {

// The nftables table "inet cp_coach": traffic of one user is rejected unless
// it goes to the local network or to one of the allowed addresses.
std::string firewall_rules(uid_t uid, const std::vector<std::string>& addresses, bool replace);

class Firewall {
public:
    explicit Firewall(const System& system) : system_(system) {}

    bool exists() const;
    void load(uid_t uid, const std::vector<std::string>& addresses) const;
    void remove() const;
    // The rules as nft reports them, in a canonical form without rule handles.
    // Stored when the rules are loaded and compared later to notice changes.
    std::string fingerprint() const;

private:
    std::string nft(const std::vector<std::string>& arguments, std::string_view input = {}) const;
    const System& system_;
};

}  // namespace cpcoach::helper
