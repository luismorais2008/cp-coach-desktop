#pragma once

#include "core/json.hpp"
#include "monitor/environment.hpp"
#include "monitor/history.hpp"

#include <atomic>
#include <map>
#include <mutex>
#include <set>
#include <stop_token>
#include <string>
#include <tuple>
#include <vector>

namespace cpcoach {

// What the blocker needs from the sync; null when there is none.
class SessionSync {
public:
    virtual ~SessionSync() = default;
    virtual Json status() = 0;
    virtual void trigger() = 0;  // something changed: upload soon
    virtual std::string machine() const = 0;
    virtual std::string machine_id() const = 0;
};

// The AI-control session: starts and ends it, keeps the network block in
// place through the root helper, terminates AI agents, reads the browser
// histories, and records every violation in cp-coach-blocker.json.
//
// The state is kept as the JSON document that is saved, so that fields
// written by other versions survive. Every public member takes the lock.
class Blocker {
public:
    explicit Blocker(Environment environment);

    // Requests from the page. Each throws UserError when refused.
    void start(const Json& mode, const Json& minutes, const Json& strictness);
    void stop(const Json& confirmation);
    void set_preferences(const Json& mode, const Json& minutes, const Json& strictness);
    void set_allowed(const Json& hosts);
    void lifecycle(std::string_view event);  // the window went to the background or came back
    void add_client(pid_t pid);              // a window that keeps the monitor alive

    Json status();

    // The monitoring loop; returns when `stop` is requested.
    void run(std::stop_token stop);
    // One round of that loop. `changed`: the watcher saw the block being touched.
    void tick(bool changed);

    // False once there is no session, no window and no history rescan left to wait for.
    bool busy();

    // For the sync: the lock guards state() and save().
    std::recursive_mutex& mutex() { return mutex_; }
    Json& state() { return state_; }
    void save();
    bool strict_session() const;  // caller holds the lock
    void attach(SessionSync* sync) { sync_ = sync; }
    const Environment& environment() const { return environment_; }

private:
    enum class Network { status, apply, refresh, remove };
    bool network(Network action);
    bool network_status();
    std::optional<Json> session_control(std::string_view verb, const Json* request = nullptr);
    void reconcile_emergencies(bool startup = false);
    void violation(Json& session, std::string_view kind, const std::string& key, Json details = Json::object());
    void scan_history(Json& session, double end);
    void rescan_finished();
    void scan_processes();
    void process_warning(const TrackedProcess& process, const std::string& error);
    void finish(std::string_view reason, std::optional<double> end_time = std::nullopt);
    void poll();
    void check_network();
    Json& current() { return state_["current"]; }
    bool restricted() const;  // a session that forbids AI is running

    struct Pending {
        double deadline = 0;
        TrackedProcess agent;
        std::vector<TrackedProcess> tree;  // descendants seen so far
    };

    Environment environment_;
    std::recursive_mutex mutex_;
    Json state_;
    Json network_;
    std::string network_error_;
    std::vector<std::string> monitor_errors_;
    double last_poll_ = 0, last_process_scan_ = 0, last_refresh_ = 0;
    std::map<std::string, Pending> pending_;
    std::set<std::tuple<pid_t, std::string, std::string>> process_warnings_;
    std::set<pid_t> clients_;
    SessionSync* sync_ = nullptr;
};

}  // namespace cpcoach
