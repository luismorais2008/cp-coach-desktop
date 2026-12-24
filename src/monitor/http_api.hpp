#pragma once

#include "monitor/blocker.hpp"
#include "monitor/data_file.hpp"
#include "monitor/sync.hpp"

#include <chrono>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>

namespace cpcoach {

// The local HTTP server the page talks to: the page itself, its data file,
// the /blocker/* and /sync/* requests,
// and AtCoder's upcoming contests (which the page cannot read by itself). Only requests addressed to
// localhost or 127.0.0.1 are answered, and every change needs "X-CP-Tools: 1".
class HttpApi {
public:
    // `sync` may be null. The page files are read from `root` on every request.
    HttpApi(std::filesystem::path root, DataFile& data, Blocker& blocker, Sync* sync);
    ~HttpApi();
    HttpApi(const HttpApi&) = delete;
    HttpApi& operator=(const HttpApi&) = delete;

    // Binds 127.0.0.1:`port` (0: any free port) and returns the port in use.
    // Throws std::runtime_error when the port is taken.
    int bind(int port);
    void serve();  // returns after stop()
    void stop();

    // One request, without a socket. Public for the tests.
    struct Request {
        std::string method, path, query, host, body;
        bool marked = false;  // carries "X-CP-Tools: 1"
    };
    struct Response {
        int status = 200;
        std::string body;
        std::string content_type = "application/json";
    };
    Response handle(const Request& request);

    // What fetches AtCoder's contest page for /atcoder/schedule and AtCoder Problems' lists. Public for the tests.
    HttpTransport transport = http_request;
    // What reaches Ollama for /difficulty: a local model may take minutes to answer. Public for the tests.
    HttpTransport ollama = [](std::string_view method, const std::string& url, const std::string& body, const HttpHeaders& headers) {
        return http_request_within(600, method, url, body, headers);
    };
    std::string ollama_url = "http://127.0.0.1:11434";

private:
    Response get(const Request& request);
    Response put(const Request& request);
    Response post(const Request& request);
    Json difficulty(const Json& body);
    std::string page() const;

    struct Server;
    std::filesystem::path root_;
    DataFile& data_;
    Blocker& blocker_;
    Sync* sync_;
    std::set<std::optional<std::string>> served_;  // revisions of the data file the page has read; guarded by data_.mutex()
    std::mutex schedule_mutex_;
    std::string schedule_;  // the last answer of /atcoder/schedule
    std::chrono::steady_clock::time_point schedule_at_{};
    std::mutex resources_mutex_;
    std::map<std::string, std::pair<std::string, std::chrono::steady_clock::time_point>> resources_;  // the last answers of /atcoder/resources/
    std::mutex difficulty_mutex_;  // one problem at a time
    std::unique_ptr<Server> server_;
};

}  // namespace cpcoach
