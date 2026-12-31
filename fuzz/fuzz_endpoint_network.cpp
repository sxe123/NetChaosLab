#include "netchaos/endpoint_summary.hpp"

#include <array>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <cstdlib>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace {

using netchaos::EndpointId;

constexpr std::size_t route_count = 16U;
constexpr std::size_t max_fuzz_input_bytes = 1024U * 1024U;

class ByteStream {
public:
    ByteStream(const std::uint8_t* data, std::size_t size) noexcept
        : data_(data), size_(size) {}

    std::uint8_t next() noexcept {
        if (size_ == 0U) {
            return 0U;
        }
        const std::uint8_t value = data_[position_ % size_];
        ++position_;
        return value;
    }

    std::uint32_t next_u32() noexcept {
        std::uint32_t value = 0U;
        for (unsigned int i = 0U; i < 4U; ++i) {
            value = (value << 8U) | next();
        }
        return value;
    }

    std::uint64_t next_u64() noexcept {
        std::uint64_t value = 0U;
        for (unsigned int i = 0U; i < 8U; ++i) {
            value = (value << 8U) | next();
        }
        return value;
    }

private:
    const std::uint8_t* data_;
    std::size_t size_;
    std::size_t position_{0U};
};

struct InputRecord {
    netchaos::Packet packet;
    netchaos::SimTime sent_at{};
    std::size_t route{};
};

void require(bool condition) {
    if (!condition) {
        std::abort();
    }
}

void require_stats_equal(const netchaos::NetworkStats& left,
                         const netchaos::NetworkStats& right) {
    require(left.submitted == right.submitted);
    require(left.rejected == right.rejected);
    require(left.dropped == right.dropped);
    require(left.burst_dropped == right.burst_dropped);
    require(left.queue_dropped == right.queue_dropped);
    require(left.duplicate_queue_dropped == right.duplicate_queue_dropped);
    require(left.duplicated == right.duplicated);
    require(left.corrupted == right.corrupted);
    require(left.delivered == right.delivered);
    require(left.bytes_submitted == right.bytes_submitted);
    require(left.bytes_delivered == right.bytes_delivered);
    require(left.peak_pending == right.peak_pending);
    require(left.peak_pending_bytes == right.peak_pending_bytes);
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
    if (size > max_fuzz_input_bytes) {
        return 0;
    }

    ByteStream input{data, size};
    const std::uint64_t seed = input.next_u64();
    const std::size_t packet_count =
        1U + static_cast<std::size_t>(input.next() % 64U);

    netchaos::FaultProfile defaults;
    defaults.base_latency = netchaos::SimTime{0};
    defaults.jitter = netchaos::SimTime{0};
    defaults.reorder_delay = netchaos::SimTime{0};
    defaults.max_packet_bytes = 256U;

    std::array<netchaos::FaultProfile, route_count> profiles{};
    for (auto& profile : profiles) {
        profile.loss_rate = static_cast<double>(input.next()) / 255.0;
        profile.duplicate_rate = static_cast<double>(input.next()) / 255.0;
        profile.corruption_rate = static_cast<double>(input.next()) / 255.0;
        profile.reorder_rate = static_cast<double>(input.next()) / 255.0;
        profile.loss_burst_enter_rate = static_cast<double>(input.next()) / 255.0;
        profile.loss_burst_exit_rate = static_cast<double>(input.next()) / 255.0;
        profile.loss_burst_rate = static_cast<double>(input.next()) / 255.0;
        profile.base_latency = netchaos::SimTime{
            static_cast<std::int64_t>(input.next_u32() % 500'001U)};
        profile.jitter = netchaos::SimTime{
            static_cast<std::int64_t>(input.next_u32() % 100'001U)};
        profile.reorder_delay = netchaos::SimTime{
            static_cast<std::int64_t>(input.next_u32() % 750'001U)};
        profile.bandwidth_bytes_per_second =
            static_cast<std::uint64_t>(input.next_u32()) * 1024U;
        profile.max_packet_bytes =
            1U + static_cast<std::size_t>(input.next());
        profile.max_pending_packets =
            static_cast<std::size_t>(input.next() % 9U);
        profile.max_pending_bytes =
            static_cast<std::size_t>(input.next_u32() % 32769U);
    }

    std::vector<InputRecord> records;
    records.reserve(packet_count);
    std::uint64_t offered_bytes = 0U;
    for (std::size_t i = 0U; i < packet_count; ++i) {
        const EndpointId source =
            static_cast<EndpointId>(1U + input.next() % 4U);
        const EndpointId destination =
            static_cast<EndpointId>(10U + input.next() % 4U);
        const std::size_t route =
            static_cast<std::size_t>(source - 1U) * 4U +
            static_cast<std::size_t>(destination - 10U);
        const std::size_t payload_size =
            static_cast<std::size_t>(input.next_u32() % 300U);
        const auto payload_byte = static_cast<std::byte>(input.next());
        netchaos::Packet packet{
            static_cast<std::uint64_t>(i) + 1U,
            source,
            destination,
            static_cast<std::uint32_t>(i),
            std::vector<std::byte>(payload_size, payload_byte)
        };
        offered_bytes += static_cast<std::uint64_t>(payload_size);
        const std::int64_t sent_ns =
            static_cast<std::int64_t>(i * 1000U) +
            static_cast<std::int64_t>(input.next()) * 100;
        records.push_back(InputRecord{
            std::move(packet), netchaos::SimTime{sent_ns}, route});
    }

    netchaos::EndpointNetwork forward{defaults, seed};
    netchaos::EndpointNetwork grouped{defaults, seed};
    for (std::size_t route = 0U; route < route_count; ++route) {
        const netchaos::EndpointId source =
            static_cast<netchaos::EndpointId>(1U + route / 4U);
        const netchaos::EndpointId destination =
            static_cast<netchaos::EndpointId>(10U + route % 4U);
        forward.set_link_profile(source, destination, profiles[route]);
        grouped.set_link_profile(source, destination, profiles[route]);
    }

    std::vector<netchaos::TraceEvent> forward_trace;
    std::vector<netchaos::TraceEvent> grouped_trace;
    forward_trace.reserve(packet_count * 8U);
    grouped_trace.reserve(packet_count * 8U);
    std::size_t forward_trace_pending_bytes = 0U;
    std::size_t forward_trace_peak_bytes = 0U;
    bool forward_trace_bytes_valid = true;
    forward.set_trace_sink([&](const netchaos::TraceEvent& event) {
        forward_trace.push_back(event);
        if (event.kind == netchaos::TraceKind::queued ||
            event.kind == netchaos::TraceKind::duplicated) {
            if (event.payload_size >
                std::numeric_limits<std::size_t>::max() -
                    forward_trace_pending_bytes) {
                forward_trace_bytes_valid = false;
            } else {
                forward_trace_pending_bytes += event.payload_size;
            }
            forward_trace_peak_bytes =
                std::max(forward_trace_peak_bytes, forward_trace_pending_bytes);
        } else if (event.kind == netchaos::TraceKind::delivered) {
            if (event.payload_size > forward_trace_pending_bytes) {
                forward_trace_bytes_valid = false;
            } else {
                forward_trace_pending_bytes -= event.payload_size;
            }
        }
    });
    grouped.set_trace_sink([&grouped_trace](const netchaos::TraceEvent& event) {
        grouped_trace.push_back(event);
    });

    // First network uses the generated interleaving.
    for (const auto& record : records) {
        (void)forward.send(record.packet, record.sent_at);
    }

    // Second network processes routes in reverse key order while preserving
    // the original per-route packet order.
    for (std::size_t reverse = route_count; reverse > 0U; --reverse) {
        const std::size_t route = reverse - 1U;
        for (const auto& record : records) {
            if (record.route == route) {
                (void)grouped.send(record.packet, record.sent_at);
            }
        }
    }

    const auto forward_deliveries =
        forward.receive_ready(netchaos::SimTime::max());
    const auto grouped_deliveries =
        grouped.receive_ready(netchaos::SimTime::max());
    const auto& forward_stats = forward.stats();
    const auto& grouped_stats = grouped.stats();

    require_stats_equal(forward_stats, grouped_stats);
    require(forward.pending() == 0U);
    require(grouped.pending() == 0U);
    require(forward.pending_bytes() == 0U);
    require(grouped.pending_bytes() == 0U);
    require(forward_trace_bytes_valid);
    require(forward_trace_pending_bytes == forward.pending_bytes());
    require(forward_trace_peak_bytes == forward_stats.peak_pending_bytes);
    require(forward_stats.submitted == packet_count);
    require(forward_stats.bytes_submitted == offered_bytes);

    const std::uint64_t accepted =
        forward_stats.submitted - forward_stats.rejected;
    require(forward_stats.dropped <= accepted);
    require(forward_stats.burst_dropped <= forward_stats.dropped);
    require(forward_stats.queue_dropped >= forward_stats.duplicate_queue_dropped);
    require(forward_stats.queue_dropped - forward_stats.duplicate_queue_dropped <=
            forward_stats.dropped);
    require(forward_stats.duplicated <= accepted - forward_stats.dropped);
    require(forward_stats.delivered ==
            accepted - forward_stats.dropped + forward_stats.duplicated);
    require(forward_deliveries.size() == forward_stats.delivered);
    require(grouped_deliveries.size() == grouped_stats.delivered);
    require(forward_deliveries.size() == grouped_deliveries.size());

    std::array<std::uint64_t, 7> forward_trace_counts{};
    std::array<std::uint64_t, 7> grouped_trace_counts{};
    for (const auto& event : forward_trace) {
        const auto kind = static_cast<std::size_t>(event.kind);
        require(kind < forward_trace_counts.size());
        ++forward_trace_counts[kind];
    }
    for (const auto& event : grouped_trace) {
        const auto kind = static_cast<std::size_t>(event.kind);
        require(kind < grouped_trace_counts.size());
        ++grouped_trace_counts[kind];
    }
    require(forward_trace_counts == grouped_trace_counts);
    require(forward_trace_counts[static_cast<std::size_t>(
                netchaos::TraceKind::submitted)] == forward_stats.submitted);
    require(forward_trace_counts[static_cast<std::size_t>(
                netchaos::TraceKind::rejected)] == forward_stats.rejected);
    require(forward_trace_counts[static_cast<std::size_t>(
                netchaos::TraceKind::dropped)] ==
            forward_stats.dropped + forward_stats.duplicate_queue_dropped);
    require(forward_trace_counts[static_cast<std::size_t>(
                netchaos::TraceKind::queued)] ==
            accepted - forward_stats.dropped);
    require(forward_trace_counts[static_cast<std::size_t>(
                netchaos::TraceKind::duplicated)] == forward_stats.duplicated);
    require(forward_trace_counts[static_cast<std::size_t>(
                netchaos::TraceKind::corrupted)] == forward_stats.corrupted);
    require(forward_trace_counts[static_cast<std::size_t>(
                netchaos::TraceKind::delivered)] == forward_stats.delivered);

    std::uint64_t delivered_bytes = 0U;
    for (std::size_t i = 0U; i < forward_deliveries.size(); ++i) {
        const auto& left = forward_deliveries[i];
        const auto& right = grouped_deliveries[i];
        require(left.packet.id == right.packet.id);
        require(left.packet.source == right.packet.source);
        require(left.packet.destination == right.packet.destination);
        require(left.packet.sequence == right.packet.sequence);
        require(left.packet.payload == right.packet.payload);
        require(left.sent_at == right.sent_at);
        require(left.delivered_at == right.delivered_at);
        if (i != 0U) {
            require(forward_deliveries[i - 1U].delivered_at <=
                    left.delivered_at);
        }
        delivered_bytes +=
            static_cast<std::uint64_t>(left.packet.payload.size());
    }
    require(forward_stats.bytes_delivered == delivered_bytes);

    const auto forward_summary = netchaos::make_endpoint_network_summary(
        seed, static_cast<std::uint64_t>(packet_count), forward,
        forward_deliveries);
    const auto grouped_summary = netchaos::make_endpoint_network_summary(
        seed, static_cast<std::uint64_t>(packet_count), grouped,
        grouped_deliveries);
    require(forward_summary.routes.size() == route_count);
    require(grouped_summary.routes.size() == route_count);
    require(forward_summary.stats.submitted == grouped_summary.stats.submitted);
    require(forward_summary.stats.delivered == grouped_summary.stats.delivered);

    std::ostringstream forward_report;
    std::ostringstream grouped_report;
    netchaos::write_endpoint_network_summary_json(
        forward_summary, forward_report);
    netchaos::write_endpoint_network_summary_json(
        grouped_summary, grouped_report);
    require(forward_report.str() == grouped_report.str());

    const auto snapshots = forward.link_snapshots();
    require(snapshots.size() == route_count);

    for (std::size_t route = 0U; route < route_count; ++route) {
        const netchaos::EndpointId source =
            static_cast<netchaos::EndpointId>(1U + route / 4U);
        const netchaos::EndpointId destination =
            static_cast<netchaos::EndpointId>(10U + route % 4U);
        require(snapshots[route].source == source);
        require(snapshots[route].destination == destination);
        require(snapshots[route].profile.loss_rate == profiles[route].loss_rate);

        const auto* first = forward.link_stats(source, destination);
        const auto* second = grouped.link_stats(source, destination);
        require(first != nullptr);
        require(second != nullptr);
        require_stats_equal(snapshots[route].stats, *first);
        require(first->submitted == second->submitted);
        require(first->rejected == second->rejected);
        require(first->dropped == second->dropped);
        require(first->burst_dropped == second->burst_dropped);
        require(first->duplicated == second->duplicated);
        require(first->corrupted == second->corrupted);
        require(first->delivered == second->delivered);
        require(first->bytes_submitted == second->bytes_submitted);
        require(first->bytes_delivered == second->bytes_delivered);
    }

    return 0;
}
