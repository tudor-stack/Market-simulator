#pragma once

// Parses and validates the POST /api/simulations request body.

#include <cstdint>
#include <nlohmann/json_fwd.hpp>
#include <stdexcept>
#include <string>
#include <utility>

#include "si/gateway/sim_config.hpp"

namespace si::api {

// A field-level validation failure, reported to the client as
// 400 { "error": { "code", "field", "message" } }.
class ValidationError : public std::runtime_error {
public:
    ValidationError(std::string code, std::string field, const std::string& message)
        : std::runtime_error(message), code_(std::move(code)), field_(std::move(field)) {}

    [[nodiscard]] const std::string& code() const { return code_; }
    [[nodiscard]] const std::string& field() const { return field_; }

private:
    std::string code_;
    std::string field_;
};

// Throws ValidationError on the first invalid or missing field.
gateway::SimConfig parse_config(const nlohmann::json& body);

// Identifies a request body: the same values give the same hash, whatever the
// order of the keys and the spacing. Reported as "fnv64-<hex>".
std::uint64_t hash_config(const nlohmann::json& body);

}  // namespace si::api
