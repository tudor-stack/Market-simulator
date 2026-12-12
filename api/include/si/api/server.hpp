#pragma once

// HTTP routes for the five API endpoints in the README.

#include <memory>
#include <string>

#include "si/gateway/run_simulation.hpp"

namespace httplib {
class Server;
}

namespace si::api {

class JobRegistry;

class ApiServer {
public:
    explicit ApiServer(gateway::RunPace pace = {});
    ApiServer(const ApiServer&) = delete;
    ApiServer& operator=(const ApiServer&) = delete;
    ApiServer(ApiServer&&) = delete;
    ApiServer& operator=(ApiServer&&) = delete;
    ~ApiServer();

    // Binds and serves until stop(). Returns false if the port can't be bound.
    bool listen(const std::string& host, int port);

    // Binds to a free port and returns it (-1 on failure); call serve() next.
    int bind_any_port(const std::string& host);
    bool serve();

    void stop();

private:
    std::unique_ptr<JobRegistry> jobs_;
    std::unique_ptr<httplib::Server> http_;
};

}  // namespace si::api
