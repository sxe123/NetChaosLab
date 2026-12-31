#pragma once

#include "netchaos/types.hpp"
#include "netchaos/virtual_network.hpp"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <vector>

namespace netchaos {

struct LatencySummary {
    std::uint64_t sample_count{};
    std::uint64_t min_ns{};
    std::uint64_t max_ns{};
    double average_ns{};
    std::uint64_t p50_ns{};
    std::uint64_t p95_ns{};
    std::uint64_t p99_ns{};
};

struct SimulationSummary {
    std::uint32_t schema_version{1};
    std::uint64_t seed{};
    std::uint64_t requested_packets{};
    std::size_t payload_bytes{};
    FaultProfile profile{};
    NetworkStats stats{};
    std::uint64_t accepted_packets{};
    double loss_rate{};
    LatencySummary latency{};
};

// Builds a stable summary from a completed simulation. Latency percentiles use
// the nearest-rank method (ceil(q * sample_count)); all latency values are ns.
[[nodiscard]] SimulationSummary make_simulation_summary(
    std::uint64_t seed,
    std::uint64_t requested_packets,
    std::size_t payload_bytes,
    const FaultProfile& profile,
    const NetworkStats& stats,
    const std::vector<Delivery>& deliveries);

// Writes schema-versioned JSON. Missing latency samples are represented as null.
void write_summary_json(const SimulationSummary& summary, std::ostream& output);
void write_summary_json(const SimulationSummary& summary,
                        const std::filesystem::path& path);

} // namespace netchaos
