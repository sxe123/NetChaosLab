#pragma once

#include "netchaos/virtual_network.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace netchaos {

// A detached copy of one route's configuration and counters.
struct EndpointLinkSnapshot {
    EndpointId source{};
    EndpointId destination{};
    FaultProfile profile{};
    NetworkStats stats{};
    std::size_t pending_packets{};
    std::size_t pending_bytes{};
};

// A deterministic collection of independent, one-way endpoint links.
// Each (source, destination) pair owns its own fault profile, RNG stream,
// delivery queue, and bandwidth shaper.
class EndpointNetwork {
public:
    using TraceSink = VirtualNetwork::TraceSink;

    explicit EndpointNetwork(FaultProfile default_profile = {},
                             std::uint64_t seed = 1);

    // Configure a directed link before sending its first packet.
    // A link profile cannot be changed after traffic has entered that link;
    // call reset() to discard all state and configure a new topology.
    void set_link_profile(EndpointId source, EndpointId destination,
                          FaultProfile profile);

    // Returns nullptr until the directed link is configured or first used.
    [[nodiscard]] const FaultProfile* link_profile(
        EndpointId source, EndpointId destination) const noexcept;

    // Returns nullptr until the directed link is configured or first used.
    [[nodiscard]] const NetworkStats* link_stats(
        EndpointId source, EndpointId destination) const noexcept;

    [[nodiscard]] bool send(Packet packet, SimTime now);
    [[nodiscard]] std::vector<Delivery> receive_ready(SimTime now);

    void set_trace_sink(TraceSink sink);

    // Packet counters are summed across links. peak_pending and
    // peak_pending_bytes are high-water marks of aggregate pending usage
    // observed by this network; each route snapshot retains its own peak.
    [[nodiscard]] NetworkStats stats() const noexcept;
    [[nodiscard]] std::size_t pending() const noexcept;
    // Current aggregate payload bytes held by all directed route queues.
    [[nodiscard]] std::size_t pending_bytes() const noexcept;

    // Returns detached route snapshots in deterministic (source, destination)
    // order. Later sends/resets do not mutate previously returned snapshots.
    [[nodiscard]] std::vector<EndpointLinkSnapshot> link_snapshots() const;

    // Clears every link and its counters, then installs a new default profile
    // and seed. The trace sink remains attached.
    void reset(FaultProfile default_profile, std::uint64_t seed);

private:
    using LinkKey = std::pair<EndpointId, EndpointId>;
    using LinkMap = std::map<LinkKey, std::unique_ptr<VirtualNetwork>>;

    [[nodiscard]] std::uint64_t link_seed(EndpointId source,
                                          EndpointId destination) const noexcept;
    [[nodiscard]] VirtualNetwork& get_or_create_link(EndpointId source,
                                                      EndpointId destination);
    FaultProfile default_profile_;
    std::uint64_t seed_;
    LinkMap links_;
    TraceSink trace_sink_;
    std::size_t peak_pending_{0};
    std::size_t peak_pending_bytes_{0};
};

} // namespace netchaos
