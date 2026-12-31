#include "netchaos/summary.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <ostream>
#include <sstream>
#include <locale>
#include <stdexcept>
#include <vector>

namespace netchaos {
namespace {

std::uint64_t latency_nanoseconds(SimTime delivered_at, SimTime sent_at) {
    if (delivered_at < sent_at) {
        throw std::invalid_argument(
            "delivery timestamp cannot precede its send timestamp");
    }

    // Unsigned conversion and subtraction are defined modulo 2^64. Since the
    // signed timestamps are ordered, this yields their full non-negative
    // mathematical distance, even when it exceeds INT64_MAX.
    return static_cast<std::uint64_t>(delivered_at.count()) -
           static_cast<std::uint64_t>(sent_at.count());
}

std::size_t nearest_rank_index(std::size_t sample_count,
                               std::size_t percentile) noexcept {
    // ceil(sample_count * percentile / 100), calculated without multiplying
    // the full sample count and risking size_t overflow.
    const std::size_t whole = (sample_count / 100U) * percentile;
    const std::size_t remainder =
        ((sample_count % 100U) * percentile + 99U) / 100U;
    const std::size_t rank = whole + remainder;
    return rank == 0U ? 0U : rank - 1U;
}


void validate_summary_for_json(const SimulationSummary& summary) {
    const auto valid_probability = [](double value) {
        return std::isfinite(value) && value >= 0.0 && value <= 1.0;
    };
    if (summary.schema_version != 1U) {
        throw std::invalid_argument("unsupported simulation summary schema version");
    }
    if (!valid_probability(summary.profile.loss_rate) ||
        !valid_probability(summary.profile.duplicate_rate) ||
        !valid_probability(summary.profile.corruption_rate) ||
        !valid_probability(summary.profile.reorder_rate) ||
        !valid_probability(summary.profile.loss_burst_enter_rate) ||
        !valid_probability(summary.profile.loss_burst_exit_rate) ||
        !valid_probability(summary.profile.loss_burst_rate)) {
        throw std::invalid_argument("summary fault probabilities must be finite values in [0, 1]");
    }
    if (summary.profile.base_latency < SimTime::zero() ||
        summary.profile.jitter < SimTime::zero() ||
        summary.profile.reorder_delay < SimTime::zero() ||
        summary.profile.max_packet_bytes == 0U) {
        throw std::invalid_argument("summary fault profile contains an invalid duration or packet limit");
    }

    if (summary.requested_packets != summary.stats.submitted) {
        throw std::invalid_argument(
            "summary requested packet count does not match submitted count");
    }
    if (summary.stats.rejected > summary.stats.submitted) {
        throw std::invalid_argument("summary rejected count exceeds submitted count");
    }
    const std::uint64_t accepted =
        summary.stats.submitted - summary.stats.rejected;
    if (summary.stats.dropped > accepted) {
        throw std::invalid_argument("summary dropped count exceeds accepted count");
    }
    if (summary.stats.burst_dropped > summary.stats.dropped) {
        throw std::invalid_argument("summary burst-dropped count exceeds total drops");
    }
    if ((summary.profile.max_pending_packets != 0U &&
         summary.stats.peak_pending > summary.profile.max_pending_packets) ||
        (summary.profile.max_pending_bytes != 0U &&
         summary.stats.peak_pending_bytes > summary.profile.max_pending_bytes)) {
        throw std::invalid_argument(
            "summary peak queue usage exceeds its configured capacity");
    }
    if (summary.stats.queue_dropped < summary.stats.duplicate_queue_dropped ||
        summary.stats.queue_dropped - summary.stats.duplicate_queue_dropped >
            summary.stats.dropped) {
        throw std::invalid_argument("summary queue-drop counters are inconsistent");
    }
    const std::uint64_t surviving = accepted - summary.stats.dropped;
    if (summary.stats.duplicated > surviving) {
        throw std::invalid_argument("summary duplicate count exceeds surviving packets");
    }
    if (summary.stats.corrupted > surviving) {
        throw std::invalid_argument("summary corrupted count exceeds surviving packets");
    }
    const std::uint64_t max_value =
        std::numeric_limits<std::uint64_t>::max();
    const std::uint64_t expected_deliveries =
        summary.stats.duplicated > max_value - surviving
            ? max_value
            : surviving + summary.stats.duplicated;
    if (summary.stats.delivered != expected_deliveries ||
        summary.accepted_packets != accepted ||
        summary.latency.sample_count != summary.stats.delivered) {
        throw std::invalid_argument("summary packet and latency counters are inconsistent");
    }

    const double expected_loss_rate =
        accepted == 0U ? 0.0
                       : static_cast<double>(summary.stats.dropped) /
                             static_cast<double>(accepted);
    if (!std::isfinite(summary.loss_rate) ||
        summary.loss_rate != expected_loss_rate) {
        throw std::invalid_argument("summary loss rate does not match packet counters");
    }

    if (summary.latency.sample_count == 0U) {
        return;
    }
    if (!std::isfinite(summary.latency.average_ns) ||
        summary.latency.min_ns > summary.latency.p50_ns ||
        summary.latency.p50_ns > summary.latency.p95_ns ||
        summary.latency.p95_ns > summary.latency.p99_ns ||
        summary.latency.p99_ns > summary.latency.max_ns ||
        summary.latency.average_ns <
            static_cast<double>(summary.latency.min_ns) ||
        summary.latency.average_ns >
            static_cast<double>(summary.latency.max_ns)) {
        throw std::invalid_argument("summary latency statistics are inconsistent");
    }
}

} // namespace

SimulationSummary make_simulation_summary(
    std::uint64_t seed,
    std::uint64_t requested_packets,
    std::size_t payload_bytes,
    const FaultProfile& profile,
    const NetworkStats& stats,
    const std::vector<Delivery>& deliveries) {
    const auto valid_probability = [](double value) {
        return std::isfinite(value) && value >= 0.0 && value <= 1.0;
    };
    if (!valid_probability(profile.loss_rate) ||
        !valid_probability(profile.duplicate_rate) ||
        !valid_probability(profile.corruption_rate) ||
        !valid_probability(profile.reorder_rate) ||
        !valid_probability(profile.loss_burst_enter_rate) ||
        !valid_probability(profile.loss_burst_exit_rate) ||
        !valid_probability(profile.loss_burst_rate)) {
        throw std::invalid_argument("fault probabilities must be finite values in [0, 1]");
    }
    if (profile.base_latency < SimTime::zero() ||
        profile.jitter < SimTime::zero() ||
        profile.reorder_delay < SimTime::zero() ||
        profile.max_packet_bytes == 0U) {
        throw std::invalid_argument("fault profile contains an invalid duration or packet limit");
    }
    if (requested_packets != stats.submitted) {
        throw std::invalid_argument(
            "requested packet count does not match submitted packet statistics");
    }
    if (stats.rejected > stats.submitted) {
        throw std::invalid_argument("rejected packet count exceeds submitted packet count");
    }

    if ((profile.max_pending_packets != 0U &&
         stats.peak_pending > profile.max_pending_packets) ||
        (profile.max_pending_bytes != 0U &&
         stats.peak_pending_bytes > profile.max_pending_bytes)) {
        throw std::invalid_argument(
            "peak queue usage exceeds the configured queue capacity");
    }

    const std::uint64_t accepted_packets = stats.submitted - stats.rejected;
    if (stats.dropped > accepted_packets) {
        throw std::invalid_argument("dropped packet count exceeds accepted packet count");
    }
    if (stats.burst_dropped > stats.dropped) {
        throw std::invalid_argument("burst-dropped count exceeds total dropped packets");
    }
    if (stats.queue_dropped < stats.duplicate_queue_dropped ||
        stats.queue_dropped - stats.duplicate_queue_dropped > stats.dropped) {
        throw std::invalid_argument("queue-drop counters are inconsistent");
    }
    const std::uint64_t surviving_packets =
        accepted_packets - stats.dropped;
    if (stats.duplicated > surviving_packets) {
        throw std::invalid_argument("duplicate count exceeds surviving original packets");
    }
    if (stats.corrupted > surviving_packets) {
        throw std::invalid_argument("corrupted packet count exceeds surviving originals");
    }
    const std::uint64_t max_value =
        std::numeric_limits<std::uint64_t>::max();
    const std::uint64_t max_deliveries =
        stats.duplicated > max_value - surviving_packets
            ? max_value
            : surviving_packets + stats.duplicated;
    if (stats.delivered != max_deliveries ||
        deliveries.size() != stats.delivered) {
        throw std::invalid_argument(
            "completed simulation must account for every scheduled delivery");
    }

    SimulationSummary summary;
    summary.seed = seed;
    summary.requested_packets = requested_packets;
    summary.payload_bytes = payload_bytes;
    summary.profile = profile;
    summary.stats = stats;
    summary.accepted_packets =
        stats.submitted >= stats.rejected ? stats.submitted - stats.rejected : 0U;
    summary.loss_rate =
        summary.accepted_packets == 0U
            ? 0.0
            : static_cast<double>(stats.dropped) /
                  static_cast<double>(summary.accepted_packets);

    std::vector<std::uint64_t> latencies;
    latencies.reserve(deliveries.size());
    long double total_nanoseconds = 0.0L;
    std::uint64_t delivered_bytes = 0U;

    for (const auto& delivery : deliveries) {
        const std::uint64_t packet_bytes =
            static_cast<std::uint64_t>(delivery.packet.payload.size());
        if (packet_bytes >
            std::numeric_limits<std::uint64_t>::max() - delivered_bytes) {
            throw std::invalid_argument("delivered byte total exceeds uint64 range");
        }
        delivered_bytes += packet_bytes;

        const std::uint64_t latency =
            latency_nanoseconds(delivery.delivered_at, delivery.sent_at);
        latencies.push_back(latency);
        total_nanoseconds += static_cast<long double>(latency);
    }

    if (delivered_bytes != stats.bytes_delivered) {
        throw std::invalid_argument(
            "delivered byte count does not match the delivery list");
    }

    std::sort(latencies.begin(), latencies.end());
    summary.latency.sample_count =
        static_cast<std::uint64_t>(latencies.size());

    if (!latencies.empty()) {
        summary.latency.min_ns = latencies.front();
        summary.latency.max_ns = latencies.back();
        summary.latency.average_ns =
            static_cast<double>(total_nanoseconds /
                                static_cast<long double>(latencies.size()));
        summary.latency.p50_ns =
            latencies[nearest_rank_index(latencies.size(), 50U)];
        summary.latency.p95_ns =
            latencies[nearest_rank_index(latencies.size(), 95U)];
        summary.latency.p99_ns =
            latencies[nearest_rank_index(latencies.size(), 99U)];
    }

    return summary;
}

void write_summary_json(const SimulationSummary& summary, std::ostream& output) {
    validate_summary_for_json(summary);
    std::ostringstream json;
    json.imbue(std::locale::classic());
    json << std::setprecision(17);

    json << "{\n"
           << "  \"schema_version\": " << summary.schema_version << ",\n"
           << "  \"simulation\": {\n"
           << "    \"seed\": " << summary.seed << ",\n"
           << "    \"requested_packets\": " << summary.requested_packets << ",\n"
           << "    \"payload_bytes\": " << summary.payload_bytes << ",\n"
           << "    \"fault_profile\": {\n"
           << "      \"loss_rate\": " << summary.profile.loss_rate << ",\n"
           << "      \"duplicate_rate\": " << summary.profile.duplicate_rate << ",\n"
           << "      \"corruption_rate\": " << summary.profile.corruption_rate << ",\n"
           << "      \"reorder_rate\": " << summary.profile.reorder_rate << ",\n"
           << "      \"loss_burst_enter_rate\": " << summary.profile.loss_burst_enter_rate << ",\n"
           << "      \"loss_burst_exit_rate\": " << summary.profile.loss_burst_exit_rate << ",\n"
           << "      \"loss_burst_rate\": " << summary.profile.loss_burst_rate << ",\n"
           << "      \"base_latency_ns\": " << summary.profile.base_latency.count() << ",\n"
           << "      \"jitter_ns\": " << summary.profile.jitter.count() << ",\n"
           << "      \"reorder_delay_ns\": " << summary.profile.reorder_delay.count() << ",\n"
           << "      \"bandwidth_bytes_per_second\": "
           << summary.profile.bandwidth_bytes_per_second << ",\n"
           << "      \"max_packet_bytes\": " << summary.profile.max_packet_bytes << ",\n"
           << "      \"max_pending_packets\": " << summary.profile.max_pending_packets << ",\n"
           << "      \"max_pending_bytes\": " << summary.profile.max_pending_bytes << "\n"
           << "    }\n"
           << "  },\n"
           << "  \"packets\": {\n"
           << "    \"submitted\": " << summary.stats.submitted << ",\n"
           << "    \"accepted\": " << summary.accepted_packets << ",\n"
           << "    \"rejected\": " << summary.stats.rejected << ",\n"
           << "    \"dropped\": " << summary.stats.dropped << ",\n"
           << "    \"burst_dropped\": " << summary.stats.burst_dropped << ",\n"
           << "    \"queue_dropped\": " << summary.stats.queue_dropped << ",\n"
           << "    \"duplicate_queue_dropped\": " << summary.stats.duplicate_queue_dropped << ",\n"
           << "    \"delivered\": " << summary.stats.delivered << ",\n"
           << "    \"duplicate_copies_scheduled\": " << summary.stats.duplicated << ",\n"
           << "    \"corrupted\": " << summary.stats.corrupted << ",\n"
           << "    \"loss_rate\": " << summary.loss_rate << ",\n"
           << "    \"bytes_submitted\": " << summary.stats.bytes_submitted << ",\n"
           << "    \"bytes_delivered\": " << summary.stats.bytes_delivered << ",\n"
           << "    \"peak_pending\": " << summary.stats.peak_pending << ",\n"
           << "    \"peak_pending_bytes\": " << summary.stats.peak_pending_bytes << "\n"
           << "  },\n"
           << "  \"latency\": {\n"
           << "    \"unit\": \"ns\",\n"
           << "    \"sample_count\": " << summary.latency.sample_count << ",\n";

    if (summary.latency.sample_count == 0U) {
        json << "    \"min_ns\": null,\n"
               << "    \"max_ns\": null,\n"
               << "    \"average_ns\": null,\n"
               << "    \"p50_ns\": null,\n"
               << "    \"p95_ns\": null,\n"
               << "    \"p99_ns\": null\n";
    } else {
        json << "    \"min_ns\": " << summary.latency.min_ns << ",\n"
               << "    \"max_ns\": " << summary.latency.max_ns << ",\n"
               << "    \"average_ns\": " << summary.latency.average_ns << ",\n"
               << "    \"p50_ns\": " << summary.latency.p50_ns << ",\n"
               << "    \"p95_ns\": " << summary.latency.p95_ns << ",\n"
               << "    \"p99_ns\": " << summary.latency.p99_ns << "\n";
    }

    json << "  }\n"
           << "}\n";
    const std::string serialized = json.str();
    output.write(serialized.data(),
                 static_cast<std::streamsize>(serialized.size()));
    if (!output) {
        throw std::runtime_error("failed while writing simulation summary JSON");
    }
}

void write_summary_json(const SimulationSummary& summary,
                        const std::filesystem::path& path) {
    validate_summary_for_json(summary);
    std::ofstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("cannot open summary output: " + path.string());
    }
    write_summary_json(summary, file);
}

} // namespace netchaos
