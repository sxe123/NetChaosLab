#include "netchaos/virtual_network.hpp"

#include <array>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <cstdlib>
#include <utility>
#include <vector>

namespace {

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

void require(bool condition) {
    if (!condition) {
        std::abort();
    }
}

} // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                      std::size_t size) {
    if (size > max_fuzz_input_bytes) {
        return 0;
    }

    ByteStream input{data, size};
    const std::uint64_t seed = input.next_u64();
    const std::uint64_t packet_count =
        1U + static_cast<std::uint64_t>(input.next() % 64U);

    netchaos::FaultProfile profile;
    profile.loss_rate = static_cast<double>(input.next()) / 255.0;
    profile.duplicate_rate = static_cast<double>(input.next()) / 255.0;
    profile.corruption_rate = static_cast<double>(input.next()) / 255.0;
    profile.reorder_rate = static_cast<double>(input.next()) / 255.0;
    profile.loss_burst_enter_rate = static_cast<double>(input.next()) / 255.0;
    profile.loss_burst_exit_rate = static_cast<double>(input.next()) / 255.0;
    profile.loss_burst_rate = static_cast<double>(input.next()) / 255.0;
    profile.base_latency = netchaos::SimTime{
        static_cast<std::int64_t>(input.next_u32() % 1'000'001U)};
    profile.jitter = netchaos::SimTime{
        static_cast<std::int64_t>(input.next_u32() % 500'001U)};
    profile.reorder_delay = netchaos::SimTime{
        static_cast<std::int64_t>(input.next_u32() % 2'000'001U)};
    profile.bandwidth_bytes_per_second =
        static_cast<std::uint64_t>(input.next_u32()) * 1024U;
    profile.max_packet_bytes =
        1U + static_cast<std::size_t>(input.next());
    profile.max_pending_packets =
        static_cast<std::size_t>(input.next_u32() % 33U);
    profile.max_pending_bytes =
        static_cast<std::size_t>(input.next_u32() % 65537U);

    netchaos::VirtualNetwork network{profile, seed};
    std::vector<netchaos::TraceEvent> trace;
    trace.reserve(static_cast<std::size_t>(packet_count) * 8U);
    std::size_t trace_pending_bytes = 0U;
    std::size_t trace_peak_pending_bytes = 0U;
    bool trace_bytes_valid = true;
    network.set_trace_sink([&](const netchaos::TraceEvent& event) {
        trace.push_back(event);
        if (event.kind == netchaos::TraceKind::queued ||
            event.kind == netchaos::TraceKind::duplicated) {
            if (event.payload_size >
                std::numeric_limits<std::size_t>::max() - trace_pending_bytes) {
                trace_bytes_valid = false;
            } else {
                trace_pending_bytes += event.payload_size;
            }
            trace_peak_pending_bytes =
                std::max(trace_peak_pending_bytes, trace_pending_bytes);
        } else if (event.kind == netchaos::TraceKind::delivered) {
            if (event.payload_size > trace_pending_bytes) {
                trace_bytes_valid = false;
            } else {
                trace_pending_bytes -= event.payload_size;
            }
        }
    });

    std::uint64_t offered_bytes = 0U;
    for (std::uint64_t i = 0U; i < packet_count; ++i) {
        const std::size_t payload_size =
            static_cast<std::size_t>(input.next_u32() % 300U);
        const auto payload_byte =
            static_cast<std::byte>(input.next());
        netchaos::Packet packet{
            i + 1U,
            static_cast<netchaos::EndpointId>(1U + input.next() % 8U),
            static_cast<netchaos::EndpointId>(20U + input.next() % 8U),
            static_cast<std::uint32_t>(i),
            std::vector<std::byte>(payload_size, payload_byte)
        };
        offered_bytes += static_cast<std::uint64_t>(payload_size);

        const std::int64_t send_time =
            static_cast<std::int64_t>(i * 1000U) +
            static_cast<std::int64_t>(input.next()) * 100;
        (void)network.send(std::move(packet), netchaos::SimTime{send_time});
    }

    const auto deliveries = network.receive_ready(netchaos::SimTime::max());
    const auto& stats = network.stats();

    require(stats.submitted == packet_count);
    require(stats.rejected <= stats.submitted);
    const std::uint64_t accepted = stats.submitted - stats.rejected;
    require(stats.dropped <= accepted);
    require(stats.burst_dropped <= stats.dropped);
    require(stats.queue_dropped >= stats.duplicate_queue_dropped);
    require(stats.queue_dropped - stats.duplicate_queue_dropped <= stats.dropped);
    require(stats.duplicated <= accepted - stats.dropped);
    require(stats.delivered ==
            accepted - stats.dropped + stats.duplicated);
    require(deliveries.size() == stats.delivered);
    require(network.pending() == 0U);
    require(network.pending_bytes() == 0U);
    require(trace_bytes_valid);
    require(trace_pending_bytes == network.pending_bytes());
    require(trace_peak_pending_bytes == stats.peak_pending_bytes);
    if (profile.max_pending_bytes != 0U) {
        require(stats.peak_pending_bytes <= profile.max_pending_bytes);
    }
    require(stats.bytes_submitted == offered_bytes);

    std::array<std::uint64_t, 7> trace_counts{};
    for (const auto& event : trace) {
        const auto kind = static_cast<std::size_t>(event.kind);
        require(kind < trace_counts.size());
        ++trace_counts[kind];
    }

    require(trace_counts[static_cast<std::size_t>(
                netchaos::TraceKind::submitted)] == stats.submitted);
    require(trace_counts[static_cast<std::size_t>(
                netchaos::TraceKind::rejected)] == stats.rejected);
    require(trace_counts[static_cast<std::size_t>(
                netchaos::TraceKind::dropped)] ==
            stats.dropped + stats.duplicate_queue_dropped);
    require(trace_counts[static_cast<std::size_t>(
                netchaos::TraceKind::queued)] == accepted - stats.dropped);
    require(trace_counts[static_cast<std::size_t>(
                netchaos::TraceKind::duplicated)] == stats.duplicated);
    require(trace_counts[static_cast<std::size_t>(
                netchaos::TraceKind::corrupted)] == stats.corrupted);
    require(trace_counts[static_cast<std::size_t>(
                netchaos::TraceKind::delivered)] == stats.delivered);

    std::uint64_t delivered_bytes = 0U;
    for (std::size_t i = 0U; i < deliveries.size(); ++i) {
        if (i != 0U) {
            require(deliveries[i - 1U].delivered_at <=
                    deliveries[i].delivered_at);
        }
        delivered_bytes += static_cast<std::uint64_t>(
            deliveries[i].packet.payload.size());
    }
    require(stats.bytes_delivered == delivered_bytes);
    return 0;
}
