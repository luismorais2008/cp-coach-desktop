#include "monitor/firebase.hpp"

#include "core/text.hpp"
#include "helper/system.hpp"

#include <httplib.h>

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <sstream>

namespace cpcoach {
namespace {

SyncError auth_error(const std::string& raw) {
    std::string code = "resposta inesperada";
    if (const auto answer = parse_json(raw))
        if (const Json* error = find_value(*answer, "error"))
            if (const Json* message = find_value(*error, "message"); message && message->is_string()) code = message->get<std::string>();
    return SyncError("Autenticação Firebase recusada: " + code + ".");
}

SyncError failure(int status) {
    if (status == 401 || status == 403)
        return SyncError("A base de dados recusou o acesso (" + std::to_string(status) + "). Confirma as regras e o login.");
    return SyncError("Erro " + std::to_string(status) + " da base de dados.");
}

Json parse_answer(const std::string& raw) {
    auto value = parse_json(raw);
    if (!value) throw SyncError("Resposta inesperada da base de dados.");
    return std::move(*value);
}

std::string text_field(const Json& answer, std::string_view key) {
    const Json* value = find_value(answer, key);
    if (!value || !value->is_string()) throw SyncError("Resposta inesperada da autenticação Firebase.");
    return value->get<std::string>();
}

// "expiresIn" arrives as a string of seconds.
double lifetime(const Json& answer, std::string_view key) {
    const Json* value = find_value(answer, key);
    try {
        if (value && value->is_string()) return std::stod(value->get<std::string>());
    } catch (const std::exception&) {
    }
    return value && value->is_number() ? value->get<double>() : 3600;
}

}  // namespace

std::string url_quote(std::string_view text) {
    std::string quoted;
    for (const char c : text) {
        const auto byte = static_cast<unsigned char>(c);
        if (std::isalnum(byte) || c == '_' || c == '.' || c == '-' || c == '~') {
            quoted += c;
        } else {
            quoted += '%';
            quoted += "0123456789ABCDEF"[byte >> 4];
            quoted += "0123456789ABCDEF"[byte & 15];
        }
    }
    return quoted;
}

std::optional<Proxy> proxy_for(std::string_view scheme, std::string_view authority) {
    // As urllib: the lower-case variable wins, and an empty one means "no proxy" even if the upper-case one is set.
    const auto setting = [](std::string name) -> std::string {
        if (const char* value = std::getenv(name.c_str())) return value;
        std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
        const char* value = std::getenv(name.c_str());
        return value ? value : "";
    };
    const std::string_view host = authority.substr(0, authority.rfind(':') == std::string_view::npos ? authority.size() : authority.rfind(':'));
    std::istringstream exceptions(setting("no_proxy"));
    for (std::string entry; std::getline(exceptions, entry, ',');) {
        const std::string_view name = trim(entry);
        const std::string_view suffix = name.starts_with('.') ? name.substr(1) : name;
        if (name == "*" || (!suffix.empty() && (host == suffix || (host.ends_with(suffix) && host[host.size() - suffix.size() - 1] == '.'))))
            return std::nullopt;
    }
    std::string value = setting(std::string(scheme) + "_proxy");
    if (value.empty()) return std::nullopt;
    if (const auto at = value.find("://"); at != std::string::npos) value.erase(0, at + 3);
    value = value.substr(0, value.find('/'));
    Proxy proxy;
    if (const auto at = value.rfind('@'); at != std::string::npos) {
        proxy.authenticated = true;
        value.erase(0, at + 1);
    }
    const auto colon = value.rfind(':');
    proxy.host = value.substr(0, colon);
    proxy.port = scheme == "https" ? 443 : 80;  // urllib's default: the port of the request's scheme
    if (colon != std::string::npos) {
        const std::string_view port = std::string_view(value).substr(colon + 1);
        if (std::from_chars(port.data(), port.data() + port.size(), proxy.port).ptr != port.data() + port.size()) return std::nullopt;
    }
    return proxy.host.empty() ? std::nullopt : std::optional(proxy);
}

HttpReply http_request(std::string_view method, const std::string& url, const std::string& body, const HttpHeaders& headers) {
    return http_request_within(10, method, url, body, headers);
}

HttpReply http_request_within(int seconds, std::string_view method, const std::string& url, const std::string& body, const HttpHeaders& headers) {
    const auto scheme_end = url.find("://");
    const auto path_start = scheme_end == std::string::npos ? std::string::npos : url.find('/', scheme_end + 3);
    if (path_start == std::string::npos) throw SyncError("Sem ligação à base de dados (endereço inválido).");
    httplib::Client client(url.substr(0, path_start));
    if (const auto proxy = proxy_for(url.substr(0, scheme_end), url.substr(scheme_end + 3, path_start - scheme_end - 3))) {
        // cpp-httplib would repeat the proxy's credentials inside the tunnel, to the database server.
        if (proxy->authenticated) throw SyncError("Sem ligação à base de dados (proxy com utilizador e palavra-passe não é suportado).");
        client.set_proxy(proxy->host.c_str(), proxy->port);
    }
    client.set_connection_timeout(10);
    client.set_read_timeout(seconds);
    client.set_write_timeout(seconds);
    httplib::Headers sent(headers.begin(), headers.end());
    std::string content_type = "application/octet-stream";
    if (const auto type = headers.find("Content-Type"); type != headers.end()) {
        content_type = type->second;
        sent.erase("Content-Type");
    }
    const std::string path = url.substr(path_start);
    const httplib::Result result = method == "GET"    ? client.Get(path.c_str(), sent)
                                   : method == "PUT"  ? client.Put(path.c_str(), sent, body, content_type.c_str())
                                                      : client.Post(path.c_str(), sent, body, content_type.c_str());
    if (!result) throw SyncError("Sem ligação à base de dados (" + httplib::to_string(result.error()) + ").");
    return {result->status, result->body, result->get_header_value("ETag")};
}

Firebase::Firebase(FirebaseAccount account, FirebaseEndpoints endpoints) : account_(std::move(account)), endpoints_(std::move(endpoints)) {
    if (!endpoints_.now) endpoints_.now = helper::unix_time;
}

void Firebase::sign_in(const std::string& password) {
    const Json request{{"email", account_.email}, {"password", password}, {"returnSecureToken", true}};
    const HttpReply reply =
        endpoints_.transport("POST", endpoints_.sign_in + "?key=" + url_quote(account_.api_key), dumps(request), {{"Content-Type", "application/json"}});
    if (reply.status != 200) throw auth_error(reply.body);
    const Json answer = parse_answer(reply.body);
    account_.uid = text_field(answer, "localId");
    account_.refresh_token = text_field(answer, "refreshToken");
    id_token_ = text_field(answer, "idToken");
    expires_ = endpoints_.now() + lifetime(answer, "expiresIn");
}

const std::string& Firebase::id_token() {
    if (id_token_.empty() || endpoints_.now() > expires_ - 60) {
        const std::string request = "grant_type=refresh_token&refresh_token=" + url_quote(account_.refresh_token);
        const HttpReply reply = endpoints_.transport("POST", endpoints_.token + "?key=" + url_quote(account_.api_key), request,
                                                     {{"Content-Type", "application/x-www-form-urlencoded"}});
        if (reply.status != 200) throw auth_error(reply.body);
        const Json answer = parse_answer(reply.body);
        account_.refresh_token = text_field(answer, "refresh_token");
        id_token_ = text_field(answer, "id_token");
        expires_ = endpoints_.now() + lifetime(answer, "expires_in");
    }
    return id_token_;
}

std::string Firebase::url(std::string_view name) {
    return account_.database_url + "/users/" + url_quote(account_.uid) + "/cp-coach/" + std::string(name) + ".json?auth=" + url_quote(id_token());
}

Json Firebase::get(std::string_view name) {
    const HttpReply reply = endpoints_.transport("GET", url(name), {}, {});
    if (reply.status != 200) throw failure(reply.status);
    return parse_answer(reply.body);
}

Firebase::Value Firebase::get_with_etag(std::string_view name) {
    const HttpReply reply = endpoints_.transport("GET", url(name), {}, {{"X-Firebase-ETag", "true"}});
    if (reply.status != 200) throw failure(reply.status);
    return {parse_answer(reply.body), reply.etag};
}

bool Firebase::put(std::string_view name, const Json& value, const std::string& etag) {
    const HttpReply reply = endpoints_.transport("PUT", url(name), dumps(value), {{"Content-Type", "application/json"}, {"if-match", etag}});
    if (reply.status == 412) return false;
    if (reply.status != 200) throw failure(reply.status);
    return true;
}

}  // namespace cpcoach
