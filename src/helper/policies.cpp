#include "helper/policies.hpp"

#include "core/base64.hpp"
#include "core/error.hpp"
#include "helper/files.hpp"

#include <array>
#include <set>
#include <stdexcept>

namespace cpcoach::helper {
namespace fs = std::filesystem;
namespace {

constexpr std::array<std::string_view, 6> kChromeFolders{"/etc/opt/chrome", "/etc/chromium", "/etc/chromium-browser",
                                                        "/etc/brave",      "/etc/opt/brave", "/etc/opt/edge"};
constexpr std::array<std::string_view, 2> kOptionalChromeFolders{"/etc/opt/chrome_for_testing", "/var/snap/chromium/current"};
constexpr std::array<std::string_view, 4> kFirefoxFolders{"/usr/lib/firefox/distribution", "/usr/lib/firefox-esr/distribution",
                                                         "/opt/firefox/distribution", "/var/snap/firefox/common/policies"};
constexpr std::string_view kChromeFile = "policies/managed/cp-coach.json";
constexpr std::string_view kFirefoxSystemFile = "/etc/firefox/policies/policies.json";

// Every path a saved state may mention, including browsers removed since.
std::set<std::string> known_paths(const System& system) {
    std::set<std::string> paths{system.at(kFirefoxSystemFile).string()};
    for (const auto folder : kChromeFolders) paths.insert((system.at(folder) / kChromeFile).string());
    for (const auto folder : kOptionalChromeFolders) paths.insert((system.at(folder) / kChromeFile).string());
    for (const auto folder : kFirefoxFolders) paths.insert((system.at(folder) / "policies.json").string());
    return paths;
}

// Saved state: path -> null (there was no file) or {content (base64), mode, uid, gid}.
Json load_state(const System& system) {
    auto state = read_trusted_json(system, system.policy_state());
    if (!state) return Json::object();
    if (!state->is_object()) throw std::runtime_error("Estado das políticas inválido.");
    const auto known = known_paths(system);
    for (const auto& [path, saved] : state->items())
        if (!known.contains(path))
            throw UserError("Caminhos de políticas guardados indisponíveis; mantenha os backups em /var/lib/cp-coach e "
                            "repare a instalação do navegador.");
    return std::move(*state);
}

void save_state(const System& system, const Json& state) {
    trusted_write(system, system.policy_state(), dumps(state), 0600);
}

std::string saved_content(const Json& saved) {
    auto content = base64_decode(saved.at("content").get<std::string>());
    if (!content) throw std::runtime_error("Estado das políticas inválido.");
    return std::move(*content);
}

Json snapshot(const fs::path& path) {
    const auto contents = read_file(path);
    if (!contents) return nullptr;
    if (const auto text = json_utf8(*contents); !text || !parse_json(*text)) throw std::runtime_error(path.string() + ": JSON inválido");
    struct stat info {};
    if (::stat(path.c_str(), &info) != 0) throw std::runtime_error("stat " + path.string());
    return Json{{"content", base64_encode(*contents)}, {"mode", info.st_mode & 07777}, {"uid", info.st_uid}, {"gid", info.st_gid}};
}

}  // namespace

std::vector<PolicyTarget> policy_targets(const System& system) {
    std::vector<PolicyTarget> targets;
    for (const auto folder : kChromeFolders) targets.push_back({system.at(folder) / kChromeFile, Browser::chrome});
    for (const auto folder : kOptionalChromeFolders)
        if (fs::exists(system.at(folder))) targets.push_back({system.at(folder) / kChromeFile, Browser::chrome});
    targets.push_back({system.at(kFirefoxSystemFile), Browser::firefox});
    for (const auto folder : kFirefoxFolders)
        if (fs::exists(system.at(folder).parent_path())) targets.push_back({system.at(folder) / "policies.json", Browser::firefox});
    return targets;
}

void apply_policies(const System& system, const std::optional<std::vector<std::string>>& allowed) {
    Json state = load_state(system);
    for (const auto& [path, browser] : policy_targets(system)) {
        require_trusted(system, path, true);
        const std::string key = path.string();
        if (!state.contains(key)) {
            state[key] = snapshot(path);
            save_state(system, state);
        }
        const Json& saved = state[key];
        Json original = saved.is_null() ? Json::object() : Json::parse(json_utf8(saved_content(saved)).value_or(""));
        trusted_write(system, path, browser_policy(browser, std::move(original), allowed).dump(2));
    }
}

void restore_policies(const System& system) {
    Json state = load_state(system);
    while (!state.empty()) {
        const auto first = state.begin();
        const fs::path path = first.key();
        require_trusted(system, path);
        if (first.value().is_null()) {
            fs::remove(path);
        } else {
            const Json& saved = first.value();
            require_trusted(system, path, true);
            atomic_write(path, saved_content(saved),
                         {saved.at("mode").get<mode_t>(), saved.at("uid").get<uid_t>(), saved.at("gid").get<gid_t>()});
        }
        state.erase(first);
        save_state(system, state);
    }
    fs::remove(system.policy_state());
}

bool policies_active(const System& system, const std::optional<std::vector<std::string>>& allowed) {
    for (const auto& [path, browser] : policy_targets(system)) {
        try {
            const auto text = read_file(path);
            const auto actual = text ? parse_json(*text) : std::nullopt;
            if (!actual) return false;
            const Json expected = browser_policy(browser, Json::object(), allowed);
            const bool firefox = browser == Browser::firefox;
            if (firefox && !(actual->is_object() && actual->contains("policies"))) return false;
            if (!policy_includes(firefox ? (*actual)["policies"] : *actual, firefox ? expected["policies"] : expected)) return false;
        } catch (const std::exception&) {
            return false;
        }
    }
    return true;
}

}  // namespace cpcoach::helper
