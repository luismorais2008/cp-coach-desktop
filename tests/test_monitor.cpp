// The monitor's parts against a scratch directory: a fake /proc, browser
// profiles made on the spot, the real root helper code running on a scratch
// "system" with a fake nft, and a database that lives in memory.
#include "core/error.hpp"
#include "core/merge.hpp"
#include "helper/files.hpp"
#include "helper/helper.hpp"
#include "helper/hosts.hpp"
#include "monitor/http_api.hpp"
#include "monitor/watcher.hpp"
#include "sys/sqlite.hpp"
#include "sys/fd.hpp"

#include <gtest/gtest.h>
#include <httplib.h>
#include <sqlite3.h>

#include <sys/stat.h>
#include <sys/wait.h>

#include <csignal>
#include <fstream>
#include <thread>

using namespace cpcoach;
namespace fs = std::filesystem;

namespace {

void write(const fs::path& path, const std::string& text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}
std::string read(const fs::path& path) { return helper::read_file(path).value_or("<missing>"); }

void sql(const fs::path& database, const std::string& statements) {
    fs::create_directories(database.parent_path());
    sqlite3* handle = nullptr;
    ASSERT_EQ(sqlite3_open(database.c_str(), &handle), SQLITE_OK);
    char* message = nullptr;
    EXPECT_EQ(sqlite3_exec(handle, statements.c_str(), nullptr, nullptr, &message), SQLITE_OK) << (message ? message : "");
    sqlite3_free(message);
    sqlite3_close(handle);
}

// Runs the helper's verbs in this process, as the monitor's own user.
class DirectHelper : public HelperChannel {
public:
    explicit DirectHelper(const helper::System& system) : system_(system) {}
    bool installed() const override { return present; }
    bool available(Elevation how) const override { return present && how == Elevation::sudo; }
    ProcessResult call(Elevation, std::string_view verb, std::string_view input, std::chrono::milliseconds) override {
        calls.emplace_back(verb);
        int ends[2];
        EXPECT_EQ(::pipe(ends), 0);
        Fd in(ends[0]), feed(ends[1]);
        EXPECT_EQ(::write(feed.get(), input.data(), input.size()), static_cast<ssize_t>(input.size()));
        feed.reset();
        std::ostringstream out;
        try {
            helper::run(system_, {std::string(verb), std::to_string(::getuid()), in.get()}, out);
            return {0, out.str(), ""};
        } catch (const std::exception& error) {
            return {1, "", error.what()};
        }
    }
    std::unique_ptr<ChildProcess> watch() override { throw std::runtime_error("no watch in tests"); }

    bool present = true;
    std::vector<std::string> calls;

private:
    const helper::System& system_;
};

// users/<uid>/cp-coach/{data,sessions} of one database, with ETags.
struct FakeDatabase {
    Json data, sessions;
    int version = 0, requests = 0, puts = 0;
    bool offline = false;
    int fail_puts = 0;  // answer this many writes with 412, as if another computer wrote first

    HttpReply operator()(std::string_view method, const std::string& url, const std::string& body, const HttpHeaders& headers) {
        ++requests;
        if (offline) throw SyncError("Sem ligação à base de dados (teste).");
        if (url.starts_with("sign-in")) {
            if (Json::parse(body)["password"] != "secret") return {400, R"({"error":{"message":"INVALID_PASSWORD"}})", ""};
            return {200, R"({"localId":"u 1","refreshToken":"r1","idToken":"t1","expiresIn":"3600"})", ""};
        }
        if (url.starts_with("token")) return {200, R"({"refresh_token":"r2","id_token":"t2","expires_in":"3600"})", ""};
        const std::string prefix = "http://localhost:9000/users/u%201/cp-coach/";
        EXPECT_TRUE(url.starts_with(prefix)) << url;
        const std::string name = url.substr(prefix.size(), url.find(".json") - prefix.size());
        Json& node = name.starts_with("data") ? data : sessions;
        const std::string etag = "v" + std::to_string(version);
        if (method == "GET") return {200, dumps(name.ends_with("/rev") ? (node.is_object() ? node.value("rev", Json()) : Json()) : node), etag};
        EXPECT_EQ(method, "PUT");
        if (fail_puts > 0 || headers.at("if-match") != etag) {
            if (fail_puts > 0) --fail_puts;
            return {412, "{}", ""};
        }
        node = Json::parse(body);
        ++version, ++puts;
        return {200, body, ""};
    }
};

std::string data_text(const std::string& rev, const Json& fields) { return dumps(Json{{"cptools", 1}, {"rev", rev}, {"saved", "x"}, {"data", fields}}); }

class MonitorTest : public ::testing::Test {
protected:
    void SetUp() override {
        std::string name = (fs::temp_directory_path() / "cp-coach-monitor-XXXXXX").string();
        ASSERT_NE(::mkdtemp(name.data()), nullptr);
        root = name;
        ::chmod(root.c_str(), 0755);
        for (const char* folder : {"sys/etc", "sys/run", "sys/var/lib/cp-coach", "sys/usr/lib/firefox", "app", "home", "proc"}) fs::create_directories(root / folder);
        write(root / "sys/etc/hosts", "127.0.0.1 localhost\n");
        ::setenv("FAKE_NFT_STATE", (root / "nft-state").c_str(), 1);

        env.root = root / "app";
        env.home = root / "home";
        env.config = root / "home/.config/cp-coach";
        env.system.prefix = root / "sys";
        env.system.owner = ::getuid();
        env.system.group = ::getgid();
        env.system.nft = fs::path(CPCOACH_TEST_DIR) / "fake-nft";
        env.system.now = [this] { return now; };
        env.system.resolve = [](const std::string&) { return std::vector<std::string>{"93.184.216.34"}; };
        env.processes = ProcessTable(root / "proc", ::getuid(), ::getpid());  // never the real /proc: the tests must not signal real agents
        channel = std::make_shared<DirectHelper>(env.system);
        env.helper = channel;
        env.now = [this] { return now; };
        env.monotonic = [this] { return now; };
    }
    void TearDown() override { fs::remove_all(root); }

    bool blocked() const { return read(root / "sys/etc/hosts").find(helper::hosts_block()) != std::string::npos; }
    Json saved() const { return Json::parse(read(env.blocker_file())); }
    static std::vector<std::string> kinds(const Json& session) {
        std::vector<std::string> result;
        for (const Json& item : session["violations"]) result.push_back(item["kind"]);
        return result;
    }
    FirebaseEndpoints endpoints() {
        return {"sign-in", "token", [this](auto... arguments) { return database(arguments...); }, [this] { return now; }};
    }
    static void connect(Sync& sync) { sync.connect("http://localhost:9000", "key", "me@example.org", "secret"); }

    // A Chromium profile with one visit to an AI chat and one to a judge, at `when`.
    void chromium_history(double when) {
        const auto stamp = std::to_string(static_cast<long long>((when + 11644473600.0) * 1e6));
        sql(env.home / ".config/chromium/Default/History",
            "CREATE TABLE urls(id INTEGER PRIMARY KEY, url TEXT); CREATE TABLE visits(id INTEGER PRIMARY KEY, url INTEGER, visit_time INTEGER);"
            "INSERT INTO urls VALUES (1,'https://chatgpt.com/c/1'),(2,'https://codeforces.com/problemset'),(3,'https://chatgpt.com/c/2');"
            "INSERT INTO visits(url, visit_time) VALUES (1," + stamp + "),(2," + stamp + "),(3," + stamp + "+30000000),(1," + stamp + "+600000000);");
    }

    fs::path root;
    Environment env;
    std::shared_ptr<DirectHelper> channel;
    FakeDatabase database;
    double now = 1'000'000;
};

// ---- /proc ----

void fake_process(const fs::path& proc, int pid, int parent, const std::string& exe, const std::string& cmdline, const std::string& state = "S") {
    const fs::path folder = proc / std::to_string(pid);
    const std::string uid = std::to_string(::getuid());
    write(folder / "status", "Name:\tx\nUid:\t" + uid + "\t" + uid + "\t" + uid + "\t" + uid + "\n");
    write(folder / "stat", std::to_string(pid) + " (a (b) c) " + state + " " + std::to_string(parent) + std::string(" 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 0 ") +
                               std::to_string(pid * 10) + " 0 0\n");
    write(folder / "cmdline", cmdline);
    write(folder / "environ", std::string("A=1\0B=2\0", 8));
    fs::create_symlink(exe, folder / "exe");
}

TEST_F(MonitorTest, ProcessTableFindsAgentsAndTheirTrees) {
    const fs::path proc = root / "proc";
    fake_process(proc, 100, 1, "/usr/bin/bash", std::string("bash\0", 5));
    fake_process(proc, 200, 100, "/usr/local/bin/claude", std::string("claude\0--help\0", 14));
    fake_process(proc, 201, 200, "/usr/bin/node", std::string("node\0tool.js\0", 13));
    fake_process(proc, 202, 201, "/usr/bin/rg", std::string("rg\0x\0", 5));
    fake_process(proc, 300, 1, "/usr/local/bin/claude", std::string("claude\0", 7), "Z");
    fake_process(proc, 400, 1, "/usr/local/bin/claude", std::string("claude\0", 7));
    write(proc / "400/status", "Uid:\t0\t0\t0\t0\n");  // someone else's, e.g. a setuid program
    write(proc / "self-test/status", "not a process");

    const ProcessTable table(proc, ::getuid(), 100);
    EXPECT_FALSE(table.read(100));  // the monitor itself
    const auto agents = table.agents();
    ASSERT_EQ(agents.size(), 1u);
    EXPECT_EQ(agents[0].pid, 200);
    EXPECT_EQ(agents[0].start, "2000");
    EXPECT_EQ(agents[0].agent, "claude");
    EXPECT_EQ(agents[0].command_line, "claude --help");

    const auto tree = table.tree(agents[0]);
    ASSERT_EQ(tree.size(), 3u);
    EXPECT_EQ(tree[0].pid, 201);
    EXPECT_TRUE(tree[0].descendant);
    EXPECT_EQ(tree[1].pid, 202);
    EXPECT_EQ(tree[2].pid, 200);
    EXPECT_TRUE(table.alive(tree[1]));

    TrackedProcess reused = agents[0];
    reused.start = "1";  // the pid now names another process
    EXPECT_TRUE(table.tree(reused).empty());
    EXPECT_FALSE(table.alive(reused));
    EXPECT_FALSE(table.signal(reused, SIGTERM));
}

TEST_F(MonitorTest, SessionTerminatesARunningAgentAndItsChildren) {
    // A real process tree, visible through a /proc that holds nothing else.
    const fs::path agent = root / "bin/claude";
    fs::create_directories(agent.parent_path());
    fs::copy_file(CPCOACH_IDLE_BIN, agent);  // not /bin/sleep: it may be a multi-call binary that refuses another name
    const pid_t pid = ::fork();
    ASSERT_GE(pid, 0);
    if (pid == 0) {
        ::execl(agent.c_str(), "claude", "300", nullptr);
        ::_exit(127);
    }
    const auto link = [&] { fs::create_symlink("/proc/" + std::to_string(pid), root / "proc" / std::to_string(pid)); };
    for (int i = 0; i < 200 && !fs::read_symlink("/proc/" + std::to_string(pid) + "/exe").string().ends_with("claude"); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    link();

    Blocker blocker(env);
    blocker.start("practice-ai", 60, "web");
    blocker.tick(false);
    EXPECT_EQ(::waitpid(pid, nullptr, WNOHANG), 0) << "AI is allowed in this mode";
    blocker.stop("");

    blocker.start("contest", 60, "web");
    blocker.tick(false);
    int status = 0;
    ASSERT_EQ(::waitpid(pid, &status, 0), pid);
    EXPECT_TRUE(WIFSIGNALED(status));
    EXPECT_EQ(WTERMSIG(status), SIGTERM);
    Json violation = saved()["current"]["violations"][0];
    EXPECT_EQ(violation["kind"], "processo");
    EXPECT_EQ(violation["key"], "process:" + std::to_string(pid) + ":" + violation["start"].get<std::string>());
    EXPECT_EQ(violation["process"], "claude");
    EXPECT_EQ(violation["cmdline"], "claude 300");

    fs::remove(root / "proc" / std::to_string(pid));
    now += 2;
    blocker.tick(false);
    violation = saved()["current"]["violations"][0];
    EXPECT_EQ(violation["action"], "terminado");
    EXPECT_EQ(saved()["current"]["violations"].size(), 1u);
}

// ---- browser history ----

TEST_F(MonitorTest, HistorySourcesAndAiVisits) {
    chromium_history(now + 10);
    sql(env.home / ".mozilla/firefox/abc.default/places.sqlite",
        "CREATE TABLE moz_places(id INTEGER PRIMARY KEY, url TEXT); CREATE TABLE moz_historyvisits(id INTEGER PRIMARY KEY, place_id INTEGER, visit_date INTEGER);"
        "INSERT INTO moz_places VALUES (1,'https://claude.ai/new'),(2,'https://cses.fi/');"
        "INSERT INTO moz_historyvisits(place_id, visit_date) VALUES (1,1000020000000),(2,1000020000000),(1,5);");
    sql(env.home / "elsewhere/places.sqlite", "CREATE TABLE moz_places(id INTEGER PRIMARY KEY, url TEXT);");
    write(env.home / ".mozilla/firefox/profiles.ini", "[Profile0]\nName=x\nPath=abc.default\n\n[Profile1]\nPath = " + (env.home / "elsewhere").string() + "\n");
    write(env.home / ".config/other-app/History", "not a browser");

    const auto sources = history_sources(env.home, env.processes);
    ASSERT_EQ(sources.size(), 3u);
    EXPECT_EQ(sources[0].browser, "Chromium: " + (env.home / ".config/chromium/Default").string());
    EXPECT_EQ(sources[1].browser, "Firefox: abc.default");
    EXPECT_EQ(sources[2].browser, "Firefox: elsewhere");

    const auto chromium = ai_visits(sources[0].path, now, now + 100);
    ASSERT_EQ(chromium.size(), 2u);
    EXPECT_EQ(chromium[0].url, "https://chatgpt.com/c/1");
    EXPECT_NEAR(chromium[0].time, now + 10, 1e-3);
    const auto firefox = ai_visits(sources[1].path, now, now + 100);
    ASSERT_EQ(firefox.size(), 1u);
    EXPECT_EQ(firefox[0].url, "https://claude.ai/new");
    EXPECT_DOUBLE_EQ(firefox[0].time, now + 20);
    EXPECT_THROW(ai_visits(sources[2].path, 0, 1), SqliteError);
    EXPECT_FALSE(fs::exists(sources[0].path + "-journal"));
}

// ---- the session ----

TEST_F(MonitorTest, SessionBlocksTheNetworkAndStopPutsItBack) {
    Blocker blocker(env);
    EXPECT_EQ(blocker.status()["current"], nullptr);
    blocker.start("practice-no-ai", 90, "web");
    EXPECT_TRUE(blocked());
    Json status = blocker.status();
    EXPECT_EQ(status["network"]["active"], true);
    EXPECT_EQ(status["current"]["mode"], "practice-no-ai");
    EXPECT_EQ(status["current"]["deadline"], now + 5400);
    EXPECT_EQ(status["current"]["restriction_recorded"], true);
    EXPECT_EQ(status["current"]["id"].get<std::string>().size(), 32u);
    EXPECT_EQ(status["idle"], (Json{{"mode", "practice-no-ai"}, {"minutes", 90}}));
    EXPECT_EQ(status["now"], now);
    EXPECT_EQ(status["sync"], nullptr);
    EXPECT_EQ(saved()["current"]["id"], status["current"]["id"]);
    EXPECT_EQ(fs::status(env.blocker_file()).permissions(), fs::perms::owner_read | fs::perms::owner_write);
    EXPECT_THROW(blocker.start("contest", 10, "web"), UserError);
    EXPECT_THROW(blocker.set_allowed(Json::array({"example.org"})), UserError);

    now += 60;
    blocker.lifecycle("background");
    blocker.stop("");
    EXPECT_FALSE(blocked());
    status = blocker.status();
    EXPECT_EQ(status["current"], nullptr);
    ASSERT_EQ(status["sessions"].size(), 1u);
    const Json& session = status["sessions"][0];
    EXPECT_EQ(session["end"], now);
    EXPECT_EQ(session["end_reason"], "manual");
    EXPECT_EQ(session["history_rescans"], Json::array({now + 15, now + 60}));
    EXPECT_EQ(session["lifecycle"][0]["event"], "background");
    EXPECT_TRUE(session["violations"].empty());
    EXPECT_TRUE(Json::parse(channel->call(Elevation::sudo, "journal", "", {}).out)["events"].empty());  // a normal end is no emergency
    EXPECT_TRUE(blocker.busy());  // the history is read again after the end
    now += 61;
    blocker.tick(false);
    EXPECT_FALSE(blocker.busy());
}

TEST_F(MonitorTest, RequestsAreValidated) {
    Blocker blocker(env);
    EXPECT_THROW(blocker.start("party", 60, "web"), UserError);
    EXPECT_THROW(blocker.start("contest", 0, "web"), UserError);
    EXPECT_THROW(blocker.start("contest", 10081, "web"), UserError);
    EXPECT_THROW(blocker.start("contest", true, "web"), UserError);
    EXPECT_THROW(blocker.start("contest", "60", "web"), UserError);
    EXPECT_THROW(blocker.start("contest", 60, "loose"), UserError);
    EXPECT_THROW(blocker.start(nullptr, 60, "web"), UserError);
    EXPECT_THROW(blocker.set_allowed(Json::array({"not a host"})), UserError);
    EXPECT_FALSE(fs::exists(env.blocker_file()));
    blocker.set_preferences("contest", 7.5, "strict");
    blocker.set_allowed("Example.org\n*.codeforces.com");
    EXPECT_EQ(saved()["idle"], (Json{{"mode", "contest"}, {"minutes", 7.5}}));
    EXPECT_EQ(saved()["allowed"], Json::array({"*.codeforces.com", "example.org"}));
    blocker.add_client(::getpid());  // not in the scratch /proc: ignored
    EXPECT_FALSE(blocker.busy());
}

TEST_F(MonitorTest, ContestEndsEarlyOnlyWithConfirmationAndOnTimeByItself) {
    Blocker blocker(env);
    blocker.start("contest", 10, "web");
    EXPECT_THROW(blocker.stop(""), UserError);
    EXPECT_TRUE(blocked());
    blocker.stop("TERMINAR CONTEST");
    EXPECT_EQ(saved()["sessions"][0]["end_reason"], "early");
    EXPECT_EQ(kinds(saved()["sessions"][0]), std::vector<std::string>{"fim antecipado"});

    blocker.start("contest", 10, "web");
    now += 601;
    blocker.tick(false);
    const Json session = saved()["sessions"][1];
    EXPECT_EQ(saved()["current"], nullptr);
    EXPECT_EQ(session["end_reason"], "time");
    EXPECT_EQ(session["end"], session["deadline"]);
    EXPECT_TRUE(session["violations"].empty());
    EXPECT_FALSE(blocked());
}

TEST_F(MonitorTest, TamperingIsRecordedAndUndone) {
    Blocker blocker(env);
    blocker.start("practice-no-ai", 60, "web");
    write(root / "sys/etc/hosts", "127.0.0.1 localhost\n");
    now += 1;
    blocker.tick(true);
    EXPECT_TRUE(blocked());
    const Json session = saved()["current"];
    EXPECT_EQ(kinds(session), std::vector<std::string>{"bloqueio"});
    EXPECT_EQ(session["violations"][0]["key"], "tamper:" + std::to_string(static_cast<long long>(now) / 30));
    EXPECT_EQ(blocker.status()["network"]["active"], true);
}

TEST_F(MonitorTest, StrictSessionUsesTheFirewallAndTheSessionList) {
    Blocker blocker(env);
    blocker.set_allowed(Json::array({"codeforces.com", "*.example.org"}));
    blocker.start("contest", 60, "strict");
    EXPECT_TRUE(blocker.strict_session());
    Json status = blocker.status();
    EXPECT_EQ(status["network"]["active"], true) << status["network"];
    EXPECT_EQ(status["network"]["allowed"], Json::array({"*.example.org", "codeforces.com"}));
    EXPECT_TRUE(fs::exists(root / "sys/run/cp-coach-strict.json"));
    EXPECT_NE(read(root / "nft-state").find("cp_coach"), std::string::npos);

    // The addresses behind the allowed names are looked up again every three minutes.
    const auto refreshes = [&] { return std::ranges::count(channel->calls, "refresh"); };
    now += 100;
    blocker.tick(false);
    EXPECT_EQ(refreshes(), 0);
    now += 100;
    blocker.tick(false);
    EXPECT_EQ(refreshes(), 1);

    fs::remove(root / "nft-state");  // someone flushed the rules
    now += 1;
    blocker.tick(false);
    EXPECT_EQ(kinds(saved()["current"]), std::vector<std::string>{"bloqueio"});
    EXPECT_EQ(blocker.status()["network"]["active"], true);

    blocker.stop("TERMINAR CONTEST");
    EXPECT_FALSE(fs::exists(root / "sys/run/cp-coach-strict.json"));
    EXPECT_FALSE(blocked());
}

TEST_F(MonitorTest, MissingHelperIsReportedAndTheSessionStillRuns) {
    channel->present = false;
    Blocker blocker(env);
    blocker.start("practice-no-ai", 60, "web");
    Json status = blocker.status();
    EXPECT_EQ(status["network"]["active"], false);
    EXPECT_FALSE(blocked());
    EXPECT_EQ(status["current"].contains("restriction_recorded"), false);
    now += 6;
    blocker.tick(false);
    EXPECT_TRUE(saved()["current"]["violations"].empty());
    blocker.stop("");
    EXPECT_EQ(saved()["sessions"][0]["end_reason"], "manual");
}

TEST_F(MonitorTest, AiVisitsBecomeViolationsOncePerSiteAndWindow) {
    Blocker blocker(env);
    blocker.start("practice-no-ai", 60, "web");
    chromium_history(now + 10);
    now += 20;
    blocker.tick(false);
    Json session = saved()["current"];
    ASSERT_EQ(kinds(session), std::vector<std::string>{"histórico"});
    const Json first = session["violations"][0];
    EXPECT_EQ(first["url"], "https://chatgpt.com/c/1");
    EXPECT_EQ(first["domain"], "chatgpt.com");
    EXPECT_EQ(first["browser"], "Chromium: " + (env.home / ".config/chromium/Default").string());
    EXPECT_NEAR(first["visit_time"].get<double>(), now - 10, 1e-3);
    EXPECT_EQ(session["history_sources"].size(), 1u);

    // The visits at +40 s (same site, inside two minutes) and +610 s (a new window) are still to come.
    now += 700;
    blocker.stop("");
    session = saved()["sessions"][0];
    EXPECT_EQ(session["violations"].size(), 2u);
    EXPECT_EQ(session["violations"][1]["url"], "https://chatgpt.com/c/1");

    // A visit written late by the browser is found by the rescan after the end.
    sql(env.home / ".config/chromium/Default/History", "INSERT INTO urls VALUES (9,'https://claude.ai/chat');"
        "INSERT INTO visits(url, visit_time) SELECT 9, visit_time + 5000000 FROM visits WHERE id = 1;");
    now += 16;
    blocker.tick(false);
    session = saved()["sessions"][0];
    EXPECT_EQ(session["violations"].size(), 3u);
    EXPECT_EQ(session["violations"][2]["domain"], "claude.ai");
    EXPECT_EQ(session["history_rescans"].size(), 1u);
}

TEST_F(MonitorTest, RestartDuringASessionRecordsTheGap) {
    {
        Blocker blocker(env);
        blocker.start("contest", 60, "web");
    }
    now += 5;
    { Blocker resumed(env); }  // a quick restart is not worth a mention
    EXPECT_TRUE(saved()["current"]["violations"].empty());

    now += 295;
    {
        Blocker resumed(env);
        const Json session = saved()["current"];
        ASSERT_EQ(kinds(session), std::vector<std::string>{"monitorização interrompida"});
        EXPECT_EQ(session["broken"], true);
        EXPECT_EQ(session["violations"][0]["gap_seconds"], 300.0);
        EXPECT_NE(session["violations"][0]["message"].get<std::string>().find("300.0 s sem heartbeat"), std::string::npos);
        EXPECT_TRUE(blocked());
    }

    // The block is gone when the monitor comes back (a reboot clears nothing here, so remove it by hand).
    write(root / "sys/etc/hosts", "127.0.0.1 localhost\n");
    now += 5;
    Blocker resumed(env);
    const Json state = saved();
    EXPECT_EQ(state["current"], nullptr);
    EXPECT_EQ(state["sessions"][0]["end_reason"], "emergency");
    EXPECT_EQ(kinds(state["sessions"][0]), (std::vector<std::string>{"monitorização interrompida", "saída de emergência", "saída de emergência"}));  // the gap, and the helper's own record of it
}

TEST_F(MonitorTest, BlockRemovedBehindTheMonitorEndsTheSessionAsAnEmergency) {
    Blocker blocker(env);
    blocker.start("contest", 60, "web");
    now += 100;
    env.system.now = [this] { return now; };
    channel->call(Elevation::sudo, "remove", "", {});  // what "sudo cp-coach-hosts-helper remove" in a terminal does
    now += 6;
    blocker.tick(true);
    const Json state = saved();
    EXPECT_EQ(state["current"], nullptr);
    ASSERT_EQ(state["sessions"].size(), 1u);
    EXPECT_EQ(state["sessions"][0]["end_reason"], "emergency");
    EXPECT_EQ(state["sessions"][0]["end"], now - 6);
    EXPECT_EQ(kinds(state["sessions"][0]), std::vector<std::string>{"saída de emergência"});
    EXPECT_EQ(state["journal_seen"].size(), 1u);
    blocker.tick(true);
    EXPECT_EQ(saved()["sessions"][0]["violations"].size(), 1u);
}

TEST_F(MonitorTest, UnreadableProfileFolderDoesNotKeepASessionFromEnding) {
    Blocker blocker(env);
    blocker.start("practice-no-ai", 60, "web");
    fs::create_directories(env.home / ".mozilla/firefox");
    fs::create_directories(env.home / ".config/chromium/Default");
    std::ofstream(env.home / ".config/chromium/Default/History") << "";
    fs::permissions(env.home / ".mozilla/firefox", fs::perms::none);
    blocker.stop("");
    fs::permissions(env.home / ".mozilla/firefox", fs::perms::owner_all);
    EXPECT_EQ(saved()["sessions"][0]["history_sources"].size(), 1u);  // the other browser is still found
    EXPECT_EQ(saved()["current"], nullptr);
    EXPECT_EQ(saved()["sessions"].size(), 1u);
    EXPECT_FALSE(blocked());
}

TEST_F(MonitorTest, StateWrittenByThePythonVersionIsKeptAsItIs) {
    // Field order, unknown fields, integer and decimal numbers and non-ASCII text all survive a load and save.
    const std::string python = R"({
  "current": null,
  "sessions": [
    {
      "id": "0123456789abcdef0123456789abcdef",
      "mode": "contest",
      "strictness": "web",
      "allowed": [
        "codeforces.com"
      ],
      "start": 1795890000.5,
      "heartbeat": 1795890100.25,
      "minutes": 120,
      "deadline": 1795897200.5,
      "violations": [
        {
          "kind": "histórico",
          "key": "x:1795890050.123457:https://chatgpt.com/",
          "time": 1795890060.0,
          "url": "https://chatgpt.com/"
        }
      ],
      "future_field": {
        "a": [
          1,
          2.5,
          "três"
        ]
      },
      "end": 1795890100.25,
      "end_reason": "manual",
      "history_rescans": []
    }
  ],
  "idle": {
    "mode": "contest",
    "minutes": 120
  },
  "allowed": [
    "codeforces.com"
  ],
  "journal_seen": [],
  "allowed_rev": 1
})";
    write(env.blocker_file(), python);
    Blocker blocker(env);
    blocker.save();
    EXPECT_EQ(read(env.blocker_file()), python);

    write(env.blocker_file(), "{ not json");
    EXPECT_THROW(Blocker{env}, std::exception);  // never start over an unreadable history
    EXPECT_EQ(read(env.blocker_file()), "{ not json");
}

TEST_F(MonitorTest, SavedListThatAllowsAtCoderGetsAtCoderProblemsOnce) {
    write(env.blocker_file(), R"({"allowed": ["atcoder.jp", "codeforces.com"]})");
    {
        Blocker blocker(env);
        EXPECT_EQ(blocker.status()["allowed"], Json::array({"atcoder.jp", "codeforces.com", "kenkoooo.com"}));
        blocker.set_allowed(Json::array({"atcoder.jp"}));  // taken out again by the user
    }
    EXPECT_EQ(Blocker(env).status()["allowed"], Json::array({"atcoder.jp"}));

    // the list stays sorted, as the helper reports it, and a full one (128 names) is left alone
    write(env.blocker_file(), R"({"allowed": ["atcoder.jp", "vjudge.net"]})");
    EXPECT_EQ(Blocker(env).status()["allowed"], Json::array({"atcoder.jp", "kenkoooo.com", "vjudge.net"}));
    Json full = Json::array({"atcoder.jp"});
    for (int i = 0; i < 127; ++i) full.push_back("h" + std::to_string(1000 + i) + ".example.org");
    write(env.blocker_file(), dumps(Json{{"allowed", full}}));
    EXPECT_EQ(Blocker(env).status()["allowed"], full);

    write(env.blocker_file(), R"({"allowed": ["codeforces.com"]})");  // a list without AtCoder is left alone
    EXPECT_EQ(Blocker(env).status()["allowed"], Json::array({"codeforces.com"}));
}

// ---- sync ----

TEST_F(MonitorTest, SyncUploadsDownloadsAndMergesWithBackups) {
    DataFile data(env.data_file());
    write(data.path(), data_text("r1", {{"a", "1"}}));
    Sync sync(data, nullptr, env.config, endpoints());
    EXPECT_EQ(sync.status()["configured"], false);
    sync.tick();
    EXPECT_EQ(database.requests, 0);

    EXPECT_THROW(sync.connect("https://example.org", "key", "me@example.org", "secret"), UserError);
    EXPECT_THROW(sync.connect("http://localhost:9000", "key", "me@example.org", ""), UserError);
    try {
        sync.connect("http://localhost:9000", "key", "me@example.org", "wrong");
        FAIL();
    } catch (const UserError& error) {
        EXPECT_STREQ(error.what(), "Autenticação Firebase recusada: INVALID_PASSWORD.");
    }
    connect(sync);
    Json status = sync.status();
    EXPECT_EQ(status["configured"], true);
    EXPECT_EQ(status["email"], "me@example.org");
    EXPECT_EQ(status["error"], "");
    EXPECT_EQ(status["last_ok"], now);
    EXPECT_EQ(database.data["rev"], "r1");
    EXPECT_EQ(database.data["text"], read(data.path()));
    const Json config = Json::parse(read(env.config / "sync.json"));
    EXPECT_EQ(config["uid"], "u 1");
    EXPECT_FALSE(config.contains("password"));
    EXPECT_EQ(fs::status(env.config / "sync.json").permissions(), fs::perms::owner_read | fs::perms::owner_write);
    EXPECT_EQ(read(env.config / "sync-base.json"), read(data.path()));

    // Nothing changed anywhere: one cheap request per node, no write.
    const int puts = database.puts;
    sync.tick();
    EXPECT_EQ(database.puts, puts);

    // Only the other computer changed: its version replaces ours, which goes to backups/.
    const std::string ours = read(data.path());
    database.data = Json{{"rev", "r2"}, {"text", data_text("r2", {{"a", "1"}, {"b", "2"}})}};
    ++database.version;
    sync.tick();
    EXPECT_EQ(read(data.path()), data_text("r2", {{"a", "1"}, {"b", "2"}}));
    EXPECT_TRUE(sync.wrote("r2"));
    EXPECT_FALSE(sync.wrote("r1"));
    std::vector<fs::path> backups;
    for (const auto& entry : fs::directory_iterator(env.root / "backups")) backups.push_back(entry.path());
    ASSERT_EQ(backups.size(), 1u);
    EXPECT_EQ(read(backups[0]), ours);
    EXPECT_EQ(sync.status()["note"], "Dados atualizados a partir da base de dados.");

    // Only this computer changed: uploaded with the ETag kept from the download, without reading first.
    write(data.path(), data_text("r3", {{"a", "1"}, {"b", "2"}, {"c", "3"}}));
    sync.tick();
    EXPECT_EQ(database.data["rev"], "r3");

    // Both changed: merged key by key, written locally and uploaded.
    write(data.path(), data_text("r4", {{"a", "1"}, {"b", "2"}, {"c", "3"}, {"mine", "m"}}));
    database.data = Json{{"rev", "r5"}, {"text", data_text("r5", {{"a", "changed"}, {"b", "2"}, {"c", "3"}})}};
    ++database.version;
    sync.tick();
    const Json merged = Json::parse(read(data.path()));
    EXPECT_EQ(merged["data"], (Json{{"a", "changed"}, {"b", "2"}, {"c", "3"}, {"mine", "m"}}));
    EXPECT_EQ(database.data["rev"], merged["rev"]);
    EXPECT_EQ(sync.status()["note"], "Alterações dos dois computadores juntas.");

    // Another computer writes between our read and our write: nothing is lost, the next round merges.
    write(data.path(), data_text("r6", merged["data"]));
    database.fail_puts = 1;
    sync.tick();
    EXPECT_EQ(database.data["rev"], merged["rev"]);
    sync.tick();
    EXPECT_EQ(database.data["rev"], "r6");

    // Offline: the error is shown and the local file is untouched.
    database.offline = true;
    write(data.path(), data_text("r7", merged["data"]));
    sync.tick();
    EXPECT_EQ(sync.status()["error"], "Sem ligação à base de dados (teste).");
    database.offline = false;

    // A local file that is not a data file is never uploaded.
    write(data.path(), "garbage");
    sync.tick();
    EXPECT_EQ(sync.status()["error"], "cp-tools-data.json não é um ficheiro de dados válido; não foi enviado.");
    EXPECT_EQ(database.data["rev"], "r6");

    sync.disconnect();
    EXPECT_EQ(sync.status()["configured"], false);
    EXPECT_EQ(Json::parse(read(env.config / "sync.json")).contains("refresh_token"), false);
    const int requests = database.requests;
    sync.tick();
    EXPECT_EQ(database.requests, requests);

    // A second start reads the saved login.
    connect(sync);
    Sync again(data, nullptr, env.config, endpoints());
    EXPECT_EQ(again.status()["configured"], true);
    EXPECT_EQ(again.machine_id(), sync.machine_id());
    EXPECT_EQ(again.machine_id().size(), 32u);
}

TEST_F(MonitorTest, WatcherNoticesAFileCreatedReplacedAndDeleted) {
    using namespace std::chrono_literals;
    const fs::path target = root / "sys/etc/chromium/policies/managed/cp-coach.json";
    fs::create_directories(target.parent_path());
    NetworkWatcher watcher(env);
    EXPECT_FALSE(watcher.wait(0ms));
    write(target, "{}");
    EXPECT_TRUE(watcher.wait(0ms));
    write(root / "replacement", "{\"a\": 1}");
    fs::rename(root / "replacement", target);
    EXPECT_TRUE(watcher.wait(0ms));
    fs::remove(target);
    EXPECT_TRUE(watcher.wait(0ms));
    EXPECT_FALSE(watcher.wait(0ms));
    write(root / "sys/etc/hosts", "127.0.0.1 localhost\n127.0.0.1 other\n");
    EXPECT_TRUE(watcher.wait(0ms));
}

TEST_F(MonitorTest, FirstRunKeepsACopyOfTheDataAsFound) {
    const std::string data = "{\"rev\": \"r0\", \"data\": {\"olá\": \"1\"}}\n";
    write(env.root / "cp-tools-data.json", data);
    write(env.root / "cp-coach-blocker.json", "{\"current\": null}");
    fs::create_directories(env.root / "backups/.antes-do-cpp.parcial");  // left by a run cut short
    write(env.root / "backups/.antes-do-cpp.parcial/cp-tools-data.json", "half");

    EXPECT_TRUE(keep_first_run_copy(env.root));
    const fs::path copy = env.root / "backups/antes-do-cpp";
    EXPECT_EQ(read(copy / "cp-tools-data.json"), data);
    EXPECT_EQ(read(copy / "cp-coach-blocker.json"), "{\"current\": null}");
    EXPECT_EQ(fs::status(copy).permissions(), fs::perms::owner_all);
    EXPECT_FALSE(fs::exists(env.root / "backups/.antes-do-cpp.parcial"));

    // Only once: what the program wrote later is not what the copy is for.
    write(env.root / "cp-tools-data.json", "changed");
    EXPECT_FALSE(keep_first_run_copy(env.root));
    EXPECT_EQ(read(copy / "cp-tools-data.json"), data);
}

TEST_F(MonitorTest, FirstRunWithoutDataCopiesNothing) {
    EXPECT_FALSE(keep_first_run_copy(env.root));
    EXPECT_FALSE(keep_first_run_copy(env.root));
    EXPECT_TRUE(fs::is_empty(env.root / "backups/antes-do-cpp"));
}

TEST_F(MonitorTest, SyncKeepsOnlyTheLastBackups) {
    DataFile data(env.data_file());
    write(data.path(), data_text("r0", {{"n", "0"}}));
    Sync sync(data, nullptr, env.config, endpoints());
    connect(sync);
    for (int i = 1; i <= 20; ++i) {
        now += 60;
        const std::string rev = "c" + std::to_string(i);
        database.data = Json{{"rev", rev}, {"text", data_text(rev, {{"n", std::to_string(i)}})}};
        ++database.version;
        sync.tick();
    }
    EXPECT_EQ(std::distance(fs::directory_iterator(env.root / "backups"), fs::directory_iterator{}), 14);
    EXPECT_EQ(Json::parse(read(data.path()))["data"]["n"], "20");
}

TEST_F(MonitorTest, SessionsAreSharedAndSyncPausesInStrictSessions) {
    DataFile data(env.data_file());
    Blocker blocker(env);
    Sync sync(data, &blocker, env.config, endpoints());
    connect(sync);
    EXPECT_EQ(blocker.status()["sync"]["configured"], true);

    blocker.start("practice-no-ai", 60, "web");
    now += 60;
    blocker.stop("");
    sync.tick();
    Json cloud = Json::parse(database.sessions["text"].get<std::string>());
    ASSERT_EQ(cloud.size(), 1u);
    EXPECT_EQ(cloud[0]["machine_id"], sync.machine_id());
    EXPECT_EQ(cloud[0]["machine"], sync.machine());

    // A session from another computer arrives, without that computer's pending history rescans.
    cloud.push_back(Json{{"id", std::string(32, 'b')}, {"mode", "contest"}, {"start", 5}, {"end", 6}, {"machine", "laptop"}, {"machine_id", "other"},
                         {"violations", Json::array()}, {"history_rescans", Json::array({7, 8})}});
    database.sessions = Json{{"rev", "s2"}, {"text", dumps(cloud)}};
    ++database.version;
    sync.tick();
    const Json sessions = saved()["sessions"];
    ASSERT_EQ(sessions.size(), 2u);
    EXPECT_EQ(sessions[0]["machine"], "laptop");
    EXPECT_TRUE(sessions[0]["history_rescans"].empty());
    EXPECT_EQ(sessions[1]["machine_id"], sync.machine_id());

    blocker.start("contest", 60, "strict");
    EXPECT_EQ(sync.status()["paused"], true);
    const int requests = database.requests;
    sync.tick();
    EXPECT_EQ(database.requests, requests);
    EXPECT_THROW(connect(sync), UserError);
    blocker.stop("TERMINAR CONTEST");
    EXPECT_EQ(sync.status()["paused"], false);
    sync.tick();
    EXPECT_EQ(Json::parse(database.sessions["text"].get<std::string>()).size(), 3u);
}

TEST(Proxy, FollowsTheEnvironment) {
    for (const char* name : {"https_proxy", "HTTPS_PROXY", "http_proxy", "no_proxy", "NO_PROXY"}) ::unsetenv(name);
    EXPECT_FALSE(proxy_for("https", "x.firebaseio.com"));
    ::setenv("HTTPS_PROXY", "http://me:p%40ss@proxy.example:3128/", 1);
    const auto proxy = proxy_for("https", "x.firebaseio.com:443");
    ASSERT_TRUE(proxy);
    EXPECT_EQ(proxy->host, "proxy.example");
    EXPECT_EQ(proxy->port, 3128);
    EXPECT_TRUE(proxy->authenticated);
    EXPECT_FALSE(proxy_for("http", "localhost:9000"));
    ::setenv("https_proxy", "other.example", 1);  // lower case wins, and the scheme and port are optional
    EXPECT_EQ(proxy_for("https", "x.firebaseio.com")->host, "other.example");
    EXPECT_EQ(proxy_for("https", "x.firebaseio.com")->port, 443);
    EXPECT_FALSE(proxy_for("https", "x.firebaseio.com")->authenticated);
    ::setenv("https_proxy", "", 1);  // an empty lower-case setting switches the upper-case one off
    EXPECT_FALSE(proxy_for("https", "x.firebaseio.com"));
    ::setenv("https_proxy", "other.example", 1);
    ::setenv("no_proxy", "localhost, .firebaseio.com", 1);
    EXPECT_FALSE(proxy_for("https", "x.firebaseio.com"));
    EXPECT_TRUE(proxy_for("https", "notfirebaseio.com"));
    ::setenv("no_proxy", "*", 1);
    EXPECT_FALSE(proxy_for("https", "example.org"));
    for (const char* name : {"https_proxy", "HTTPS_PROXY", "no_proxy"}) ::unsetenv(name);
}

// ---- HTTP ----

TEST_F(MonitorTest, HttpApiAnswersThePage) {
    write(env.root / "cp-tools.html", "<html><head><title>CP Tools</title></head><body>  cur = tab;\nx</body></html>");
    write(env.root / "cp-coach-panel.html", "<div id=panel></div>");
    DataFile data(env.data_file());
    Blocker blocker(env);
    Sync sync(data, &blocker, env.config, endpoints());
    HttpApi api(env.root, data, blocker, &sync);
    const auto request = [&](std::string method, std::string path, std::string body = "", bool marked = true, std::string host = "localhost:8765") {
        std::string query;
        if (const auto at = path.find('?'); at != std::string::npos) query = path.substr(at + 1), path.resize(at);
        return api.handle({std::move(method), std::move(path), std::move(query), std::move(host), std::move(body), marked});
    };

    EXPECT_EQ(request("GET", "/").body, "<html><head><title>CP Coach — CP Tools</title></head><body>  cur = tab;\n  show(tab);\nx<div id=panel></div></body></html>");
    EXPECT_EQ(request("GET", "/").content_type, "text/html; charset=utf-8");
    EXPECT_EQ(request("GET", "/cp-tools.html?desktop=1").body, request("GET", "/").body);
    EXPECT_EQ(request("GET", "/nothing").status, 404);

    // AtCoder's contests: fetched by the monitor, kept for ten minutes, a failure not kept
    int fetched = 0;
    HttpReply answer{503, "", ""};
    api.transport = [&](std::string_view method, const std::string& url, const std::string&, const HttpHeaders&) {
        ++fetched;
        EXPECT_EQ(method, "GET");
        EXPECT_EQ(url, "https://atcoder.jp/contests/?lang=en");
        if (answer.status == 0) throw SyncError("sem rede");
        return answer;
    };
    EXPECT_EQ(request("GET", "/atcoder/schedule").status, 502);
    answer.status = 0;
    EXPECT_EQ(request("GET", "/atcoder/schedule").body, R"({"error":"sem rede"})");
    answer = {200, "<div id=\"contest-table-upcoming\"><tr><td><time class='fixtime'>2026-12-05 21:00:00+0900</time></td><td><span title=\"Algorithm\"></span>"
                   "<a href=\"/contests/abc487\">ABC 487</a></td><td class=\"text-center\">01:40</td></tr></div>", ""};
    EXPECT_EQ(request("GET", "/atcoder/schedule").body, R"([{"id":"abc487","name":"ABC 487","t":1796472000,"d":6000}])");
    answer.status = 500;
    EXPECT_EQ(request("GET", "/atcoder/schedule").status, 200);
    EXPECT_EQ(fetched, 3);
    EXPECT_EQ(request("GET", "/atcoder/schedule", "", true, "evil.example").status, 403);

    // AtCoder Problems' lists, passed on as they come and kept for an hour; a failure is not kept
    std::vector<std::string> urls;
    api.transport = [&](std::string_view, const std::string& url, const std::string&, const HttpHeaders&) {
        urls.push_back(url);
        if (answer.status == 0) throw SyncError("sem rede");
        return answer;
    };
    answer = {500, "[]", ""};
    EXPECT_EQ(request("GET", "/atcoder/resources/problems.json").body, R"({"error":"O AtCoder Problems respondeu 500."})");
    answer = {200, "<html>", ""};
    EXPECT_EQ(request("GET", "/atcoder/resources/problems.json").status, 502);
    answer.status = 0;
    EXPECT_EQ(request("GET", "/atcoder/resources/problems.json").body, R"({"error":"sem rede"})");
    answer = {200, R"([{"id":"abc001_a"}])", ""};
    EXPECT_EQ(request("GET", "/atcoder/resources/problems.json").body, R"([{"id":"abc001_a"}])");
    answer = {200, R"({"abc001_a":{"difficulty":5}})", ""};
    EXPECT_EQ(request("GET", "/atcoder/resources/problems.json").body, R"([{"id":"abc001_a"}])");
    EXPECT_EQ(request("GET", "/atcoder/resources/problem-models.json").body, R"({"abc001_a":{"difficulty":5}})");
    EXPECT_EQ(request("GET", "/atcoder/resources/contests.json").status, 200);
    EXPECT_EQ(request("GET", "/atcoder/resources/contest-problem.json").status, 200);
    EXPECT_EQ(urls.size(), 7u);
    EXPECT_EQ(urls.back(), "https://kenkoooo.com/atcoder/resources/contest-problem.json");
    EXPECT_EQ(request("GET", "/atcoder/resources/../atcoder-api/v3/user/submissions").status, 404);
    EXPECT_EQ(request("GET", "/atcoder/resources/").status, 404);
    EXPECT_EQ(request("GET", "/atcoder/resources/problems.json", "", true, "evil.example").status, 403);
    EXPECT_EQ(urls.size(), 7u);
    EXPECT_EQ(request("GET", "/", "", true, "evil.example").status, 403);
    EXPECT_EQ(request("GET", "/", "", true, "127.0.0.1:1").status, 200);

    // A problem's difficulty: asked of the local model through Ollama
    std::vector<std::string> asked;
    HttpReply tags{200, R"({"models":[{"name":"other:1b","digest":"aa"},{"name":"gemma4:12b","digest":"6114515d63c1ffff"}]})", ""};
    HttpReply generated{200, R"({"response":"{\"idea\":5,\"knowledge\":3,\"implementation\":2}"})", ""};
    api.ollama = [&](std::string_view method, const std::string& url, const std::string& body, const HttpHeaders&) {
        asked.push_back(std::string(method) + " " + url + " " + body);
        if (tags.status == 0) throw SyncError("recusado");
        return method == "GET" ? tags : generated;
    };
    const std::string texts = R"({"statement":"Sum 1999A","editorial":"Add."})";
    EXPECT_EQ(request("POST", "/difficulty", texts, false).status, 403);
    EXPECT_EQ(request("POST", "/difficulty", R"({"statement":" ","editorial":"x"})").body, R"({"error":"Indica o enunciado e o editorial."})");
    EXPECT_TRUE(asked.empty());
    EXPECT_EQ(request("POST", "/difficulty", texts).body, R"({"idea":5,"knowledge":3,"implementation":2,"rating":1428,"model_id":"6114515d63c1","same_model":true})");
    ASSERT_EQ(asked.size(), 2u);
    EXPECT_EQ(asked[0], "GET http://127.0.0.1:11434/api/tags ");
    EXPECT_TRUE(asked[1].starts_with("POST http://127.0.0.1:11434/api/generate {"));
    EXPECT_NE(asked[1].find(R"(\n\nPROBLEM\nSum PROBLEM\n\nOFFICIAL SOLUTION\nAdd.")"), std::string::npos);
    EXPECT_EQ(request("POST", "/difficulty", R"({"statement":")" + std::string(60000, 'a') + R"(","editorial":"x"})").status, 200);
    EXPECT_EQ(request("POST", "/difficulty", R"({"statement":")" + std::string(100000, 'a') + R"(","editorial":"x"})").status, 400);
    generated.body = R"({"response":"sorry"})";
    EXPECT_EQ(request("POST", "/difficulty", texts).body, R"({"error":"O modelo não deu três notas legíveis. Tenta outra vez."})");
    generated.status = 500;
    EXPECT_EQ(request("POST", "/difficulty", texts).body, R"({"error":"O Ollama respondeu 500."})");
    tags.body = R"({"models":[{"name":"gemma4:12b","digest":"0000000000000000"}]})";
    generated = {200, R"({"response":"{\"idea\":1,\"knowledge\":1,\"implementation\":1}"})", ""};
    EXPECT_EQ(Json::parse(request("POST", "/difficulty", texts).body)["same_model"], false);
    tags.body = R"({"models":[{"name":"other:1b","digest":"aa"}]})";
    EXPECT_EQ(request("POST", "/difficulty", texts).body, R"({"error":"O modelo gemma4:12b não está instalado no Ollama. Instala-o com: ollama pull gemma4:12b"})");
    tags.status = 0;
    EXPECT_EQ(request("POST", "/difficulty", texts).body, R"({"error":"Sem resposta do Ollama em http://127.0.0.1:11434. Instala-o (ollama.com) e deixa-o a correr."})");
    tags = {200, R"({"models":[{"name":"gemma4:12b","digest":"6114515d63c1"}]})", ""};

    EXPECT_EQ(request("GET", "/data").status, 204);
    EXPECT_EQ(request("PUT", "/data", "x", false).status, 403);
    EXPECT_EQ(request("PUT", "/other", "x").status, 403);
    EXPECT_EQ(request("PUT", "/data", data_text("p1", {{"k", "v"}})).status, 200);
    EXPECT_EQ(request("GET", "/data").body, data_text("p1", {{"k", "v"}}));

    EXPECT_EQ(request("POST", "/blocker/start", "{}", false).status, 403);
    EXPECT_EQ(request("POST", "/blocker/start", "").status, 400);
    EXPECT_EQ(request("POST", "/blocker/start", "[1]").body, R"({"error":"Esperado um objeto JSON."})");
    EXPECT_EQ(request("POST", "/blocker/start", std::string(40000, ' ')).status, 400);
    EXPECT_EQ(request("POST", "/blocker/start", R"({"mode":"x"})").body, R"({"error":"Modo inválido."})");
    EXPECT_EQ(request("POST", "/blocker/nothing", "{}").status, 404);
    EXPECT_EQ(request("POST", "/sync/nothing", "{}").status, 404);
    EXPECT_EQ(Json::parse(request("POST", "/blocker/preferences", R"({"mode":"contest","minutes":30})").body)["idle"]["minutes"], 30);
    EXPECT_EQ(Json::parse(request("POST", "/blocker/allowed", R"({"allowed":["example.org"]})").body)["allowed"], Json::array({"example.org"}));
    EXPECT_GT(Json::parse(request("POST", "/blocker/allowed", R"({"reset":true})").body)["allowed"].size(), 10u);

    Json status = Json::parse(request("POST", "/blocker/start", R"({"mode":"practice-no-ai","strictness":"web"})").body);
    EXPECT_EQ(status["current"]["minutes"], 120);
    EXPECT_EQ(request("POST", "/difficulty", texts).body, R"({"error":"Durante uma sessão sem IA o Ollama é terminado: avalia o problema fora da sessão."})");
    EXPECT_TRUE(blocked());
    request("POST", "/blocker/background", "{}");
    status = Json::parse(request("POST", "/blocker/foreground", R"({"pid":"x"})").body);
    EXPECT_EQ(status["current"]["lifecycle"][1]["event"], "resumed");
    EXPECT_EQ(Json::parse(request("GET", "/blocker/status").body)["current"]["id"], status["current"]["id"]);
    EXPECT_EQ(Json::parse(request("POST", "/blocker/stop", "{}").body)["current"], nullptr);

    // After the sync replaces the data file, a save from a page that has not read the new version is refused.
    status = Json::parse(request("POST", "/sync/connect", R"({"database_url":"http://localhost:9000","api_key":"k","email":"e@x.pt","password":"secret"})").body);
    EXPECT_EQ(status["sync"]["configured"], true);
    database.data = Json{{"rev", "n1"}, {"text", data_text("n1", {{"k", "new"}})}};
    ++database.version;
    EXPECT_EQ(request("POST", "/sync/now", "{}").status, 200);
    EXPECT_EQ(request("PUT", "/data", data_text("p2", {{"k", "stale"}})).status, 409);
    EXPECT_EQ(request("GET", "/data").body, data_text("n1", {{"k", "new"}}));
    EXPECT_EQ(request("PUT", "/data", data_text("p3", {{"k", "newer"}})).status, 200);
    EXPECT_EQ(Json::parse(request("POST", "/sync/disconnect", "{}").body)["sync"]["configured"], false);
    EXPECT_EQ(request("POST", "/sync/connect", R"({"database_url":"ftp://x"})").status, 400);
}

TEST_F(MonitorTest, HttpApiOverARealSocket) {
    write(env.root / "cp-tools.html", "<body></body>");
    write(env.root / "cp-coach-panel.html", "");
    DataFile data(env.data_file());
    Blocker blocker(env);
    HttpApi api(env.root, data, blocker, nullptr);
    const int port = api.bind(0);
    std::jthread server([&] { api.serve(); });
    httplib::Client client("127.0.0.1", port);

    auto reply = client.Get("/data");
    ASSERT_TRUE(reply);
    EXPECT_EQ(reply->status, 204);
    EXPECT_EQ(reply->get_header_value("X-CP-Tools"), "1");
    EXPECT_EQ(reply->get_header_value("Cache-Control"), "no-store");
    const std::string big(3'000'000, 'x');  // the data file grows well past any small buffer
    reply = client.Put("/data", {{"X-CP-Tools", "1"}}, big, "application/json");
    ASSERT_TRUE(reply);
    EXPECT_EQ(reply->status, 200);
    reply = client.Get("/data");
    EXPECT_EQ(reply->body, big);
    EXPECT_EQ(reply->get_header_value("Content-Type"), "application/json");
    reply = client.Post("/blocker/foreground", {{"X-CP-Tools", "1"}}, R"({"pid":1})", "application/json");
    EXPECT_EQ(reply->status, 200);
    EXPECT_TRUE(Json::parse(reply->body).contains("network"));
    reply = client.Post("/sync/now", {{"X-CP-Tools", "1"}}, "{}", "application/json");
    EXPECT_EQ(reply->body, R"({"error":"Sincronização indisponível."})");
    reply = client.Get("/data", {{"Host", "attacker.example"}});
    EXPECT_EQ(reply->status, 403);
    reply = client.Post("/blocker/start", {{"X-CP-Tools", "1"}}, std::string(40000, ' '), "application/json");
    EXPECT_EQ(reply->status, 400);
    EXPECT_EQ(reply->body, R"({"error":"Pedido inválido."})");
    ::umask(027);
    fs::remove(data.path());
    client.Put("/data", {{"X-CP-Tools", "1"}}, "{}", "application/json");
    EXPECT_EQ(fs::status(data.path()).permissions(), fs::perms::owner_read | fs::perms::owner_write | fs::perms::group_read);
    ::umask(022);
    EXPECT_THROW(HttpApi(env.root, data, blocker, nullptr).bind(port), std::runtime_error);
    api.stop();
}

}  // namespace
