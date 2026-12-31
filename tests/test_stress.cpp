#include "netchaos/seeded_rng.hpp"
#include "netchaos/virtual_network.hpp"
#include "test_framework.hpp"

#include <array>
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace {

void check_stats_equal(const netchaos::NetworkStats& left,
                       const netchaos::NetworkStats& right) {
    NC_CHECK(left.submitted == right.submitted);
    NC_CHECK(left.rejected == right.rejected);
    NC_CHECK(left.dropped == right.dropped);
    NC_CHECK(left.burst_dropped == right.burst_dropped);
    NC_CHECK(left.queue_dropped == right.queue_dropped);
    NC_CHECK(left.duplicate_queue_dropped == right.duplicate_queue_dropped);
    NC_CHECK(left.duplicated == right.duplicated);
    NC_CHECK(left.corrupted == right.corrupted);
    NC_CHECK(left.delivered == right.delivered);
    NC_CHECK(left.bytes_submitted == right.bytes_submitted);
    NC_CHECK(left.bytes_delivered == right.bytes_delivered);
    NC_CHECK(left.peak_pending == right.peak_pending);
    NC_CHECK(left.peak_pending_bytes == right.peak_pending_bytes);
}

void check_trace_equal(const std::vector<netchaos::TraceEvent>& left,
                       const std::vector<netchaos::TraceEvent>& right) {
    NC_CHECK(left.size() == right.size());
    for (std::size_t i = 0; i < left.size(); ++i) {
        NC_CHECK(left[i].kind == right[i].kind);
        NC_CHECK(left[i].time == right[i].time);
        NC_CHECK(left[i].packet_id == right[i].packet_id);
        NC_CHECK(left[i].source == right[i].source);
        NC_CHECK(left[i].destination == right[i].destination);
        NC_CHECK(left[i].sequence == right[i].sequence);
        NC_CHECK(left[i].payload_size == right[i].payload_size);
        NC_CHECK(left[i].detail == right[i].detail);
    }
}

void check_deliveries_equal(const std::vector<netchaos::Delivery>& left,
                            const std::vector<netchaos::Delivery>& right) {
    NC_CHECK(left.size() == right.size());
    for (std::size_t i = 0; i < left.size(); ++i) {
        NC_CHECK(left[i].packet.id == right[i].packet.id);
        NC_CHECK(left[i].packet.source == right[i].packet.source);
        NC_CHECK(left[i].packet.destination == right[i].packet.destination);
        NC_CHECK(left[i].packet.sequence == right[i].packet.sequence);
        NC_CHECK(left[i].packet.payload == right[i].packet.payload);
        NC_CHECK(left[i].sent_at == right[i].sent_at);
        NC_CHECK(left[i].delivered_at == right[i].delivered_at);
    }
}

} // namespace

NC_TEST(seeded_long_impairment_runs_preserve_accounting_and_reproduce_exactly) {
    for (std::uint64_t seed = 1; seed <= 20; ++seed) {
        netchaos::SeededRng generator{seed * 7919U};
        netchaos::FaultProfile profile;
        profile.loss_rate = generator.unit_interval() * 0.45;
        profile.duplicate_rate = generator.unit_interval() * 0.35;
        profile.corruption_rate = generator.unit_interval() * 0.25;
        profile.reorder_rate = generator.unit_interval() * 0.75;
        profile.base_latency = std::chrono::microseconds{
            static_cast<std::int64_t>(generator.next_u32() % 8000U)};
        profile.jitter = std::chrono::microseconds{
            static_cast<std::int64_t>(generator.next_u32() % 3000U)};
        profile.reorder_delay = std::chrono::microseconds{
            static_cast<std::int64_t>(generator.next_u32() % 12000U)};
        profile.bandwidth_bytes_per_second =
            32U * 1024U + static_cast<std::uint64_t>(generator.next_u32() % 512U) * 1024U;
        profile.max_packet_bytes = 128U;
        profile.max_pending_packets =
            static_cast<std::size_t>(generator.next_u32() % 96U);
        profile.max_pending_bytes =
            static_cast<std::size_t>(generator.next_u32() % 4097U);

        netchaos::VirtualNetwork first{profile, seed};
        netchaos::VirtualNetwork second{profile, seed};
        std::vector<netchaos::TraceEvent> first_trace;
        std::vector<netchaos::TraceEvent> second_trace;
        std::size_t first_trace_pending_bytes = 0U;
        std::size_t first_trace_peak_bytes = 0U;
        bool first_trace_bytes_valid = true;
        first.set_trace_sink([&](const auto& event) {
            first_trace.push_back(event);
            if (event.kind == netchaos::TraceKind::queued ||
                event.kind == netchaos::TraceKind::duplicated) {
                if (event.payload_size >
                    std::numeric_limits<std::size_t>::max() -
                        first_trace_pending_bytes) {
                    first_trace_bytes_valid = false;
                } else {
                    first_trace_pending_bytes += event.payload_size;
                }
                first_trace_peak_bytes =
                    std::max(first_trace_peak_bytes, first_trace_pending_bytes);
            } else if (event.kind == netchaos::TraceKind::delivered) {
                if (event.payload_size > first_trace_pending_bytes) {
                    first_trace_bytes_valid = false;
                } else {
                    first_trace_pending_bytes -= event.payload_size;
                }
            }
        });
        second.set_trace_sink([&second_trace](const auto& event) {
            second_trace.push_back(event);
        });

        std::uint64_t offered_bytes = 0;
        constexpr std::uint64_t packet_count = 500;
        for (std::uint64_t i = 0; i < packet_count; ++i) {
            const std::size_t payload_size =
                static_cast<std::size_t>(generator.next_u32() % 160U);
            const auto payload_byte =
                static_cast<std::byte>(generator.next_u32() & 0xFFU);
            netchaos::Packet packet{
                i + 1U,
                static_cast<netchaos::EndpointId>(1U + generator.next_u32() % 4U),
                static_cast<netchaos::EndpointId>(10U + generator.next_u32() % 4U),
                static_cast<std::uint32_t>(i),
                std::vector<std::byte>(payload_size, payload_byte)
            };
            offered_bytes += static_cast<std::uint64_t>(payload_size);

            const auto send_time = netchaos::SimTime{
                static_cast<std::int64_t>(i * 1000U) +
                static_cast<std::int64_t>(generator.next_u32() % 900U)};
            const bool first_accepted = first.send(packet, send_time);
            const bool second_accepted = second.send(std::move(packet), send_time);
            NC_CHECK(first_accepted == second_accepted);
        }

        const auto first_deliveries = first.receive_ready(netchaos::SimTime::max());
        const auto second_deliveries = second.receive_ready(netchaos::SimTime::max());
        check_stats_equal(first.stats(), second.stats());
        check_trace_equal(first_trace, second_trace);
        check_deliveries_equal(first_deliveries, second_deliveries);

        const auto& stats = first.stats();
        const std::uint64_t accepted = stats.submitted - stats.rejected;
        NC_CHECK(stats.submitted == packet_count);
        NC_CHECK(stats.rejected <= stats.submitted);
        NC_CHECK(stats.dropped <= accepted);
        NC_CHECK(stats.burst_dropped <= stats.dropped);
        NC_CHECK(stats.queue_dropped >= stats.duplicate_queue_dropped);
        NC_CHECK(stats.queue_dropped - stats.duplicate_queue_dropped <= stats.dropped);
        NC_CHECK(stats.duplicated <= accepted - stats.dropped);
        NC_CHECK(stats.delivered == accepted - stats.dropped + stats.duplicated);
        NC_CHECK(stats.bytes_submitted == offered_bytes);
        NC_CHECK(first.pending() == 0U);
        NC_CHECK(second.pending() == 0U);
        NC_CHECK(first.pending_bytes() == 0U);
        NC_CHECK(second.pending_bytes() == 0U);
        NC_CHECK(first_trace_bytes_valid);
        NC_CHECK(first_trace_pending_bytes == first.pending_bytes());
        NC_CHECK(first_trace_peak_bytes == stats.peak_pending_bytes);

        std::array<std::uint64_t, 7> trace_counts{};
        for (const auto& event : first_trace) {
            ++trace_counts[static_cast<std::size_t>(event.kind)];
        }

        NC_CHECK(trace_counts[static_cast<std::size_t>(netchaos::TraceKind::submitted)] ==
                 stats.submitted);
        NC_CHECK(trace_counts[static_cast<std::size_t>(netchaos::TraceKind::rejected)] ==
                 stats.rejected);
        NC_CHECK(trace_counts[static_cast<std::size_t>(netchaos::TraceKind::dropped)] ==
                 stats.dropped + stats.duplicate_queue_dropped);
        NC_CHECK(trace_counts[static_cast<std::size_t>(netchaos::TraceKind::queued)] ==
                 accepted - stats.dropped);
        NC_CHECK(trace_counts[static_cast<std::size_t>(netchaos::TraceKind::duplicated)] ==
                 stats.duplicated);
        NC_CHECK(trace_counts[static_cast<std::size_t>(netchaos::TraceKind::corrupted)] ==
                 stats.corrupted);
        NC_CHECK(trace_counts[static_cast<std::size_t>(netchaos::TraceKind::delivered)] ==
                 stats.delivered);

        std::uint64_t delivered_bytes = 0;
        for (std::size_t i = 0; i < first_deliveries.size(); ++i) {
            if (i != 0U) {
                NC_CHECK(first_deliveries[i - 1U].delivered_at <=
                         first_deliveries[i].delivered_at);
            }
            delivered_bytes += static_cast<std::uint64_t>(
                first_deliveries[i].packet.payload.size());
        }
        NC_CHECK(stats.bytes_delivered == delivered_bytes);
    }
}
