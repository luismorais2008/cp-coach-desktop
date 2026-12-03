#pragma once

#include "core/json.hpp"

#include <functional>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace cpcoach {

// A failure of the sync that is reported to the user as it is.
class SyncError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

struct HttpReply {
    int status = 0;
    std::string body;
    std::string etag;
};

using HttpHeaders = std::map<std::string, std::string>;

// Performs one HTTP request. Throws SyncError when there is no answer at all.
using HttpTransport = std::function<HttpReply(std::string_view method, const std::string& url, const std::string& body, const HttpHeaders& headers)>;

// The transport used outside tests: cpp-httplib, 10 second timeouts.
HttpReply http_request(std::string_view method, const std::string& url, const std::string& body, const HttpHeaders& headers);
// The same, waiting up to `seconds` for the answer.
HttpReply http_request_within(int seconds, std::string_view method, const std::string& url, const std::string& body, const HttpHeaders& headers);

// Percent-encoding of everything but letters, digits and "_.-~".
std::string url_quote(std::string_view text);

struct Proxy {
    std::string host;
    int port = 0;
    bool authenticated = false;  // the setting carries a user and password
};

// The proxy the environment asks for (https_proxy / http_proxy, unless no_proxy
// covers the host), as Python's urllib picks it. `authority` is "host[:port]".
std::optional<Proxy> proxy_for(std::string_view scheme, std::string_view authority);

struct FirebaseEndpoints {
    std::string sign_in = "https://identitytoolkit.googleapis.com/v1/accounts:signInWithPassword";
    std::string token = "https://securetoken.googleapis.com/v1/token";
    HttpTransport transport = http_request;
    std::function<double()> now;
};

struct FirebaseAccount {
    std::string database_url;
    std::string api_key;
    std::string email;
    std::string uid;
    std::string refresh_token;
};

// One user's corner of a Firebase Realtime Database, over its REST API:
// users/<uid>/cp-coach/<name>. Every member may throw SyncError.
class Firebase {
public:
    Firebase(FirebaseAccount account, FirebaseEndpoints endpoints);

    // Exchanges the password for the uid and a refresh token; the password is not kept.
    void sign_in(const std::string& password);

    struct Value {
        Json value;
        std::string etag;  // names this version, for a later conditional write
    };
    Json get(std::string_view name);
    Value get_with_etag(std::string_view name);
    // Conditional write: false when the value changed on the server since `etag` was read.
    bool put(std::string_view name, const Json& value, const std::string& etag);

    const FirebaseAccount& account() const { return account_; }

private:
    const std::string& id_token();
    std::string url(std::string_view name);

    FirebaseAccount account_;
    FirebaseEndpoints endpoints_;
    std::string id_token_;
    double expires_ = 0;
};

}  // namespace cpcoach
