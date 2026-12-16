// Contract tests between api/schema.json (what the web form offers) and
// parse_config (what the server accepts): defaults must be accepted, and every
// min, max and choice in the schema must match the parser.

#include <gtest/gtest.h>

#include <cmath>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "si/api/config_json.hpp"
#include "si/api/result_json.hpp"

using nlohmann::json;

namespace {

// json_pointer for a dotted path like "rules.taker_fee_bps"
json::json_pointer pointer(const std::string& dotted) {
    std::string out;
    std::size_t start = 0;
    while (start <= dotted.size()) {
        const auto dot = dotted.find('.', start);
        out +=
            "/" + dotted.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
        if (dot == std::string::npos) {
            break;
        }
        start = dot + 1;
    }
    return json::json_pointer(out);
}

const json& schema() {
    static const json s = si::api::schema_json();
    return s;
}

// The config the form starts from: every default in the schema
json default_config() {
    json config = json::object();
    for (const auto& p : schema()["params"]) {
        config[pointer(p["path"])] = p["default"];
    }
    config["populations"] = json::array();
    for (const auto& agent : schema()["agents"]) {
        config["populations"].push_back(agent["default"]);
    }
    return config;
}

// Expects the parser to reject `body` on exactly `field`
void expect_rejected(const json& body, const std::string& field, const std::string& why) {
    try {
        (void)si::api::parse_config(body);
        ADD_FAILURE() << "accepted " << why << " for " << field;
    } catch (const si::api::ValidationError& e) {
        EXPECT_EQ(e.field(), field) << why;
    }
}

// min and max themselves must be accepted, and just below min / just above max
// rejected on `field`: the schema is neither looser nor stricter than the parser
// `min_from` names a sibling field whose value is the minimum (uniform max >= min).
void check_range(const json& base,
                 const json::json_pointer& where,
                 const std::string& field,
                 json spec,
                 const json& siblings = json::object()) {
    if (spec.contains("min_from")) {
        spec["min"] = siblings.at(spec["min_from"].get<std::string>());
    }
    const bool is_int = spec["type"] == "int";
    const double step = is_int ? 1.0 : 1e-6;
    for (const char* bound : {"min", "max"}) {
        if (spec.contains(bound)) {
            json body = base;
            body[where] = spec[bound];
            try {
                (void)si::api::parse_config(body);
            } catch (const si::api::ValidationError& e) {
                ADD_FAILURE() << "rejected " << field << " = " << spec[bound] << " (schema "
                              << bound << "): " << e.field() << " " << e.what();
            }
        }
    }
    if (spec.contains("min")) {
        json body = base;
        const double below =
            spec["min"].get<double>() - std::max(step, std::abs(spec["min"].get<double>()) * 1e-6);
        body[where] = is_int ? json(static_cast<std::int64_t>(std::floor(below))) : json(below);
        expect_rejected(body, field, "a value below min");
    }
    if (spec.contains("max")) {
        json body = base;
        const double above =
            spec["max"].get<double>() + std::max(step, std::abs(spec["max"].get<double>()) * 1e-6);
        body[where] = is_int ? json(static_cast<std::int64_t>(std::ceil(above))) : json(above);
        expect_rejected(body, field, "a value above max");
    }
}

const json& kinds(const std::string& family) {
    return schema()["distributions"][family];
}

}  // namespace

TEST(Schema, IsServedFromSchemaJson) {
    EXPECT_FALSE(schema()["params"].empty());
    EXPECT_EQ(schema()["agents"].size(), 4U);
    EXPECT_EQ(json::parse(std::string(si::api::schema_text())), schema());
}

TEST(Schema, DefaultsAreAccepted) {
    EXPECT_NO_THROW((void)si::api::parse_config(default_config()));
}

TEST(Schema, GlobalRangesMatchTheParser) {
    const json base = default_config();
    for (const auto& p : schema()["params"]) {
        if (p["type"] == "int" || p["type"] == "float") {
            check_range(base, pointer(p["path"]), p["path"], p);
        }
    }
}

TEST(Schema, EveryChoiceIsAcceptedAndOthersAreNot) {
    const json base = default_config();
    for (const auto& p : schema()["params"]) {
        if (!p.contains("choices")) {
            continue;
        }
        for (const auto& choice : p["choices"]) {
            json body = base;
            body[pointer(p["path"])] = choice["value"];
            EXPECT_NO_THROW((void)si::api::parse_config(body))
                << p["path"] << " = " << choice["value"];
        }
        if (p["type"] == "enum") {
            json body = base;
            body[pointer(p["path"])] = "not_a_choice";
            expect_rejected(body, p["path"], "an unknown choice");
        }
    }
}

TEST(Schema, AgentParameterRangesMatchTheParser) {
    const json base = default_config();
    const auto& agents = schema()["agents"];
    for (std::size_t i = 0; i < agents.size(); ++i) {
        const std::string prefix = "populations[" + std::to_string(i) + "]";
        for (const auto& p : agents[i]["params"]) {
            if (p["type"] == "distribution") {
                continue;
            }
            const auto where = json::json_pointer("/populations/" + std::to_string(i) + "/params/" +
                                                  p["path"].get<std::string>());
            check_range(base, where, prefix + ".params." + p["path"].get<std::string>(), p);
        }
        for (const auto& p : schema()["population"]) {
            if (p["type"] != "distribution") {
                const auto where = json::json_pointer("/populations/" + std::to_string(i) + "/" +
                                                      p["path"].get<std::string>());
                check_range(base, where, prefix + "." + p["path"].get<std::string>(), p);
            }
        }
    }
}

TEST(Schema, DistributionKindsMatchTheParser) {
    const json base = default_config();
    // Where each family appears in the default config: (population index, path)
    const std::vector<std::pair<std::string, std::string>> uses = {
        {"latency", "/populations/0/feed_latency"},
        {"size", "/populations/0/params/size_dist"},
        {"depth", "/populations/0/params/depth_dist"},
    };
    for (const auto& [family, path] : uses) {
        const std::string field =
            "populations[0]" + std::string(path).substr(std::string("/populations/0").size());
        std::string dotted = field;
        for (auto& c : dotted) {
            if (c == '/') {
                c = '.';
            }
        }
        for (const auto& kind : kinds(family)) {
            // Each kind with its default parameters is accepted
            json dist = {{"kind", kind["kind"]}};
            for (const auto& p : kind["params"]) {
                dist[p["path"].get<std::string>()] = p["default"];
            }
            json body = base;
            body[json::json_pointer(path)] = dist;
            EXPECT_NO_THROW((void)si::api::parse_config(body)) << family << " " << kind["kind"];

            // ... and its parameter ranges match
            for (const auto& p : kind["params"]) {
                check_range(body,
                            json::json_pointer(path + "/" + p["path"].get<std::string>()),
                            dotted + "." + p["path"].get<std::string>(),
                            p,
                            dist);
            }
        }
    }
}
