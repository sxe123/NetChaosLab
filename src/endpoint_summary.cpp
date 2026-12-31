#include "netchaos/endpoint_summary.hpp"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <map>
#include <ostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace netchaos {
namespace {

using LinkKey = std::pair<EndpointId, EndpointId>;

bool valid_probability(double value) noexcept {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

void validate_profile(const FaultProfile& profile) {
    if (!valid_probability(profile.loss_rate) ||
        !valid_probability(profile.duplicate_rate) ||
        !valid_probability(profile.corruption_rate) ||
        !valid_probability(profile.reorder_rate) ||
        !valid_probability(profile.loss_burst_enter_rate) ||
        !valid_probability(profile.loss_burst_exit_rate) ||
        !valid_probability(profile.loss_burst_rate)) {
        throw std::invalid_argument(
            "endpoint summary contains an invalid fault probability");
    }
    if (profile.base_latency < SimTime::zero() ||
        profile.jitter < SimTime::zero() ||
        profile.reorder_delay < SimTime::zero() ||
        profile.max_packet_bytes == 0U) {
        throw std::invalid_argument(
            "endpoint summary contains an invalid duration or packet limit");
    }
}

std::uint64_t add_saturated(std::uint64_t left,
                            std::uint64_t right) noexcept {
    const auto maximum = std::numeric_limits<std::uint64_t>::max();
    return right > maximum - left ? maximum : left + right;
}

std::uint64_t expected_deliveries(const NetworkStats& stats) {
    if (stats.rejected > stats.submitted) {
        throw std::invalid_argument(
            "rejected packet count exceeds submitted packet count");
    }
    const std::uint64_t accepted = stats.submitted - stats.rejected;
    if (stats.dropped > accepted) {
        throw std::invalid_argument(
            "dropped packet count exceeds accepted packet count");
    }
    if (stats.burst_dropped > stats.dropped) {
        throw std::invalid_argument(
            "burst-dropped count exceeds total dropped packets");
    }
    if (stats.queue_dropped < stats.duplicate_queue_dropped ||
        stats.queue_dropped - stats.duplicate_queue_dropped > stats.dropped) {
        throw std::invalid_argument(
            "queue-drop counters are inconsistent");
    }
    const std::uint64_t surviving = accepted - stats.dropped;
    if (stats.duplicated > surviving) {
        throw std::invalid_argument(
            "duplicate count exceeds surviving original packets");
    }
    if (stats.corrupted > surviving) {
        throw std::invalid_argument(
            "corrupted packet count exceeds surviving originals");
    }
    return add_saturated(surviving, stats.duplicated);
}

std::uint64_t latency_ns(const Delivery& delivery) {
    if (delivery.delivered_at < delivery.sent_at) {
        throw std::invalid_argument(
            "delivery timestamp cannot precede its send timestamp");
    }
    return static_cast<std::uint64_t>(delivery.delivered_at.count()) -
           static_cast<std::uint64_t>(delivery.sent_at.count());
}

std::size_t nearest_rank_index(std::size_t count,
                               std::size_t percentile) noexcept {
    const std::size_t whole = (count / 100U) * percentile;
    const std::size_t remainder =
        ((count % 100U) * percentile + 99U) / 100U;
    const std::size_t rank = whole + remainder;
    return rank == 0U ? 0U : rank - 1U;
}

LatencySummary build_latency_summary(
    const std::vector<std::uint64_t>& samples) {
    LatencySummary latency;
    latency.sample_count = static_cast<std::uint64_t>(samples.size());
    if (samples.empty()) {
        return latency;
    }

    std::vector<std::uint64_t> sorted = samples;
    std::sort(sorted.begin(), sorted.end());
    long double total = 0.0L;
    for (const auto value : sorted) {
        total += static_cast<long double>(value);
    }

    latency.min_ns = sorted.front();
    latency.max_ns = sorted.back();
    latency.average_ns =
        static_cast<double>(total / static_cast<long double>(sorted.size()));
    latency.p50_ns = sorted[nearest_rank_index(sorted.size(), 50U)];
    latency.p95_ns = sorted[nearest_rank_index(sorted.size(), 95U)];
    latency.p99_ns = sorted[nearest_rank_index(sorted.size(), 99U)];
    return latency;
}

void validate_latency(const LatencySummary& latency) {
    if (latency.sample_count == 0U) {
        if (latency.min_ns != 0U || latency.max_ns != 0U ||
            latency.average_ns != 0.0 || latency.p50_ns != 0U ||
            latency.p95_ns != 0U || latency.p99_ns != 0U) {
            throw std::invalid_argument(
                "empty endpoint latency summary must use zero internal values");
        }
        return;
    }

    if (!std::isfinite(latency.average_ns) ||
        latency.min_ns > latency.p50_ns ||
        latency.p50_ns > latency.p95_ns ||
        latency.p95_ns > latency.p99_ns ||
        latency.p99_ns > latency.max_ns ||
        latency.average_ns < static_cast<double>(latency.min_ns) ||
        latency.average_ns > static_cast<double>(latency.max_ns)) {
        throw std::invalid_argument(
            "endpoint latency summary contains inconsistent values");
    }
}

void add_route_stats(NetworkStats& total,
                     const NetworkStats& route) noexcept {
    total.submitted = add_saturated(total.submitted, route.submitted);
    total.rejected = add_saturated(total.rejected, route.rejected);
    total.dropped = add_saturated(total.dropped, route.dropped);
    total.burst_dropped = add_saturated(total.burst_dropped, route.burst_dropped);
    total.queue_dropped = add_saturated(total.queue_dropped, route.queue_dropped);
    total.duplicate_queue_dropped = add_saturated(
        total.duplicate_queue_dropped, route.duplicate_queue_dropped);
    total.duplicated = add_saturated(total.duplicated, route.duplicated);
    total.corrupted = add_saturated(total.corrupted, route.corrupted);
    total.delivered = add_saturated(total.delivered, route.delivered);
    total.bytes_submitted =
        add_saturated(total.bytes_submitted, route.bytes_submitted);
    total.bytes_delivered =
        add_saturated(total.bytes_delivered, route.bytes_delivered);
}

bool same_aggregate_counters(const NetworkStats& left,
                             const NetworkStats& right) noexcept {
    return left.submitted == right.submitted &&
           left.rejected == right.rejected &&
           left.dropped == right.dropped &&
           left.burst_dropped == right.burst_dropped &&
           left.queue_dropped == right.queue_dropped &&
           left.duplicate_queue_dropped == right.duplicate_queue_dropped &&
           left.duplicated == right.duplicated &&
           left.corrupted == right.corrupted &&
           left.delivered == right.delivered &&
           left.bytes_submitted == right.bytes_submitted &&
           left.bytes_delivered == right.bytes_delivered;
}

void validate_route_summary(const EndpointRouteSummary& route) {
    validate_profile(route.profile);
    const std::uint64_t expected = expected_deliveries(route.stats);
    const std::uint64_t accepted =
        route.stats.submitted - route.stats.rejected;
    const double expected_loss =
        accepted == 0U
            ? 0.0
            : static_cast<double>(route.stats.dropped) /
                  static_cast<double>(accepted);

    if ((route.profile.max_pending_packets != 0U &&
         route.stats.peak_pending > route.profile.max_pending_packets) ||
        (route.profile.max_pending_bytes != 0U &&
         route.stats.peak_pending_bytes > route.profile.max_pending_bytes)) {
        throw std::invalid_argument(
            "endpoint route peak queue usage exceeds its configured capacity");
    }

    if (route.stats.delivered != expected ||
        route.accepted_packets != accepted ||
        route.latency.sample_count != route.stats.delivered ||
        !std::isfinite(route.loss_rate) ||
        route.loss_rate != expected_loss) {
        throw std::invalid_argument(
            "endpoint route summary counters are inconsistent");
    }
    validate_latency(route.latency);
}

void validate_endpoint_summary(const EndpointNetworkSummary& summary) {
    if (summary.schema_version != 1U) {
        throw std::invalid_argument(
            "unsupported endpoint summary schema version");
    }
    if (summary.requested_packets != summary.stats.submitted) {
        throw std::invalid_argument(
            "endpoint summary requested count does not match submitted count");
    }
    const std::uint64_t expected = expected_deliveries(summary.stats);
    const std::uint64_t accepted =
        summary.stats.submitted - summary.stats.rejected;
    const double expected_loss =
        accepted == 0U
            ? 0.0
            : static_cast<double>(summary.stats.dropped) /
                  static_cast<double>(accepted);

    if (summary.stats.delivered != expected ||
        summary.accepted_packets != accepted ||
        summary.latency.sample_count != summary.stats.delivered ||
        !std::isfinite(summary.loss_rate) ||
        summary.loss_rate != expected_loss) {
        throw std::invalid_argument(
            "endpoint network summary counters are inconsistent");
    }
    validate_latency(summary.latency);

    NetworkStats route_totals;
    bool first_route = true;
    LinkKey previous{};
    for (const auto& route : summary.routes) {
        validate_route_summary(route);
        const LinkKey key{route.source, route.destination};
        if (!first_route && !(previous < key)) {
            throw std::invalid_argument(
                "endpoint summary routes must be unique and sorted");
        }
        first_route = false;
        previous = key;
        if (route.stats.peak_pending > summary.stats.peak_pending ||
            route.stats.peak_pending_bytes > summary.stats.peak_pending_bytes) {
            throw std::invalid_argument(
                "route peak pending count exceeds network peak pending count");
        }
        add_route_stats(route_totals, route.stats);
    }

    if (!same_aggregate_counters(route_totals, summary.stats)) {
        throw std::invalid_argument(
            "endpoint route counters do not add up to network totals");
    }
}

void write_profile_json(std::ostream& output,
                        const FaultProfile& profile) {
    output << "{"
           << "\"loss_rate\":" << profile.loss_rate << ","
           << "\"duplicate_rate\":" << profile.duplicate_rate << ","
           << "\"corruption_rate\":" << profile.corruption_rate << ","
           << "\"reorder_rate\":" << profile.reorder_rate << ","
           << "\"loss_burst_enter_rate\":" << profile.loss_burst_enter_rate << ","
           << "\"loss_burst_exit_rate\":" << profile.loss_burst_exit_rate << ","
           << "\"loss_burst_rate\":" << profile.loss_burst_rate << ","
           << "\"base_latency_ns\":" << profile.base_latency.count() << ","
           << "\"jitter_ns\":" << profile.jitter.count() << ","
           << "\"reorder_delay_ns\":" << profile.reorder_delay.count() << ","
           << "\"bandwidth_bytes_per_second\":"
           << profile.bandwidth_bytes_per_second << ","
           << "\"max_packet_bytes\":" << profile.max_packet_bytes << ","
           << "\"max_pending_packets\":" << profile.max_pending_packets << ","
           << "\"max_pending_bytes\":" << profile.max_pending_bytes
           << "}";
}

void write_packet_stats_json(std::ostream& output,
                             const NetworkStats& stats,
                             std::uint64_t accepted_packets,
                             double loss_rate) {
    output << "{"
           << "\"submitted\":" << stats.submitted << ","
           << "\"accepted\":" << accepted_packets << ","
           << "\"rejected\":" << stats.rejected << ","
           << "\"dropped\":" << stats.dropped << ","
           << "\"burst_dropped\":" << stats.burst_dropped << ","
           << "\"queue_dropped\":" << stats.queue_dropped << ","
           << "\"duplicate_queue_dropped\":" << stats.duplicate_queue_dropped << ","
           << "\"delivered\":" << stats.delivered << ","
           << "\"duplicate_copies_scheduled\":" << stats.duplicated << ","
           << "\"corrupted\":" << stats.corrupted << ","
           << "\"loss_rate\":" << loss_rate << ","
           << "\"bytes_submitted\":" << stats.bytes_submitted << ","
           << "\"bytes_delivered\":" << stats.bytes_delivered << ","
           << "\"peak_pending\":" << stats.peak_pending << ","
           << "\"peak_pending_bytes\":" << stats.peak_pending_bytes
           << "}";
}

void write_latency_json(std::ostream& output,
                        const LatencySummary& latency) {
    output << "{\"unit\":\"ns\","
           << "\"sample_count\":" << latency.sample_count << ",";
    if (latency.sample_count == 0U) {
        output << "\"min_ns\":null,"
               << "\"max_ns\":null,"
               << "\"average_ns\":null,"
               << "\"p50_ns\":null,"
               << "\"p95_ns\":null,"
               << "\"p99_ns\":null}";
    } else {
        output << "\"min_ns\":" << latency.min_ns << ","
               << "\"max_ns\":" << latency.max_ns << ","
               << "\"average_ns\":" << latency.average_ns << ","
               << "\"p50_ns\":" << latency.p50_ns << ","
               << "\"p95_ns\":" << latency.p95_ns << ","
               << "\"p99_ns\":" << latency.p99_ns << "}";
    }
}

} // namespace

EndpointNetworkSummary make_endpoint_network_summary(
    std::uint64_t seed,
    std::uint64_t requested_packets,
    const EndpointNetwork& network,
    const std::vector<Delivery>& deliveries) {
    EndpointNetworkSummary summary;
    summary.seed = seed;
    summary.requested_packets = requested_packets;
    summary.stats = network.stats();

    if (network.pending() != 0U) {
        throw std::invalid_argument(
            "endpoint network summary requires all deliveries to be drained");
    }
    if (summary.stats.submitted != requested_packets) {
        throw std::invalid_argument(
            "requested packet count does not match endpoint network submissions");
    }
    if (deliveries.size() != summary.stats.delivered) {
        throw std::invalid_argument(
            "delivery list does not match endpoint network delivery count");
    }

    const auto snapshots = network.link_snapshots();
    std::map<LinkKey, const EndpointLinkSnapshot*> routes;
    std::map<LinkKey, std::vector<std::uint64_t>> route_latencies;
    std::map<LinkKey, std::uint64_t> route_delivered_bytes;

    for (const auto& snapshot : snapshots) {
        const LinkKey key{snapshot.source, snapshot.destination};
        if (!routes.emplace(key, &snapshot).second) {
            throw std::invalid_argument(
                "endpoint network returned a duplicate route snapshot");
        }
        validate_profile(snapshot.profile);
        (void)expected_deliveries(snapshot.stats);
        route_latencies.emplace(key, std::vector<std::uint64_t>{});
        route_delivered_bytes.emplace(key, 0U);
    }

    std::vector<std::uint64_t> aggregate_latencies;
    aggregate_latencies.reserve(deliveries.size());
    std::uint64_t delivered_bytes = 0U;

    for (std::size_t i = 0U; i < deliveries.size(); ++i) {
        const auto& delivery = deliveries[i];
        if (i != 0U && deliveries[i - 1U].delivered_at >
                           delivery.delivered_at) {
            throw std::invalid_argument(
                "endpoint deliveries are not sorted by delivery time");
        }

        const LinkKey key{
            delivery.packet.source, delivery.packet.destination};
        const auto route = routes.find(key);
        if (route == routes.end()) {
            throw std::invalid_argument(
                "delivery references an unknown endpoint route");
        }
        if (delivery.packet.payload.size() >
            route->second->profile.max_packet_bytes) {
            throw std::invalid_argument(
                "delivered packet exceeds its route maximum packet size");
        }

        const std::uint64_t latency = latency_ns(delivery);
        aggregate_latencies.push_back(latency);
        route_latencies[key].push_back(latency);

        const std::uint64_t bytes =
            static_cast<std::uint64_t>(delivery.packet.payload.size());
        delivered_bytes = add_saturated(delivered_bytes, bytes);
        route_delivered_bytes[key] =
            add_saturated(route_delivered_bytes[key], bytes);
    }

    if (delivered_bytes != summary.stats.bytes_delivered) {
        throw std::invalid_argument(
            "endpoint delivered byte count does not match delivery list");
    }

    summary.accepted_packets =
        summary.stats.submitted - summary.stats.rejected;
    summary.loss_rate =
        summary.accepted_packets == 0U
            ? 0.0
            : static_cast<double>(summary.stats.dropped) /
                  static_cast<double>(summary.accepted_packets);
    summary.latency = build_latency_summary(aggregate_latencies);

    NetworkStats route_totals;
    summary.routes.reserve(snapshots.size());
    for (const auto& snapshot : snapshots) {
        const LinkKey key{snapshot.source, snapshot.destination};
        const auto& latencies = route_latencies.at(key);
        if (latencies.size() != snapshot.stats.delivered ||
            route_delivered_bytes.at(key) != snapshot.stats.bytes_delivered) {
            throw std::invalid_argument(
                "route delivery samples do not match route statistics");
        }

        EndpointRouteSummary route;
        route.source = snapshot.source;
        route.destination = snapshot.destination;
        route.profile = snapshot.profile;
        route.stats = snapshot.stats;
        route.accepted_packets =
            route.stats.submitted - route.stats.rejected;
        route.loss_rate =
            route.accepted_packets == 0U
                ? 0.0
                : static_cast<double>(route.stats.dropped) /
                      static_cast<double>(route.accepted_packets);
        route.latency = build_latency_summary(latencies);
        validate_route_summary(route);
        add_route_stats(route_totals, route.stats);
        summary.routes.push_back(std::move(route));
    }

    if (!same_aggregate_counters(route_totals, summary.stats)) {
        throw std::invalid_argument(
            "endpoint route counters do not add up to network totals");
    }
    (void)expected_deliveries(summary.stats);
    validate_endpoint_summary(summary);
    return summary;
}

void write_endpoint_network_summary_json(
    const EndpointNetworkSummary& summary,
    std::ostream& output) {
    validate_endpoint_summary(summary);

    std::ostringstream json;
    json.imbue(std::locale::classic());
    json << std::setprecision(17);

    json << "{"
         << "\"schema_version\":" << summary.schema_version << ","
         << "\"simulation\":{"
         << "\"seed\":" << summary.seed << ","
         << "\"requested_packets\":" << summary.requested_packets
         << "},"
         << "\"packets\":";
    write_packet_stats_json(
        json, summary.stats, summary.accepted_packets, summary.loss_rate);
    json << ",\"latency\":";
    write_latency_json(json, summary.latency);
    json << ",\"routes\":[";

    for (std::size_t i = 0U; i < summary.routes.size(); ++i) {
        const auto& route = summary.routes[i];
        if (i != 0U) {
            json << ",";
        }
        json << "{"
             << "\"source\":" << route.source << ","
             << "\"destination\":" << route.destination
             << ",\"fault_profile\":";
        write_profile_json(json, route.profile);
        json << ",\"packets\":";
        write_packet_stats_json(
            json, route.stats, route.accepted_packets, route.loss_rate);
        json << ",\"latency\":";
        write_latency_json(json, route.latency);
        json << "}";
    }

    json << "]}";
    const std::string serialized = json.str();
    output.write(serialized.data(),
                 static_cast<std::streamsize>(serialized.size()));
    if (!output) {
        throw std::runtime_error(
            "failed while writing endpoint network summary JSON");
    }
}

void write_endpoint_network_summary_json(
    const EndpointNetworkSummary& summary,
    const std::filesystem::path& path) {
    validate_endpoint_summary(summary);
    std::ofstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error(
            "cannot open endpoint summary output: " + path.string());
    }
    write_endpoint_network_summary_json(summary, file);
}

} // namespace netchaos
