#include "monitor/http_api.hpp"

#include "core/atcoder.hpp"
#include "core/difficulty.hpp"
#include "core/domains.hpp"
#include "core/error.hpp"
#include "core/merge.hpp"
#include "core/text.hpp"
#include "helper/files.hpp"

#include <httplib.h>

namespace cpcoach {
namespace {

constexpr int kMaxPostBody = 32768;
constexpr int kMaxTexts = 98304;  // /difficulty carries a statement and an editorial

std::string read_page_file(const std::filesystem::path& path) {
    auto text = helper::read_file(path);
    if (!text) throw std::runtime_error(path.string() + ": ficheiro em falta");
    return std::move(*text);
}

void replace_first(std::string& text, std::string_view from, std::string_view to) {
    if (const auto at = text.find(from); at != std::string::npos) text.replace(at, from.size(), to);
}

const Json& field(const Json& body, std::string_view key, const Json& fallback) {
    const auto found = body.find(std::string(key));
    return found == body.end() ? fallback : *found;
}

HttpApi::Response error(std::string_view message) { return {400, dumps(Json{{"error", message}}), "application/json"}; }

const Json kNull;

}  // namespace

struct HttpApi::Server {
    httplib::Server http;
};

HttpApi::HttpApi(std::filesystem::path root, DataFile& data, Blocker& blocker, Sync* sync)
    : root_(std::move(root)), data_(data), blocker_(blocker), sync_(sync), server_(std::make_unique<Server>()) {
    const auto adapt = [this](const httplib::Request& in, httplib::Response& out) {
        Request request{in.method, in.path, {}, in.get_header_value("Host"), in.body, in.get_header_value("X-CP-Tools") == "1"};
        for (const auto& [key, value] : in.params) request.query += (request.query.empty() ? "" : "&") + key + "=" + value;
        Response response;
        try {
            response = handle(request);
        } catch (const std::exception& failure) {
            response = {500, dumps(Json{{"error", failure.what()}}), "application/json"};
        }
        out.status = response.status;
        out.set_header("X-CP-Tools", "1");
        out.set_header("Cache-Control", "no-store");
        if (response.status != 204) out.set_content(response.body, response.content_type.c_str());
    };
    // A POST is a small JSON object: refuse a larger one before its body is read.
    server_->http.set_pre_routing_handler([](const httplib::Request& request, httplib::Response& response) {
        if (request.method != "POST") return httplib::Server::HandlerResponse::Unhandled;
        const std::string length = request.get_header_value("Content-Length");
        if (!length.empty() && length.size() <= 5 && std::ranges::all_of(length, [](unsigned char c) { return std::isdigit(c); }) &&
            std::stoi(length) <= (request.path == "/difficulty" ? kMaxTexts : kMaxPostBody))
            return httplib::Server::HandlerResponse::Unhandled;
        response.status = 400;
        response.set_header("X-CP-Tools", "1");
        response.set_header("Cache-Control", "no-store");
        response.set_header("Connection", "close");
        response.set_content(R"({"error":"Pedido inválido."})", "application/json");
        return httplib::Server::HandlerResponse::Handled;
    });
    server_->http.Get(".*", adapt);
    server_->http.Put(".*", adapt);
    server_->http.Post(".*", adapt);
    // The page keeps several connections open, and one request may wait on the
    // root helper or on the database: never let those use up every worker.
    server_->http.new_task_queue = [] { return new httplib::ThreadPool(32); };
    server_->http.set_keep_alive_timeout(2);
    // Not SO_REUSEPORT, the library's default: a port in use by another program must be refused.
    server_->http.set_socket_options([](int socket) {
        const int yes = 1;
        ::setsockopt(socket, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    });
}

HttpApi::~HttpApi() { stop(); }

int HttpApi::bind(int port) {
    const int bound = port ? (server_->http.bind_to_port("127.0.0.1", port) ? port : -1) : server_->http.bind_to_any_port("127.0.0.1");
    if (bound <= 0) throw std::runtime_error("Não foi possível abrir a porta " + std::to_string(port) + " em 127.0.0.1.");
    return bound;
}

void HttpApi::serve() { server_->http.listen_after_bind(); }
void HttpApi::stop() { server_->http.stop(); }

HttpApi::Response HttpApi::handle(const Request& request) {
    const std::string_view host = std::string_view(request.host).substr(0, request.host.find(':'));
    if (host != "localhost" && host != "127.0.0.1") return {403, "{}"};
    if (request.method == "GET") return get(request);
    if (request.method == "PUT") return put(request);
    if (request.method == "POST") return post(request);
    return {404, "{}"};
}

std::string HttpApi::page() const {
    std::string page = read_page_file(root_ / "cp-tools.html");
    replace_first(page, "<title>CP Tools</title>", "<title>CP Coach — CP Tools</title>");
    replace_first(page, "  cur = tab;\n", "  cur = tab;\n  show(tab);\n");
    const std::string panel = read_page_file(root_ / "cp-coach-panel.html") + "</body>";
    for (std::size_t at = 0; (at = page.find("</body>", at)) != std::string::npos; at += panel.size()) page.replace(at, 7, panel);
    return page;
}

HttpApi::Response HttpApi::get(const Request& request) {
    if (request.path == "/blocker/status") return {200, dumps(blocker_.status())};
    if (request.path == "/data") {
        const std::lock_guard lock(data_.mutex());
        auto body = data_.read();
        if (!body) return {204, {}};
        served_.insert(file_revision(*body));
        return {200, std::move(*body)};
    }
    if (request.path == "/atcoder/schedule") {
        // AtCoder's page is asked at most every ten minutes; a failure is not remembered.
        const std::lock_guard lock(schedule_mutex_);
        const auto now = std::chrono::steady_clock::now();
        if (schedule_.empty() || now - schedule_at_ > std::chrono::minutes(10)) {
            try {
                const HttpReply reply = transport("GET", "https://atcoder.jp/contests/?lang=en", "", {{"User-Agent", "cp-coach"}});
                if (reply.status != 200) return {502, dumps(Json{{"error", "AtCoder respondeu " + std::to_string(reply.status) + "."}})};
                schedule_ = dumps(atcoder_upcoming(reply.body));
                schedule_at_ = now;
            } catch (const std::exception& failure) {
                return {502, dumps(Json{{"error", failure.what()}})};
            }
        }
        return {200, schedule_};
    }
    if (static const std::string_view prefix = "/atcoder/resources/"; request.path.starts_with(prefix)) {
        // AtCoder Problems' lists, for when the page is not allowed to read them itself (they are at times served
        // without the header that lets another site's page read them). Asked at most once an hour; a failure is
        // not remembered.
        static const std::set<std::string_view> names{"problems.json", "problem-models.json", "contests.json", "contest-problem.json"};
        const std::string name = request.path.substr(prefix.size());
        if (!names.contains(name)) return {404, "{}"};
        const std::lock_guard lock(resources_mutex_);
        const auto now = std::chrono::steady_clock::now();
        auto& [body, at] = resources_[name];
        if (body.empty() || now - at > std::chrono::hours(1)) {
            try {
                HttpReply reply = transport("GET", "https://kenkoooo.com/atcoder/resources/" + name, "", {{"User-Agent", "cp-coach"}});
                if (reply.status != 200) return {502, dumps(Json{{"error", "O AtCoder Problems respondeu " + std::to_string(reply.status) + "."}})};
                if (reply.body.empty() || (reply.body.front() != '[' && reply.body.front() != '{'))
                    return {502, dumps(Json{{"error", "O AtCoder Problems deu uma resposta ilegível."}})};
                body = std::move(reply.body);
                at = now;
            } catch (const std::exception& failure) {
                return {502, dumps(Json{{"error", failure.what()}})};
            }
        }
        return {200, body};
    }
    if (request.path == "/" || request.path == "/cp-tools.html") return {200, page(), "text/html; charset=utf-8"};
    return {404, "{}"};
}

HttpApi::Response HttpApi::put(const Request& request) {
    if (request.path != "/data" || !request.marked) return {403, "{}"};
    {
        const std::lock_guard lock(data_.mutex());
        if (sync_) {
            const auto body = data_.read();
            const auto current = body ? file_revision(*body) : std::nullopt;
            // The sync just replaced the file and the page has not read it yet; the page retries after reading.
            if (sync_->wrote(current) && !served_.contains(current)) return {409, "{}"};
        }
        data_.replace(request.body);
    }
    if (sync_) sync_->trigger();
    return {200, "{}"};
}

// The three marks and the estimated rating of a problem given by its statement and editorial.
Json HttpApi::difficulty(const Json& body) {
    const Json& statement = field(body, "statement", kNull);
    const Json& editorial = field(body, "editorial", kNull);
    if (!statement.is_string() || !editorial.is_string() || trim(statement.get<std::string>()).empty() || trim(editorial.get<std::string>()).empty())
        throw UserError("Indica o enunciado e o editorial.");
    // In these sessions the monitor terminates local models, Ollama among them.
    const Json status = blocker_.status();
    if (const Json& mode = field(field(status, "current", kNull), "mode", kNull); mode == "practice-no-ai" || mode == "contest")
        throw UserError("Durante uma sessão sem IA o Ollama é terminado: avalia o problema fora da sessão.");
    const std::lock_guard lock(difficulty_mutex_);
    const std::string model(kDifficultyModel);
    try {
        const HttpReply tags = ollama("GET", ollama_url + "/api/tags", "", {});
        const auto listed = tags.status == 200 ? parse_json(tags.body) : std::nullopt;
        if (!listed || !listed->is_object()) throw UserError("O Ollama respondeu " + std::to_string(tags.status) + ".");
        std::optional<std::string> digest;
        if (const Json& models = field(*listed, "models", kNull); models.is_array())
            for (const Json& entry : models)
                if (entry.is_object() && field(entry, "name", kNull) == model) digest = field(entry, "digest", "").get<std::string>();
        if (!digest) throw UserError("O modelo " + model + " não está instalado no Ollama. Instala-o com: ollama pull " + model);
        const HttpReply reply =
            ollama("POST", ollama_url + "/api/generate", dumps(difficulty_request(difficulty_prompt(statement.get<std::string>(), editorial.get<std::string>()))),
                   {{"Content-Type", "application/json"}});
        if (reply.status != 200) throw UserError("O Ollama respondeu " + std::to_string(reply.status) + ".");
        auto marks = difficulty_marks(reply.body);
        if (!marks) throw UserError("O modelo não deu três notas legíveis. Tenta outra vez.");
        Json result = std::move(*marks);
        result["rating"] = difficulty_rating(result);
        result["model_id"] = digest->substr(0, kDifficultyModelId.size());
        result["same_model"] = digest->starts_with(kDifficultyModelId);
        return result;
    } catch (const SyncError&) {
        throw UserError("Sem resposta do Ollama em " + ollama_url + ". Instala-o (ollama.com) e deixa-o a correr.");
    }
}

HttpApi::Response HttpApi::post(const Request& request) {
    if (!request.marked) return {403, "{}"};
    try {
        const int limit = request.path == "/difficulty" ? kMaxTexts : kMaxPostBody;
        if (request.body.empty() || request.body.size() > static_cast<std::size_t>(limit)) throw UserError("Pedido inválido.");
        const auto parsed = parse_json(request.body);
        if (!parsed) throw UserError("Pedido inválido: não é JSON.");
        if (!parsed->is_object()) throw UserError("Esperado um objeto JSON.");
        const Json& body = *parsed;
        const std::string& path = request.path;
        if (path == "/difficulty") return {200, dumps(difficulty(body))};
        if (path.starts_with("/sync/")) {
            if (!sync_) throw UserError("Sincronização indisponível.");
            if (path == "/sync/connect")
                sync_->connect(field(body, "database_url", kNull), field(body, "api_key", kNull), field(body, "email", kNull), field(body, "password", kNull));
            else if (path == "/sync/disconnect")
                sync_->disconnect();
            else if (path == "/sync/now")
                sync_->tick();
            else
                return {404, "{}"};
        } else if (path == "/blocker/start") {
            blocker_.start(field(body, "mode", kNull), field(body, "minutes", 120), field(body, "strictness", "strict"));
        } else if (path == "/blocker/preferences") {
            blocker_.set_preferences(field(body, "mode", kNull), field(body, "minutes", kNull), field(body, "strictness", "strict"));
        } else if (path == "/blocker/allowed") {
            if (field(body, "reset", kNull) == true) {
                Json defaults = Json::array();
                for (const std::string_view host : domains::default_allowed()) defaults.push_back(host);
                blocker_.set_allowed(defaults);
            } else {
                blocker_.set_allowed(field(body, "allowed", kNull));
            }
        } else if (path == "/blocker/stop") {
            blocker_.stop(field(body, "confirmation", ""));
        } else if (path == "/blocker/foreground") {
            if (const Json& pid = field(body, "pid", kNull); pid.is_number_integer() && pid.get<std::int64_t>() > 0 && pid.get<std::int64_t>() < (1 << 22))
                blocker_.add_client(static_cast<pid_t>(pid.get<std::int64_t>()));
            blocker_.lifecycle("resumed");
        } else if (path == "/blocker/background") {
            blocker_.lifecycle("background");
        } else {
            return {404, "{}"};
        }
        return {200, dumps(blocker_.status())};
    } catch (const UserError& failure) {
        return error(failure.what());
    }
}

}  // namespace cpcoach
