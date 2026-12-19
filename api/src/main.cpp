// market-simulator: serves the HTTP API on http://127.0.0.1:8080
//
// Usage: market-simulator [port]
// The port can also be set with the SI_PORT environment variable.

#include <cstdlib>
#include <iostream>
#include <string>

#include "si/api/server.hpp"

namespace {

int port_from(int argc, char** argv) {
    constexpr int kDefaultPort = 8080;
    const char* raw = argc > 1 ? argv[1] : std::getenv("SI_PORT");  // NOLINT(concurrency-mt-unsafe)
    if (raw == nullptr) {
        return kDefaultPort;
    }
    try {
        return std::stoi(raw);
    } catch (...) {
        return kDefaultPort;
    }
}

}  // namespace

int main(int argc, char** argv) {
    const std::string host = "127.0.0.1";
    const int port = port_from(argc, argv);

    si::api::ApiServer server;
    std::cout << "market-simulator listening on http://" << host << ":" << port << "\n"
              << std::flush;
    if (!server.listen(host, port)) {
        std::cerr << "could not listen on " << host << ":" << port << " (port in use?)\n";
        return 1;
    }
    return 0;
}
