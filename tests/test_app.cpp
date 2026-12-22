#include "app/browser.hpp"
#include "app/instance.hpp"
#include "app/monitor_client.hpp"
#include "helper/files.hpp"

#include <gtest/gtest.h>
#include <httplib.h>

#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <thread>

using namespace cpcoach;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace {

class AppTest : public ::testing::Test {
protected:
    void SetUp() override {
        char pattern[] = "/tmp/cpcoach-app-XXXXXX";
        root = ::mkdtemp(pattern);
        for (const char* name : {"DESKTOP_STARTUP_ID", "XDG_ACTIVATION_TOKEN"}) ::unsetenv(name);
    }
    void TearDown() override { fs::remove_all(root); }

    // What a raw client gets back for `message` from the window's socket.
    std::string exchange(const std::string& message) const {
        const Fd client(::socket(AF_UNIX, SOCK_STREAM, 0));
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        std::strcpy(address.sun_path, (root / "cp-coach-window.sock").c_str());
        if (::connect(client.get(), reinterpret_cast<const sockaddr*>(&address), sizeof address) != 0) return "no connection";
        ::send(client.get(), message.data(), message.size(), MSG_NOSIGNAL);
        ::shutdown(client.get(), SHUT_WR);
        char reply[16];
        const ssize_t count = ::recv(client.get(), reply, sizeof reply, 0);
        return count > 0 ? std::string(reply, static_cast<std::size_t>(count)) : "";
    }

    fs::path root;
};

TEST_F(AppTest, RuntimeDirectoryMustBePrivate) {
    ::setenv("XDG_RUNTIME_DIR", root.c_str(), 1);
    EXPECT_EQ(runtime_directory(root), root);
    fs::permissions(root, fs::perms::owner_all | fs::perms::group_read);
    EXPECT_THROW(runtime_directory(root), std::runtime_error);
    fs::permissions(root, fs::perms::owner_all);
    fs::create_symlink(root, root / "link");
    ::setenv("XDG_RUNTIME_DIR", (root / "link").c_str(), 1);
    EXPECT_THROW(runtime_directory(root), std::runtime_error);
    ::setenv("XDG_RUNTIME_DIR", "relative", 1);
    EXPECT_THROW(runtime_directory(root), std::runtime_error);
    ::setenv("XDG_RUNTIME_DIR", (root / "missing").c_str(), 1);
    EXPECT_THROW(runtime_directory(root), std::runtime_error);
    ::unsetenv("XDG_RUNTIME_DIR");
}

TEST_F(AppTest, SecondLaunchActivatesTheFirst) {
    WindowInstance first(root);
    EXPECT_FALSE(first.notify());
    ASSERT_TRUE(first.acquire());
    struct stat info {};
    ASSERT_EQ(::stat((root / "cp-coach-window.sock").c_str(), &info), 0);
    EXPECT_EQ(info.st_mode & 0777u, 0600u);

    // A launch that arrives before the window is ready is delivered once it is.
    ::setenv("XDG_ACTIVATION_TOKEN", "early", 1);
    {
        WindowInstance second(root);
        EXPECT_FALSE(second.acquire());
    }
    std::mutex mutex;
    std::vector<Activation> seen;
    first.on_activate([&](const Activation& activation) {
        const std::lock_guard lock(mutex);
        seen.push_back(activation);
    });
    ::setenv("XDG_ACTIVATION_TOKEN", std::string(5000, 't').c_str(), 1);
    ::setenv("DESKTOP_STARTUP_ID", "startup-1", 1);
    EXPECT_TRUE(WindowInstance(root).notify());
    const std::lock_guard lock(mutex);
    ASSERT_EQ(seen.size(), 2u);
    EXPECT_EQ(seen[0].at("XDG_ACTIVATION_TOKEN"), "early");
    EXPECT_EQ(seen[1].at("DESKTOP_STARTUP_ID"), "startup-1");
    EXPECT_EQ(seen[1].at("XDG_ACTIVATION_TOKEN").size(), 1024u);  // cut by the sender
}

TEST_F(AppTest, MalformedActivationsAreIgnored) {
    WindowInstance window(root);
    ASSERT_TRUE(window.acquire());
    std::atomic<int> activations = 0;
    window.on_activate([&](const Activation&) { ++activations; });
    EXPECT_EQ(exchange("{}\n"), "ok\n");
    EXPECT_EQ(exchange("not json\n"), "");
    EXPECT_EQ(exchange("[1]\n"), "");
    EXPECT_EQ(exchange("{\"XDG_ACTIVATION_TOKEN\":5}\n"), "");
    EXPECT_EQ(exchange("{\"XDG_ACTIVATION_TOKEN\":\"" + std::string(1025, 'x') + "\"}\n"), "");
    EXPECT_EQ(exchange(std::string(6000, ' ') + "{}\n"), "");
    EXPECT_EQ(exchange(""), "");
    EXPECT_EQ(activations, 1);
    EXPECT_EQ(exchange("{\"DESKTOP_STARTUP_ID\":\"a\"}\n"), "ok\n");  // still serving
}

TEST_F(AppTest, LockIsFreedWhenTheWindowGoes) {
    {
        WindowInstance window(root);
        ASSERT_TRUE(window.acquire());
    }
    EXPECT_FALSE(fs::exists(root / "cp-coach-window.sock"));
    // A socket left by a killed window does not stop the next one.
    std::ofstream(root / "cp-coach-window.sock") << "stale";
    WindowInstance next(root);
    EXPECT_TRUE(next.acquire());
    fs::remove(root / "cp-coach-window.lock");
    fs::create_symlink(root / "elsewhere", root / "cp-coach-window.lock");
    EXPECT_THROW(WindowInstance{root}, std::system_error);
}

TEST_F(AppTest, MonitorAddressIsValidated) {
    EXPECT_NO_THROW(MonitorClient("http://localhost:8765/"));
    for (const char* bad : {"", "localhost:1/", "https://localhost:1/", "http://localhost/", "http://localhost:x/", "http://localhost:0/",
                            "http://localhost:99999999999/", "http://localhost:80", "http://example.com:80/", "http://127.0.0.1:80/"})
        EXPECT_THROW(MonitorClient{bad}, std::runtime_error) << bad;
    const MonitorPaths paths = monitor_paths(root, root);
    EXPECT_FALSE(running_monitor(paths));
    for (const char* text : {"garbage", "[]", "{\"url\":5}", "{\"url\":\"ftp://x\"}", "{\"url\":\"http://localhost:1/\"}"}) {
        std::ofstream(paths.address) << text;
        EXPECT_FALSE(running_monitor(paths)) << text;
    }
}

TEST_F(AppTest, MonitorPortMustBeListenedOnByThisUser) {
    httplib::Server server;
    const int port = server.bind_to_any_port("127.0.0.1");
    ASSERT_GT(port, 0);
    EXPECT_EQ(loopback_listener_owner(port), ::getuid());
    const MonitorPaths paths = monitor_paths(root, root);
    std::ofstream(paths.address) << "{\"url\":\"http://localhost:1/\"}";
    EXPECT_FALSE(loopback_listener_owner(1));
    EXPECT_FALSE(running_monitor(paths));
}

TEST_F(AppTest, StartsADetachedMonitorAndReusesIt) {
    fs::create_directories(root / "app");
    for (const char* page : {"cp-tools.html", "cp-coach-panel.html"}) std::ofstream(root / "app" / page) << "<html></html>";
    const fs::path app = fs::canonical(root / "app");
    const MonitorPaths paths = monitor_paths(root, app);
    ::setenv("HOME", root.c_str(), 1);
    EXPECT_THROW(ensure_monitor(paths, {"/nonexistent/cp-coach-monitor", app, 0}), std::runtime_error);

    const MonitorClient first = ensure_monitor(paths, {CPCOACH_MONITOR_BIN, app, 0});
    EXPECT_TRUE(first.status(2s).contains("current"));
    EXPECT_EQ(fs::status(paths.log).permissions(), fs::perms::owner_read | fs::perms::owner_write);
    const MonitorClient second = ensure_monitor(paths, {"/nonexistent/cp-coach-monitor", app, 0});
    EXPECT_EQ(second.url(), first.url());
    EXPECT_NO_THROW(first.background(2s));
}

TEST(Browser, DownloadName) {
    EXPECT_EQ(download_name("cp-tools-backup.json"), "cp-tools-backup.json");
    EXPECT_EQ(download_name("../../etc/passwd"), "passwd");
    EXPECT_EQ(download_name("C:\\Users\\x\\notes.txt"), "notes.txt");
    EXPECT_EQ(download_name("  a\nb\x01.txt "), "ab.txt");
    EXPECT_EQ(download_name(""), "download");
    EXPECT_EQ(download_name("dir/"), "download");
    EXPECT_EQ(download_name(".."), "download");
    EXPECT_EQ(download_name("sessão.json"), "sessão.json");
}

TEST_F(AppTest, LauncherIconFollowsTheTheme) {
    const fs::path app = root / "app", icons = root / "icons";
    const fs::path svg = icons / "scalable/apps/cp-coach.svg", png = icons / "256x256/apps/cp-coach.png";
    fs::create_directories(app);
    const auto write = [](const fs::path& path, const std::string& contents) {
        fs::create_directories(path.parent_path());
        std::ofstream(path, std::ios::binary) << contents;
    };
    const auto read = [](const fs::path& path) {
        std::ifstream in(path, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    };
    write(app / "cp-coach.svg", "dark svg");
    write(app / "cp-coach.png", "dark png");
    write(app / "cp-coach-light.svg", "light svg");
    write(app / "cp-coach-light.png", "light png");

    EXPECT_FALSE(sync_launcher_icon(app, icons, true));  // not installed: nothing is created
    EXPECT_FALSE(fs::exists(icons));

    write(svg, "dark svg");
    write(png, "dark png");
    EXPECT_FALSE(sync_launcher_icon(app, icons, false));  // already the dark ones
    EXPECT_TRUE(sync_launcher_icon(app, icons, true));
    EXPECT_EQ(read(svg), "light svg");
    EXPECT_EQ(read(png), "light png");
    EXPECT_FALSE(sync_launcher_icon(app, icons, true));
    EXPECT_TRUE(sync_launcher_icon(app, icons, false));
    EXPECT_EQ(read(svg), "dark svg");
    EXPECT_EQ(read(png), "dark png");
    EXPECT_FALSE(fs::exists(svg.string() + ".new"));

    // An app folder without the light icons (an older checkout) leaves the installed ones alone.
    fs::remove(app / "cp-coach-light.svg");
    fs::remove(app / "cp-coach-light.png");
    EXPECT_FALSE(sync_launcher_icon(app, icons, true));
    EXPECT_EQ(read(svg), "dark svg");

    // A link someone put in place of the icon is not written through.
    write(app / "cp-coach-light.svg", "light svg");
    write(root / "elsewhere.svg", "theirs");
    fs::remove(svg);
    fs::create_symlink(root / "elsewhere.svg", svg);
    EXPECT_FALSE(sync_launcher_icon(app, icons, true));
    EXPECT_EQ(read(root / "elsewhere.svg"), "theirs");
}

TEST(Browser, FindProgram) {
    EXPECT_EQ(find_program("sh"), "/usr/bin/sh");
    EXPECT_EQ(find_program("cp-coach-no-such-program"), "");
}

}  // namespace
