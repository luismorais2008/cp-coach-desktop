#pragma once

#include "monitor/blocker.hpp"
#include "monitor/data_file.hpp"
#include "monitor/firebase.hpp"

#include <condition_variable>
#include <set>

namespace cpcoach {

// Keeps the training data and the list of finished sessions equal to the
// copy in a Firebase Realtime Database shared between computers. The local
// files stay the working copy; every replaced version goes to backups/.
class Sync : public SessionSync {
public:
    // `blocker` may be null (no sessions to sync). `config_folder` holds
    // sync.json (the login), sync-base.json (the last version both sides
    // agreed on) and machine-id.
    Sync(DataFile& data, Blocker* blocker, std::filesystem::path config_folder, FirebaseEndpoints endpoints = {});

    // Requests from the page. connect() throws UserError when refused.
    void connect(const Json& database_url, const Json& api_key, const Json& email, const Json& password);
    void disconnect();
    void tick();  // one round now; does nothing when not connected or paused

    // Runs a round every 30 seconds, and soon after trigger(), until stopped.
    void run(std::stop_token stop);

    Json status() override;
    void trigger() override;
    std::string machine() const override { return machine_; }
    std::string machine_id() const override { return machine_id_; }

    // True when the sync itself wrote this revision of the data file.
    bool wrote(const std::optional<std::string>& revision);

    static constexpr int kPollSeconds = 30;
    static constexpr std::size_t kBackupsKept = 14;

private:
    bool configured() const;
    bool paused();
    void save_config();
    void publish();  // refreshes what status() shows; caller holds tick_mutex_
    void sync_data();
    void sync_sessions();
    bool write_local(const std::string& text, const std::optional<std::string>& expected);
    void backup(const std::string& text);
    void agreed(const std::string& text);
    std::optional<std::string> base() const;
    std::string config_text(std::string_view key) const;

    DataFile& data_;
    Blocker* blocker_;
    std::filesystem::path folder_;
    FirebaseEndpoints endpoints_;
    std::string machine_, machine_id_;

    std::mutex tick_mutex_;  // one round at a time; guards config_ and firebase_
    Json config_ = Json::object();
    std::optional<Firebase> firebase_;

    std::mutex status_mutex_;  // what other threads read while a round is running
    Json shown_;
    std::string error_, note_;
    double last_ok_ = 0;
    bool connected_ = false;
    std::set<std::optional<std::string>> written_;

    std::mutex wake_mutex_;
    std::condition_variable_any wake_;
    bool triggered_ = false;
};

}  // namespace cpcoach
