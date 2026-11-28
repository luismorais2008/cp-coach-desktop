#include "monitor/sync.hpp"

#include "core/error.hpp"
#include "core/merge.hpp"
#include "core/text.hpp"
#include "helper/files.hpp"
#include "sys/hash.hpp"

#include <unistd.h>

#include <algorithm>
#include <ctime>

namespace cpcoach {
namespace {

namespace fs = std::filesystem;
using namespace std::chrono_literals;

std::optional<std::string> read_optional(const fs::path& path) {
    try {
        return helper::read_file(path);
    } catch (const std::system_error&) {
        return std::nullopt;
    }
}

std::optional<std::string> revision(const std::optional<std::string>& text) { return text ? file_revision(*text) : std::nullopt; }

// A "rev" read from the database: a string, or nothing for null and anything else.
std::optional<std::string> revision(const Json& value) { return value.is_string() ? std::optional(value.get<std::string>()) : std::nullopt; }

bool filled(const Json& value) { return value.is_string() && !trim(value.get<std::string>()).empty(); }

void make_private_folder(const fs::path& folder) {
    fs::create_directories(folder.parent_path());
    if (!fs::exists(folder)) {
        fs::create_directory(folder);
        fs::permissions(folder, fs::perms::owner_all);
    }
}

}  // namespace

Sync::Sync(DataFile& data, Blocker* blocker, fs::path config_folder, FirebaseEndpoints endpoints)
    : data_(data), blocker_(blocker), folder_(std::move(config_folder)), endpoints_(std::move(endpoints)) {
    if (!endpoints_.now) endpoints_.now = helper::unix_time;
    if (const auto saved = read_optional(folder_ / "sync.json"))
        if (auto config = parse_json(*saved); config && config->is_object()) config_ = std::move(*config);

    machine_ = config_text("machine");
    if (machine_.empty()) {
        char name[256] = {};
        if (::gethostname(name, sizeof name - 1) == 0) machine_ = name;
    }
    if (machine_.empty()) machine_ = "computador";

    // Ownership of a session goes by this random id, not by the hostname, which two computers can share.
    if (const auto identity = read_optional(folder_ / "machine-id")) machine_id_ = trim(*identity);
    if (machine_id_.empty()) {
        machine_id_ = new_revision() + new_revision() + new_revision().substr(0, 4);
        try {
            make_private_folder(folder_);
            write_private(folder_ / "machine-id", machine_id_);
        } catch (const std::exception&) {
            // the app must still start; connecting reports the unwritable folder
        }
    }
    if (configured())
        firebase_.emplace(FirebaseAccount{config_text("database_url"), config_text("api_key"), config_text("email"), config_text("uid"), config_text("refresh_token")},
                          endpoints_);
    publish();
    if (blocker_) blocker_->attach(this);
}

std::string Sync::config_text(std::string_view key) const {
    const Json* value = find_value(config_, key);
    return value && value->is_string() ? value->get<std::string>() : std::string();
}

bool Sync::configured() const {
    return std::ranges::none_of(std::array{"database_url", "api_key", "email", "uid", "refresh_token"}, [&](const char* key) { return config_text(key).empty(); });
}

void Sync::save_config() {
    make_private_folder(folder_);
    write_private(folder_ / "sync.json", config_.dump(2));
}

void Sync::publish() {
    const std::lock_guard lock(status_mutex_);
    shown_ = Json{{"configured", configured()}, {"email", config_text("email")}, {"database", config_text("database_url")}, {"machine", machine_}};
    connected_ = firebase_.has_value();
}

bool Sync::paused() {
    if (!blocker_) return false;
    const std::lock_guard lock(blocker_->mutex());
    return blocker_->strict_session();
}

Json Sync::status() {
    const bool pause = paused();
    const std::lock_guard lock(status_mutex_);
    Json result = shown_;
    result["paused"] = pause;
    if (last_ok_ == 0) result["last_ok"] = 0; else result["last_ok"] = last_ok_;
    result["error"] = error_;
    result["note"] = note_;
    return result;
}

bool Sync::wrote(const std::optional<std::string>& revision_id) {
    const std::lock_guard lock(status_mutex_);
    return written_.contains(revision_id);
}

void Sync::connect(const Json& database_url, const Json& api_key, const Json& email, const Json& password) {
    if (paused()) throw UserError("Termina a sessão Só sites permitidos antes de ligar a sincronização.");
    if (!filled(api_key) || !filled(email) || !filled(password))
        throw UserError("Preenche o URL da base de dados, a chave Web API, o email e a palavra-passe.");
    FirebaseAccount account;
    account.database_url = validate_database_url(database_url.is_string() ? database_url.get<std::string>() : std::string());
    account.api_key = trim(api_key.get<std::string>());
    account.email = trim(email.get<std::string>());
    Firebase firebase(account, endpoints_);
    try {
        firebase.sign_in(password.get<std::string>());
        firebase.get("data/rev");
    } catch (const SyncError& error) {
        throw UserError(error.what());
    }
    {
        const std::lock_guard lock(tick_mutex_);
        // The same account as before keeps the merge base, so deletions made meanwhile still merge as deletions.
        const bool same = config_text("database_url") == account.database_url && config_text("uid") == firebase.account().uid;
        std::error_code ignored;
        if (!same) fs::remove(folder_ / "sync-base.json", ignored);
        Json previous = std::exchange(config_, Json{{"database_url", account.database_url},
                                                    {"api_key", account.api_key},
                                                    {"email", account.email},
                                                    {"machine", machine_},
                                                    {"uid", firebase.account().uid},
                                                    {"refresh_token", firebase.account().refresh_token}});
        try {
            save_config();
        } catch (const std::exception& error) {
            config_ = std::move(previous);
            throw UserError(std::string("Não foi possível guardar a configuração: ") + error.what());
        }
        firebase_.emplace(std::move(firebase));
        publish();
        const std::lock_guard status(status_mutex_);
        error_.clear(), note_.clear();
    }
    tick();
}

void Sync::disconnect() {
    const std::lock_guard lock(tick_mutex_);
    // Forget the login, keep which account and which version were last in sync.
    Json kept = Json::object();
    for (const char* key : {"database_url", "uid", "machine"})
        if (!config_text(key).empty()) kept[key] = config_[key];
    config_ = std::move(kept);
    firebase_.reset();
    publish();
    save_config();
    const std::lock_guard status(status_mutex_);
    error_.clear(), note_.clear();
}

void Sync::trigger() {
    {
        const std::lock_guard lock(wake_mutex_);
        triggered_ = true;
    }
    wake_.notify_all();
}

void Sync::run(std::stop_token stop) {
    while (!stop.stop_requested()) {
        tick();
        std::unique_lock lock(wake_mutex_);
        if (wake_.wait_for(lock, stop, std::chrono::seconds(kPollSeconds), [&] { return triggered_; })) {
            // let a burst of saves settle into one upload
            wake_.wait_for(lock, stop, 2s, [] { return false; });
        }
        triggered_ = false;
    }
}

void Sync::tick() {
    {
        const std::lock_guard lock(status_mutex_);
        if (!connected_) return;
    }
    if (paused()) return;
    const std::lock_guard lock(tick_mutex_);
    if (!firebase_) return;
    const std::string before = dumps(config_);
    std::vector<std::string> errors;
    for (const auto step : {&Sync::sync_data, &Sync::sync_sessions}) {
        try {
            (this->*step)();
        } catch (const SyncError& error) {
            errors.emplace_back(error.what());
        } catch (const std::exception& error) {
            errors.push_back(std::string("Erro de sincronização: ") + error.what());
        }
        config_["refresh_token"] = firebase_->account().refresh_token;  // a refreshed login replaces the old one
        if (errors.size() == 2 && errors[0] == errors[1]) errors.pop_back();
    }
    std::string message;
    for (const std::string& error : errors) message += (message.empty() ? "" : " ") + error;
    if (dumps(config_) != before) {
        try {
            save_config();
        } catch (const std::exception& error) {
            message = std::string("Não foi possível guardar a configuração: ") + error.what();
        }
    }
    const std::lock_guard status(status_mutex_);
    error_ = std::move(message);
    if (errors.empty()) last_ok_ = endpoints_.now();
}

// ---- training data (cp-tools-data.json) ----

void Sync::backup(const std::string& text) {
    if (text.empty()) return;
    const fs::path folder = data_.path().parent_path() / "backups";
    fs::create_directory(folder);
    const std::time_t now = static_cast<std::time_t>(endpoints_.now());
    std::tm parts{};
    ::localtime_r(&now, &parts);
    char stamp[32];
    std::strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &parts);
    write_private(folder / ("cp-tools-data-" + std::string(stamp) + ".json"), text);

    std::vector<fs::path> backups;
    for (const auto& entry : fs::directory_iterator(folder)) {
        const std::string name = entry.path().filename().string();
        if (name.starts_with("cp-tools-data-") && name.ends_with(".json")) backups.push_back(entry.path());
    }
    std::ranges::sort(backups);
    std::error_code ignored;
    for (std::size_t i = 0; i + kBackupsKept < backups.size(); ++i) fs::remove(backups[i], ignored);
}

// Replaces the local file unless it changed since `expected` was read.
bool Sync::write_local(const std::string& text, const std::optional<std::string>& expected) {
    const std::lock_guard lock(data_.mutex());
    if (data_.read() != expected) return false;
    if (expected) backup(*expected);
    data_.replace(text);
    const std::lock_guard status(status_mutex_);
    written_.insert(file_revision(text));
    return true;
}

// One atomic write: the base file alone says which version was last in sync.
void Sync::agreed(const std::string& text) { write_private(folder_ / "sync-base.json", text); }

std::optional<std::string> Sync::base() const { return read_optional(folder_ / "sync-base.json"); }

void Sync::sync_data() {
    const auto note = [&](std::string text) {
        const std::lock_guard lock(status_mutex_);
        note_ = std::move(text);
    };
    std::optional<std::string> local = data_.read();
    const auto local_rev = revision(local), synced = revision(base());
    if (local && !local_rev) throw SyncError("cp-tools-data.json não é um ficheiro de dados válido; não foi enviado.");
    auto cloud_rev = revision(firebase_->get("data/rev"));
    if (cloud_rev == local_rev) {
        if (synced != local_rev && local) agreed(*local);
        return;
    }
    std::string etag = config_text("data_etag");
    if (local && cloud_rev && cloud_rev == synced && !etag.empty()) {
        // only this computer changed: no need to download first
    } else {
        Firebase::Value cloud = firebase_->get_with_etag("data");
        etag = std::move(cloud.etag);
        const Json* text = find_value(cloud.value, "text");
        const std::optional<std::string> cloud_text = text && text->is_string() ? std::optional(text->get<std::string>()) : std::nullopt;
        cloud_rev = revision(cloud_text);
        if (!cloud.value.is_null() && !cloud_rev) throw SyncError("Os dados na base de dados não são válidos; nada foi alterado.");
        if (cloud_rev && cloud_rev != local_rev && (!local || local_rev == synced)) {
            if (write_local(*cloud_text, local)) {  // only the other computer changed
                agreed(*cloud_text);
                config_["data_etag"] = etag;
                note("Dados atualizados a partir da base de dados.");
            }
            return;
        }
        if (cloud_rev && cloud_rev != local_rev && cloud_rev != synced) {  // both changed
            MergedFile merged = merge_files(base().value_or(""), local.value_or(""), *cloud_text);
            if (!write_local(merged.text, local)) return;
            local = std::move(merged.text);
            agreed(*cloud_text);  // if the upload below fails, the next merge starts from what was already merged in
            note("Alterações dos dois computadores juntas" +
                 (merged.conflicts ? "; em " + std::to_string(merged.conflicts) + " campo(s) ficou o valor deste computador." : std::string(".")));
        }
    }
    if (!local) return;
    const auto rev = file_revision(*local);
    const Json value{{"rev", rev ? Json(*rev) : Json()}, {"text", *local}, {"machine", machine_}, {"saved", endpoints_.now()}};
    config_.erase("data_etag");  // unknown for the value just written; the next upload reads it
    if (firebase_->put("data", value, etag)) agreed(*local);
}

// ---- AI-control sessions (cp-coach-blocker.json) ----

void Sync::sync_sessions() {
    if (!blocker_) return;
    Json local;
    {
        const std::lock_guard lock(blocker_->mutex());
        local = blocker_->state()["sessions"];
    }
    const std::string signature = sha256_hex(dumps(local));
    auto cloud_rev = revision(firebase_->get("sessions/rev"));
    if (cloud_rev && *cloud_rev == config_text("sessions_rev") && signature == config_text("sessions_signature")) return;

    const Firebase::Value cloud = firebase_->get_with_etag("sessions");
    Json cloud_list = Json::array();
    if (const Json* text = find_value(cloud.value, "text"); text && text->is_string() && !text->get<std::string>().empty()) {
        auto parsed = parse_json(text->get<std::string>());
        if (!parsed || !parsed->is_array()) throw SyncError("O registo de sessões na base de dados não é válido; nada foi alterado.");
        cloud_list = std::move(*parsed);
    }
    Json merged = merge_sessions(local, cloud_list, machine_, machine_id_);
    if (dumps(merged) != dumps(local)) {
        const std::lock_guard lock(blocker_->mutex());  // a session may have ended meanwhile: merge what is there now
        merged = merge_sessions(blocker_->state()["sessions"], cloud_list, machine_, machine_id_);
        blocker_->state()["sessions"] = merged;
        blocker_->save();
    }
    if (dumps(merged) != dumps(cloud_list) || cloud.value.is_null()) {
        cloud_rev = new_revision();
        if (!firebase_->put("sessions", Json{{"rev", *cloud_rev}, {"text", dumps(merged)}, {"saved", endpoints_.now()}}, cloud.etag)) return;
    }
    config_["sessions_rev"] = cloud_rev ? Json(*cloud_rev) : Json();
    config_["sessions_signature"] = sha256_hex(dumps(merged));
}

}  // namespace cpcoach
