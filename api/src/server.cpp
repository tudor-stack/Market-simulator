#include "si/api/server.hpp"

#include <httplib.h>

#include <cstddef>
#include <exception>
#include <nlohmann/json.hpp>
#include <string>

#include "si/api/config_json.hpp"
#include "si/api/job_registry.hpp"
#include "si/api/result_json.hpp"

namespace si::api {
namespace {

using nlohmann::json;

constexpr int kOk = 200;
constexpr int kAccepted = 202;
constexpr int kBadRequest = 400;
constexpr int kNotFound = 404;
constexpr int kServerError = 500;

void send(httplib::Response& res, int status, const json& body) {
    res.status = status;
    res.set_content(body.dump(), "application/json");
}

void not_found(httplib::Response& res, const std::string& id) {
    send(res, kNotFound, error_json("not_found", "no simulation with id " + id));
}

// Parses ?from=; only non-negative integers are accepted
bool parse_from(const httplib::Request& req, std::size_t& from) {
    if (!req.has_param("from")) {
        from = 0;
        return true;
    }
    const std::string raw = req.get_param_value("from");
    if (raw.empty() || raw.size() > 15 ||
        raw.find_first_not_of("0123456789") != std::string::npos) {
        return false;
    }
    from = std::stoull(raw);
    return true;
}

}  // namespace

ApiServer::ApiServer(gateway::RunPace pace)
    : jobs_(std::make_unique<JobRegistry>(pace)), http_(std::make_unique<httplib::Server>()) {
    auto& http = *http_;
    auto& jobs = *jobs_;

    http.Get("/api/schema", [](const httplib::Request&, httplib::Response& res) {
        send(res, kOk, schema_json());
    });

    http.Post("/api/simulations", [&jobs](const httplib::Request& req, httplib::Response& res) {
        const json body = json::parse(req.body, nullptr, /*allow_exceptions=*/false);
        if (body.is_discarded()) {
            send(res, kBadRequest, error_json("invalid_json", "request body is not valid JSON"));
            return;
        }
        try {
            const std::string id = jobs.submit(parse_config(body), body);
            send(res, kAccepted, {{"run_id", id}});
        } catch (const ValidationError& e) {
            send(res, kBadRequest, error_json(e.code(), e.what(), e.field()));
        }
    });

    http.Get(R"(/api/simulations/([^/]+))",
             [&jobs](const httplib::Request& req, httplib::Response& res) {
                 const std::string id = req.matches[1];
                 if (auto status = jobs.status(id)) {
                     send(res, kOk, *status);
                 } else {
                     not_found(res, id);
                 }
             });

    http.Get(R"(/api/simulations/([^/]+)/result)",
             [&jobs](const httplib::Request& req, httplib::Response& res) {
                 const std::string id = req.matches[1];
                 std::size_t from = 0;
                 if (!parse_from(req, from)) {
                     send(res,
                          kBadRequest,
                          error_json("invalid_value", "must be a non-negative integer", "from"));
                     return;
                 }
                 if (auto result = jobs.result(id, from)) {
                     send(res, kOk, *result);
                 } else {
                     not_found(res, id);
                 }
             });

    // Takes the ContentReader only so that httplib doesn't read the body itself:
    // browsers send DELETE without a Content-Length, and it would wait 5 s for
    // a body that never comes before calling the handler.
    http.Delete(R"(/api/simulations/([^/]+))",
                [&jobs](const httplib::Request& req,
                        httplib::Response& res,
                        const httplib::ContentReader& /*body*/) {
                    const std::string id = req.matches[1];
                    if (jobs.cancel(id)) {
                        send(res, kOk, {{"run_id", id}, {"status", "cancelled"}});
                    } else {
                        not_found(res, id);
                    }
                });

    http.set_exception_handler(
        [](const httplib::Request&, httplib::Response& res, const std::exception_ptr& ep) {
            std::string message = "internal error";
            try {
                std::rethrow_exception(ep);
            } catch (const std::exception& e) {
                message = e.what();
            } catch (...) {
                message = "unknown error";
            }
            send(res, kServerError, error_json("internal", message));
        });
}

ApiServer::~ApiServer() {
    stop();
}

bool ApiServer::listen(const std::string& host, int port) {
    return http_->listen(host, port);
}

int ApiServer::bind_any_port(const std::string& host) {
    return http_->bind_to_any_port(host);
}

bool ApiServer::serve() {
    return http_->listen_after_bind();
}

void ApiServer::stop() {
    if (http_->is_running()) {
        http_->stop();
    }
}

}  // namespace si::api
