// Runs the root helper's verbs against a scratch directory that stands in
// for the system, with a fake nft and a fake resolver.
#include "core/error.hpp"
#include "core/json.hpp"
#include "helper/files.hpp"
#include "helper/helper.hpp"
#include "helper/hosts.hpp"
#include "helper/policies.hpp"
#include "sys/fd.hpp"
#include "sys/process.hpp"

#include <gtest/gtest.h>

#include <sys/file.h>
#include <sys/stat.h>
#include <fcntl.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

using namespace cpcoach;
using namespace cpcoach::helper;
namespace fs = std::filesystem;

namespace {

const std::string kSession(32, 'a');
const std::string kHosts = "127.0.0.1 localhost\n# mine\n0.0.0.0 example.org\n";

class HelperTest : public ::testing::Test {
protected:
    void SetUp() override {
        std::string name = (fs::temp_directory_path() / "cp-coach-helper-XXXXXX").string();
        ASSERT_NE(::mkdtemp(name.data()), nullptr);
        root = name;
        ::chmod(root.c_str(), 0755);
        for (const char* folder : {"etc", "run", "var/lib/cp-coach", "usr/lib/firefox"}) fs::create_directories(root / folder);
        write(root / "etc/hosts", kHosts);
        ::setenv("FAKE_NFT_STATE", (root / "nft-state").c_str(), 1);
        system.prefix = root;
        system.owner = ::getuid();
        system.group = ::getgid();
        system.nft = fs::path(CPCOACH_TEST_DIR) / "fake-nft";
        system.now = [this] { return now; };
        system.resolve = [this](const std::string& host) {
            ++lookups;
            if (host == "noai.duckduckgo.com") return std::vector<std::string>{"52.1.2.3", "10.0.0.9", "2a00::1"};
            if (host == "nowhere.example") return std::vector<std::string>{};
            return std::vector<std::string>{"93.184.216.34", "2606:2800::1"};
        };
    }
    void TearDown() override { fs::remove_all(root); }

    static void write(const fs::path& path, const std::string& text) { std::ofstream(path, std::ios::binary) << text; }
    static std::string read(const fs::path& path) { return read_file(path).value_or("<missing>"); }

    // Runs one verb with `request` on its standard input and returns the JSON answer.
    Json call(const std::string& verb, const std::string& request = "", const std::string& caller = "1000") {
        int ends[2];
        EXPECT_EQ(::pipe(ends), 0);
        Fd in(ends[0]), feed(ends[1]);
        EXPECT_EQ(::write(feed.get(), request.data(), request.size()), static_cast<ssize_t>(request.size()));
        feed.reset();
        std::ostringstream out;
        run(system, {verb, caller, in.get()}, out);
        return out.str().empty() ? Json() : Json::parse(out.str());
    }
    std::string restriction(double start = 900, double deadline = 5000, const std::string& id = kSession) const {
        return dumps(Json{{"id", id}, {"start", start}, {"deadline", deadline}, {"mode", "contest"}});
    }
    std::string apply_request() const { return "{\"restriction\":" + restriction() + "}"; }
    std::string strict_request(const Json& allowed = {"example.org", "*.codeforces.com", "nowhere.example"}) const {
        return dumps(Json{{"allowed", allowed}, {"restriction", Json::parse(restriction())}});
    }
    Json journal() { return call("journal")["events"]; }

    fs::path root;
    System system;
    double now = 1000;
    int lookups = 0;
};

}  // namespace

TEST_F(HelperTest, ApplyBlocksAndRemovePutsEverythingBack) {
    EXPECT_EQ(call("status")["active"], false);
    EXPECT_EQ(call("apply", apply_request())["active"], true);

    const std::string hosts = read(root / "etc/hosts");
    EXPECT_TRUE(hosts.starts_with(kHosts + hosts_block()));
    EXPECT_NE(hosts.find("52.1.2.3 noai.duckduckgo.com\n"), std::string::npos);
    EXPECT_NE(hosts.find("2a00::1 noai.duckduckgo.com\n"), std::string::npos);
    EXPECT_EQ(hosts.find("10.0.0.9"), std::string::npos);  // private address, not pinned
    EXPECT_TRUE(fs::exists(root / "etc/opt/chrome/policies/managed/cp-coach.json"));
    EXPECT_TRUE(fs::exists(root / "usr/lib/firefox/distribution/policies.json"));
    EXPECT_FALSE(fs::exists(root / "opt/firefox"));  // browser not installed: nothing created
    EXPECT_EQ(call("status"), Json::parse(R"({"active":true,"hosts":true,"policies":true})"));
    EXPECT_EQ(call("journal")["active"]["id"], kSession);
    EXPECT_EQ(call("journal", "", "2000")["active"], nullptr);

    EXPECT_EQ(call("apply", apply_request())["active"], true);  // applying twice does not stack blocks
    EXPECT_EQ(read(root / "etc/hosts"), hosts);

    EXPECT_EQ(call("finish", "{\"id\":\"" + kSession + "\"}")["active"], false);
    EXPECT_EQ(read(root / "etc/hosts"), kHosts);
    EXPECT_FALSE(fs::exists(root / "etc/opt/chrome/policies/managed/cp-coach.json"));
    EXPECT_FALSE(fs::exists(system.policy_state()));
    EXPECT_FALSE(fs::exists(system.restriction_state()));
    EXPECT_TRUE(journal().empty());  // a normal end is not an incident
}

TEST_F(HelperTest, ExistingPolicyFileIsExtendedThenRestoredExactly) {
    const fs::path firefox = root / "etc/firefox/policies/policies.json";
    fs::create_directories(firefox.parent_path());
    const std::string original = "{ \"policies\": {\"DisableTelemetry\": true} }\n";
    write(firefox, original);
    ::chmod(firefox.c_str(), 0600);

    call("apply", apply_request());
    const Json policy = Json::parse(read(firefox));
    EXPECT_EQ(policy["policies"]["DisableTelemetry"], true);
    EXPECT_EQ(policy["policies"]["DNSOverHTTPS"]["Locked"], true);
    struct stat info {};
    ::stat(system.policy_state().c_str(), &info);
    EXPECT_EQ(info.st_mode & 0777, 0600u);

    call("remove");
    EXPECT_EQ(read(firefox), original);
    ::stat(firefox.c_str(), &info);
    EXPECT_EQ(info.st_mode & 0777, 0600u);
}

TEST_F(HelperTest, InvalidExistingPolicyStopsBeforeAnythingIsOverwritten) {
    const fs::path chrome = root / "etc/chromium/policies/managed/cp-coach.json";
    fs::create_directories(chrome.parent_path());
    write(chrome, "{not json");
    EXPECT_THROW(call("apply", apply_request()), std::exception);
    EXPECT_EQ(read(chrome), "{not json");
    EXPECT_EQ(read(root / "etc/hosts"), kHosts);
    call("remove");  // what was already written can be undone
    EXPECT_FALSE(fs::exists(root / "etc/opt/chrome/policies/managed/cp-coach.json"));
}

TEST_F(HelperTest, PolicyFileInUtf16IsAcceptedAndRestored) {
    const fs::path chrome = root / "etc/chromium/policies/managed/cp-coach.json";
    fs::create_directories(chrome.parent_path());
    for (const bool mark : {true, false}) {
        std::string original = mark ? "\xff\xfe" : "";
        for (const char c : std::string_view(R"({"HomepageLocation": "https://example.org/"})")) original += {c, '\0'};
        write(chrome, original);
        call("apply", apply_request());
        EXPECT_EQ(Json::parse(read(chrome))["HomepageLocation"], "https://example.org/");
        call("remove");
        EXPECT_EQ(read(chrome), original);
    }
    EXPECT_EQ(json_utf8(std::string_view("\0\0\0[\0\0\0]", 8)), "[]");
    EXPECT_EQ(json_utf8(std::string_view("\"\0\x3d\xd8\x00\xde\"\0", 8)), "\"\xf0\x9f\x98\x80\"");
    EXPECT_EQ(json_utf8(std::string_view("\"\0\x3d\xd8\"\0", 6)), std::nullopt);
    EXPECT_EQ(json_utf8("\xef\xbb\xbf{}"), "{}");
    EXPECT_EQ(json_utf8("7"), "7");
}

TEST_F(HelperTest, UnusableHostsFileStopsBeforeAnythingChanges) {
    fs::rename(root / "etc/hosts", root / "etc/hosts.real");
    fs::create_symlink(root / "etc/hosts.real", root / "etc/hosts");
    EXPECT_THROW(call("apply", apply_request()), UserError);
    EXPECT_THROW(call("apply-strict", strict_request()), UserError);
    EXPECT_FALSE(fs::exists(root / "etc/opt/chrome/policies/managed/cp-coach.json"));
    EXPECT_FALSE(fs::exists(root / "nft-state"));
    EXPECT_EQ(read(root / "etc/hosts.real"), kHosts);
}

TEST_F(HelperTest, UnusableHostsFileStillLetsASessionEndLiftTheRest) {
    const fs::path chrome = root / "etc/opt/chrome/policies/managed/cp-coach.json";
    const auto unusable = [&] {
        fs::rename(root / "etc/hosts", root / "etc/hosts.real");
        fs::create_symlink(root / "etc/hosts.real", root / "etc/hosts");
    };
    const auto usable = [&] {
        fs::remove(root / "etc/hosts");
        fs::rename(root / "etc/hosts.real", root / "etc/hosts");
    };

    call("apply-strict", strict_request());
    unusable();
    EXPECT_THROW(call("finish", "{\"id\":\"" + kSession + "\"}"), UserError);
    EXPECT_FALSE(fs::exists(root / "nft-state"));
    EXPECT_FALSE(fs::exists(system.strict_state()));
    EXPECT_FALSE(fs::exists(chrome));
    EXPECT_FALSE(fs::exists(system.policy_state()));
    EXPECT_TRUE(fs::is_symlink(root / "etc/hosts"));  // not followed, not replaced
    usable();

    call("apply", apply_request());
    const std::string blocked = read(root / "etc/hosts");
    unusable();
    EXPECT_THROW(call("remove"), UserError);
    EXPECT_FALSE(fs::exists(chrome));
    EXPECT_EQ(read(root / "etc/hosts.real"), blocked);
    usable();
    EXPECT_EQ(call("remove")["active"], false);  // once the file is back, the block comes out too
    EXPECT_EQ(read(root / "etc/hosts"), kHosts);

    call("apply-strict", strict_request());
    fs::remove(root / "etc/hosts");  // a missing file is handled like an unsafe one
    EXPECT_THROW(call("finish", "{\"id\":\"" + kSession + "\"}"), UserError);
    EXPECT_FALSE(fs::exists(root / "nft-state"));
    EXPECT_FALSE(fs::exists(chrome));
    EXPECT_FALSE(fs::exists(root / "etc/hosts"));
}

TEST_F(HelperTest, JournalRecordsEarlyRemovalsOnly) {
    call("apply", apply_request());
    call("remove");
    Json events = journal();
    ASSERT_EQ(events.size(), 1u);
    EXPECT_EQ(events[0]["how"], "helper remove");
    EXPECT_EQ(events[0]["session"], kSession);
    EXPECT_EQ(events[0]["mode"], "contest");
    EXPECT_EQ(events[0]["strict"], false);
    EXPECT_EQ(events[0]["time"], 1000.0);
    EXPECT_TRUE(call("journal", "", "2000")["events"].empty());

    call("apply", apply_request());
    now = 5001;  // past the deadline
    call("remove");
    EXPECT_EQ(journal().size(), 1u);

    now = 1000;
    call("apply", apply_request());
    call("interrupt", "{\"id\":\"" + kSession + "\"}");
    EXPECT_EQ(journal()[1]["how"], "monitor gap or missing block");

    call("apply", apply_request());
    call("apply", "{\"restriction\":" + restriction(900, 5000, std::string(32, 'b')) + "}");
    EXPECT_EQ(journal()[2]["how"], "restriction replaced");
    call("remove");
    call("remove");  // nothing recorded any more: no new entry
    EXPECT_EQ(journal().size(), 4u);
}

TEST_F(HelperTest, FinishMustNameTheRecordedSessionAndCaller) {
    call("apply", apply_request());
    const std::string blocked = read(root / "etc/hosts");
    EXPECT_THROW(call("finish", "{\"id\":\"" + std::string(32, 'c') + "\"}"), UserError);
    EXPECT_THROW(call("finish", "{\"id\":\"" + kSession + "\"}", "2000"), UserError);
    EXPECT_THROW(call("finish", "{\"id\":\"short\"}"), UserError);
    EXPECT_THROW(call("finish", ""), UserError);
    EXPECT_THROW(call("interrupt", "[]"), UserError);
    EXPECT_EQ(read(root / "etc/hosts"), blocked);
    EXPECT_TRUE(fs::exists(system.restriction_state()));
}

TEST_F(HelperTest, RestrictionRequestsAreValidated) {
    const auto rejected = [&](const std::string& value) {
        EXPECT_THROW(call("apply", "{\"restriction\":" + value + "}"), UserError) << value;
    };
    rejected(restriction(900, 900));               // ends when it starts
    rejected(restriction(2000, 5000));             // starts in the future
    rejected(restriction(0, 900));                 // already over
    rejected(restriction(900, 1000 + 8 * 86400));  // longer than a week
    rejected(restriction(900, 5000, "XYZ"));
    rejected(R"({"id":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","start":true,"deadline":5000})");
    rejected(R"({"id":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","start":900,"deadline":"5000"})");
    rejected(R"({"id":"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa","start":900,"deadline":5000,"mode":"practice-ai"})");
    rejected("[1]");
    EXPECT_EQ(read(root / "etc/hosts"), kHosts);
    EXPECT_FALSE(fs::exists(system.restriction_state()));

    call("apply");  // no request at all: an anonymous 24-hour restriction
    const Json active = call("journal")["active"];
    EXPECT_EQ(active["deadline"], 1000.0 + 86400);
    EXPECT_EQ(active["mode"], "practice-no-ai");
}

TEST_F(HelperTest, StrictSessionLoadsFirewallForAllowedHosts) {
    const Json status = call("apply-strict", strict_request());
    EXPECT_EQ(status["active"], true);
    EXPECT_EQ(status["uid"], 1000);
    EXPECT_EQ(status["allowed"], Json::parse(R"(["*.codeforces.com","example.org","nowhere.example"])"));
    EXPECT_EQ(status["reason"], "Sem DNS para: nowhere.example");
    const std::string rules = read(root / "nft-state");
    EXPECT_NE(rules.find("meta skuid != 1000 return"), std::string::npos);
    EXPECT_NE(rules.find("elements = { 93.184.216.34 };"), std::string::npos);
    EXPECT_NE(rules.find("elements = { 2606:2800::1 };"), std::string::npos);
    EXPECT_TRUE(rules.starts_with("delete table inet cp_coach\n"));  // the empty table was replaced
    EXPECT_EQ(read(root / "etc/hosts").find("noai.duckduckgo.com"), std::string::npos);
    const Json chrome = Json::parse(read(root / "etc/opt/chrome/policies/managed/cp-coach.json"));
    EXPECT_EQ(chrome["URLBlocklist"], Json::parse(R"(["*"])"));
    EXPECT_EQ(chrome["URLAllowlist"][0], "codeforces.com");

    EXPECT_EQ(call("strict-status")["active"], true);
    EXPECT_EQ(call("strict-status", "", "2000")["active"], false);  // another user's firewall
    EXPECT_EQ(call("status")["policies"], false);                 // not the ordinary policy

    lookups = 0;
    EXPECT_EQ(call("refresh")["active"], true);
    EXPECT_EQ(lookups, 3);
    EXPECT_THROW(call("refresh", "", "2000"), UserError);

    write(root / "nft-state", rules + "# edited\n");
    const Json tampered = call("strict-status");
    EXPECT_EQ(tampered["nft"], false);
    EXPECT_EQ(tampered["active"], false);
    EXPECT_TRUE(tampered["reason"].get<std::string>().starts_with("Firewall nftables ausente ou alterada."));

    call("finish", "{\"id\":\"" + kSession + "\"}");
    EXPECT_FALSE(fs::exists(root / "nft-state"));
    EXPECT_FALSE(fs::exists(system.strict_state()));
    EXPECT_EQ(read(root / "etc/hosts"), kHosts);
    EXPECT_EQ(call("strict-status")["active"], false);
}

TEST_F(HelperTest, StrictRequestWithBadHostsChangesNothing) {
    EXPECT_THROW(call("apply-strict", strict_request({"1.2.3.4"})), UserError);
    EXPECT_THROW(call("apply-strict", strict_request(Json::array())), UserError);
    EXPECT_THROW(call("apply-strict", ""), UserError);
    EXPECT_THROW(call("apply-strict", "{bad"), UserError);
    EXPECT_THROW(call("apply-strict", std::string(40000, ' ')), UserError);
    EXPECT_EQ(read(root / "etc/hosts"), kHosts);
    EXPECT_FALSE(fs::exists(root / "nft-state"));
    EXPECT_FALSE(fs::exists(system.restriction_state()));
}

TEST_F(HelperTest, CallerMustBeAnOrdinaryUser) {
    for (const char* caller : {"", "0", "root", "-5", "1000x", " 1000", "4294967295", "99999999999999999999"})
        EXPECT_THROW(call("apply", apply_request(), caller), UserError) << caller;
    EXPECT_THROW(call("explode"), UserError);
    EXPECT_EQ(read(root / "etc/hosts"), kHosts);
}

TEST_F(HelperTest, RefusesFoldersAndFilesOthersCanWrite) {
    fs::create_directories(root / "etc/chromium");
    ::chmod((root / "etc/chromium").c_str(), 0777);
    EXPECT_THROW(call("apply", apply_request()), UserError);
    ::chmod((root / "etc/chromium").c_str(), 0755);
    call("remove");

    // A policy file replaced by a symlink must not be followed.
    fs::create_directories(root / "etc/brave/policies/managed");
    write(root / "victim", "keep");
    fs::create_symlink(root / "victim", root / "etc/brave/policies/managed/cp-coach.json");
    EXPECT_THROW(call("apply", apply_request()), UserError);
    EXPECT_EQ(read(root / "victim"), "keep");
    fs::remove(root / "etc/brave/policies/managed/cp-coach.json");
    call("remove");

    write(system.restriction_state(), "{}");
    ::chmod(system.restriction_state().c_str(), 0666);
    EXPECT_THROW(call("journal"), UserError);
}

TEST_F(HelperTest, SavedPolicyStateMayOnlyNameKnownPaths) {
    write(root / "victim", "keep");
    write(system.policy_state(), dumps(Json{{(root / "victim").string(), nullptr}}));
    EXPECT_THROW(call("remove"), UserError);
    EXPECT_EQ(read(root / "victim"), "keep");
}

TEST_F(HelperTest, OnlyOneChangeAtATime) {
    const Fd other(::open(system.lock().c_str(), O_RDWR | O_CREAT, 0600));
    ASSERT_EQ(::flock(other.get(), LOCK_EX | LOCK_NB), 0);
    EXPECT_THROW(call("apply", apply_request()), UserError);
    EXPECT_EQ(call("status")["active"], false);  // reading is not blocked
}

TEST_F(HelperTest, HostsFileKeepsItsModeAndForeignLines) {
    ::chmod((root / "etc/hosts").c_str(), 0640);
    write(root / "etc/hosts", kHosts + "# BEGIN cp-coach\n0.0.0.0 chatgpt.com\n1.1.1.1 keep.example\n# END cp-coach\ntail");
    call("apply", apply_request());
    call("remove");
    EXPECT_EQ(read(root / "etc/hosts"), kHosts + "1.1.1.1 keep.example\ntail\n");
    struct stat info {};
    ::stat((root / "etc/hosts").c_str(), &info);
    EXPECT_EQ(info.st_mode & 0777, 0640u);
}

TEST(Process, RunsAndReportsOutputAndFailure) {
    const auto echoed = run_process({"/bin/cat"}, std::string(200000, 'x'));
    EXPECT_EQ(echoed.exit_code, 0);
    EXPECT_EQ(echoed.out.size(), 200000u);
    const auto failed = run_process({"/bin/sh", "-c", "echo oops >&2; exit 3"});
    EXPECT_EQ(failed.exit_code, 3);
    EXPECT_EQ(failed.err, "oops\n");
    EXPECT_THROW(run_process({"/bin/sleep", "5"}, {}, std::chrono::milliseconds(100)), std::runtime_error);
    EXPECT_THROW(run_process({"/nonexistent/program"}), std::runtime_error);
}

TEST(Addresses, PublicOrNot) {
    for (const char* address : {"52.1.2.3", "8.8.8.8", "2a00::1", "2606:4700::1"}) EXPECT_TRUE(is_public_address(address)) << address;
    for (const char* address : {"10.0.0.1", "127.0.0.1", "192.168.1.1", "169.254.0.1", "100.64.0.1", "0.0.0.0", "224.0.0.1",
                                "::1", "fe80::1", "fc00::1", "2001:db8::1", "::", "nonsense"})
        EXPECT_FALSE(is_public_address(address)) << address;
}
