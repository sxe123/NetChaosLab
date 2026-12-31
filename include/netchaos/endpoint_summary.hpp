#pragma once

#include "netchaos/endpoint_network.hpp"
#include "netchaos/summary.hpp"

#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <vector>

namespace netchaos {

struct EndpointRouteSummary {
    EndpointId source{};
    EndpointId destination{};
    FaultProfile profile{};
    NetworkStats stats{};
    std::uint64_t accepted_packets{};
    double loss_rate{};
    LatencySummary latency{};
};

struct EndpointNetworkSummary {
    std::uint32_t schema_version{1};
    std::uint64_t seed{};
    std::uint64_t requested_packets{};
    NetworkStats stats{};
    std::uint64_t accepted_packets{};
    double loss_rate{};
    LatencySummary latency{};
    std::vector<EndpointRouteSummary> routes;
};

// Builds a completed multi-route report. Every delivered packet must be
// represented in the route counters and delivery vector.
[[nodiscard]] EndpointNetworkSummary make_endpoint_network_summary(
    std::uint64_t seed,
    std::uint64_t requested_packets,
    const EndpointNetwork& network,
    const std::vector<Delivery>& deliveries);

// Writes schema-versioned JSON using locale-independent number formatting.
void write_endpoint_network_summary_json(
    const EndpointNetworkSummary& summary,
    std::ostream& output);
void write_endpoint_network_summary_json(
    const EndpointNetworkSummary& summary,
    const std::filesystem::path& path);

} // namespace netchaos
