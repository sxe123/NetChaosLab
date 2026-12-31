#pragma once

#include "netchaos/types.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string_view>

namespace netchaos {

struct Scenario {
    std::uint64_t packets{10000};
    std::uint64_t seed{42};
    std::size_t payload_bytes{128};
    FaultProfile profile{};
};

// Parses the documented NetChaosLab scenario format: a flat JSON object
// containing numeric options. Unknown or duplicate keys are rejected.
[[nodiscard]] Scenario parse_scenario_json(std::string_view json);

// Reads a scenario file and applies the same validation as parse_scenario_json.
[[nodiscard]] Scenario read_scenario_json(const std::filesystem::path& path);

} // namespace netchaos
