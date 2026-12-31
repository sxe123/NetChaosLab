#include "netchaos/endpoint_network.hpp"

#include <algorithm>
#include <limits>
#include <queue>
#include <stdexcept>

namespace netchaos {
namespace {

template <typename T>
void add_saturated(T& total, T value) noexcept {
    const auto maximum = std::numeric_limits<T>::max();
    total = value > maximum - total ? maximum : total + value;
}

std::uint64_t mix_seed(std::uint64_t value) noexcept {
    value += 0x9E3779B97F4A7C15ULL;
    value = (value ^ (value >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    value = (value ^ (value >> 27U)) * 0x94D049BB133111EBULL;
    return value ^ (value >> 31U);
}

} // namespace

EndpointNetwork::EndpointNetwork(FaultProfile default_profile,
                                 std::uint64_t seed)
    : default_profile_(default_profile), seed_(seed) {
    // Validate the default profile immediately rather than waiting for the
    // first packet to create a route.
    const VirtualNetwork validation{default_profile_, seed_};
    (void)validation;
}

void EndpointNetwork::set_link_profile(EndpointId source,
                                       EndpointId destination,
                                       FaultProfile profile) {
    const LinkKey key{source, destination};
    const auto existing = links_.find(key);

    if (existing != links_.end() &&
        existing->second->stats().submitted != 0) {
        throw std::logic_error(
            "a link profile cannot be changed after its first packet; reset the network first");
    }

    std::unique_ptr<VirtualNetwork> link{
        new VirtualNetwork{profile, link_seed(source, destination)}};
    link->set_trace_sink(trace_sink_);

    if (existing == links_.end()) {
        links_.emplace(key, std::move(link));
    } else {
        existing->second = std::move(link);
    }
}

const FaultProfile* EndpointNetwork::link_profile(
    EndpointId source, EndpointId destination) const noexcept {
    const auto found = links_.find(LinkKey{source, destination});
    return found == links_.end() ? nullptr : &found->second->profile();
}

const NetworkStats* EndpointNetwork::link_stats(
    EndpointId source, EndpointId destination) const noexcept {
    const auto found = links_.find(LinkKey{source, destination});
    return found == links_.end() ? nullptr : &found->second->stats();
}

bool EndpointNetwork::send(Packet packet, SimTime now) {
    VirtualNetwork& link =
        get_or_create_link(packet.source, packet.destination);
    const bool accepted = link.send(std::move(packet), now);
    peak_pending_ = std::max(peak_pending_, pending());
    peak_pending_bytes_ = std::max(peak_pending_bytes_, pending_bytes());
    return accepted;
}

std::vector<Delivery> EndpointNetwork::receive_ready(SimTime now) {
    struct ReadyCursor {
        SimTime delivered_at{};
        std::size_t link_index{};
        std::size_t delivery_index{};
    };
    struct LaterReady {
        bool operator()(const ReadyCursor& left,
                        const ReadyCursor& right) const noexcept {
            if (left.delivered_at != right.delivered_at) {
                return left.delivered_at > right.delivered_at;
            }
            if (left.link_index != right.link_index) {
                return left.link_index > right.link_index;
            }
            return left.delivery_index > right.delivery_index;
        }
    };

    // Each VirtualNetwork already returns a due-time-sorted sequence. Keep
    // those sequences and perform a deterministic k-way merge instead of
    // sorting every packet in the combined result.
    std::vector<std::vector<Delivery>> ready_by_link;
    ready_by_link.reserve(links_.size());
    std::size_t total_ready = 0U;

    for (auto& entry : links_) {
        ready_by_link.push_back(entry.second->receive_ready(now));
        const std::size_t count = ready_by_link.back().size();
        const auto maximum = std::numeric_limits<std::size_t>::max();
        total_ready = count > maximum - total_ready
                          ? maximum
                          : total_ready + count;
    }

    std::vector<Delivery> deliveries;
    deliveries.reserve(total_ready);

    std::priority_queue<ReadyCursor, std::vector<ReadyCursor>, LaterReady> ready;
    for (std::size_t link_index = 0U;
         link_index < ready_by_link.size(); ++link_index) {
        if (!ready_by_link[link_index].empty()) {
            ready.push(ReadyCursor{
                ready_by_link[link_index].front().delivered_at,
                link_index,
                0U
            });
        }
    }

    while (!ready.empty()) {
        const ReadyCursor cursor = ready.top();
        ready.pop();

        auto& route_deliveries = ready_by_link[cursor.link_index];
        deliveries.push_back(
            std::move(route_deliveries[cursor.delivery_index]));

        const std::size_t next_index = cursor.delivery_index + 1U;
        if (next_index < route_deliveries.size()) {
            ready.push(ReadyCursor{
                route_deliveries[next_index].delivered_at,
                cursor.link_index,
                next_index
            });
        }
    }

    return deliveries;
}

void EndpointNetwork::set_trace_sink(TraceSink sink) {
    trace_sink_ = std::move(sink);
    for (auto& entry : links_) {
        entry.second->set_trace_sink(trace_sink_);
    }
}

NetworkStats EndpointNetwork::stats() const noexcept {
    NetworkStats total{};

    for (const auto& entry : links_) {
        const NetworkStats& current = entry.second->stats();
        add_saturated(total.submitted, current.submitted);
        add_saturated(total.rejected, current.rejected);
        add_saturated(total.dropped, current.dropped);
        add_saturated(total.burst_dropped, current.burst_dropped);
        add_saturated(total.queue_dropped, current.queue_dropped);
        add_saturated(total.duplicate_queue_dropped, current.duplicate_queue_dropped);
        add_saturated(total.duplicated, current.duplicated);
        add_saturated(total.corrupted, current.corrupted);
        add_saturated(total.delivered, current.delivered);
        add_saturated(total.bytes_submitted, current.bytes_submitted);
        add_saturated(total.bytes_delivered, current.bytes_delivered);
    }

    total.peak_pending = peak_pending_;
    total.peak_pending_bytes = peak_pending_bytes_;
    return total;
}

std::size_t EndpointNetwork::pending() const noexcept {
    std::size_t total = 0;
    for (const auto& entry : links_) {
        add_saturated(total, entry.second->pending());
    }
    return total;
}

std::size_t EndpointNetwork::pending_bytes() const noexcept {
    std::size_t total = 0;
    for (const auto& entry : links_) {
        add_saturated(total, entry.second->pending_bytes());
    }
    return total;
}

std::vector<EndpointLinkSnapshot> EndpointNetwork::link_snapshots() const {
    std::vector<EndpointLinkSnapshot> snapshots;
    snapshots.reserve(links_.size());

    for (const auto& entry : links_) {
        snapshots.push_back(EndpointLinkSnapshot{
            entry.first.first,
            entry.first.second,
            entry.second->profile(),
            entry.second->stats(),
            entry.second->pending(),
            entry.second->pending_bytes()
        });
    }
    return snapshots;
}

void EndpointNetwork::reset(FaultProfile default_profile,
                            std::uint64_t seed) {
    const VirtualNetwork validation{default_profile, seed};
    (void)validation;

    links_.clear();
    default_profile_ = default_profile;
    seed_ = seed;
    peak_pending_ = 0;
    peak_pending_bytes_ = 0;
}

std::uint64_t EndpointNetwork::link_seed(
    EndpointId source, EndpointId destination) const noexcept {
    const std::uint64_t route =
        (static_cast<std::uint64_t>(source) << 32U) |
        static_cast<std::uint64_t>(destination);
    return mix_seed(seed_ ^ route);
}

VirtualNetwork& EndpointNetwork::get_or_create_link(
    EndpointId source, EndpointId destination) {
    const LinkKey key{source, destination};
    const auto found = links_.find(key);
    if (found != links_.end()) {
        return *found->second;
    }

    std::unique_ptr<VirtualNetwork> link{
        new VirtualNetwork{default_profile_, link_seed(source, destination)}};
    link->set_trace_sink(trace_sink_);
    VirtualNetwork& result = *link;
    links_.emplace(key, std::move(link));
    return result;
}

} // namespace netchaos
