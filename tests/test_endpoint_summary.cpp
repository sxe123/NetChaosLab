#include "netchaos/endpoint_summary.hpp"
#include "test_framework.hpp"

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

NC_TEST(endpoint_network_summary_reports_aggregate_and_per_route_metrics) {
    netchaos::FaultProfile defaults;
    defaults.base_latency = netchaos::SimTime{0};
    netchaos::EndpointNetwork network{defaults, 23};

    netchaos::FaultProfile delivered_profile;
    delivered_profile.base_latency = netchaos::SimTime{10};
    netchaos::FaultProfile lost_profile;
    lost_profile.loss_rate = 1.0;
    lost_profile.base_latency = netchaos::SimTime{20};

    network.set_link_profile(1, 10, delivered_profile);
    network.set_link_profile(2, 20, lost_profile);

    netchaos::Packet delivered{1, 1, 10, 1, {std::byte{1}, std::byte{2}}};
    netchaos::Packet dropped{2, 2, 20, 1, {std::byte{3}}};
    NC_CHECK(network.send(std::move(delivered), netchaos::SimTime{0}));
    NC_CHECK(network.send(std::move(dropped), netchaos::SimTime{0}));

    const auto deliveries = network.receive_ready(netchaos::SimTime::max());
    const auto summary = netchaos::make_endpoint_network_summary(
        987, 2, network, deliveries);

    NC_CHECK(summary.schema_version == 1U);
    NC_CHECK(summary.seed == 987U);
    NC_CHECK(summary.requested_packets == 2U);
    NC_CHECK(summary.stats.submitted == 2U);
    NC_CHECK(summary.stats.dropped == 1U);
    NC_CHECK(summary.stats.burst_dropped == 0U);
    NC_CHECK(summary.stats.delivered == 1U);
    NC_CHECK(summary.stats.bytes_submitted == 3U);
    NC_CHECK(summary.stats.bytes_delivered == 2U);
    NC_CHECK(summary.accepted_packets == 2U);
    NC_CHECK(summary.loss_rate == 0.5);
    NC_CHECK(summary.latency.sample_count == 1U);
    NC_CHECK(summary.latency.min_ns == 10U);
    NC_CHECK(summary.routes.size() == 2U);
    NC_CHECK(summary.routes[0].source == 1U);
    NC_CHECK(summary.routes[0].destination == 10U);
    NC_CHECK(summary.routes[0].stats.delivered == 1U);
    NC_CHECK(summary.routes[0].latency.sample_count == 1U);
    NC_CHECK(summary.routes[1].source == 2U);
    NC_CHECK(summary.routes[1].destination == 20U);
    NC_CHECK(summary.routes[1].stats.dropped == 1U);
    NC_CHECK(summary.routes[1].stats.burst_dropped == 0U);
    NC_CHECK(summary.routes[1].latency.sample_count == 0U);

    std::ostringstream output;
    netchaos::write_endpoint_network_summary_json(summary, output);
    const std::string json = output.str();
    NC_CHECK(json.find("\"schema_version\":1") != std::string::npos);
    NC_CHECK(json.find("\"source\":1,\"destination\":10") != std::string::npos);
    NC_CHECK(json.find("\"source\":2,\"destination\":20") != std::string::npos);
    NC_CHECK(json.find("\"loss_rate\":0.5") != std::string::npos);
    NC_CHECK(json.find("\"min_ns\":null") != std::string::npos);
}

NC_TEST(endpoint_network_summary_rejects_incomplete_or_undrained_runs) {
    netchaos::EndpointNetwork network{netchaos::FaultProfile{}, 1};
    netchaos::Packet packet{1, 1, 2, 1, {std::byte{1}}};
    NC_CHECK(network.send(std::move(packet), netchaos::SimTime{0}));

    bool pending_rejected = false;
    try {
        (void)netchaos::make_endpoint_network_summary(
            1, 1, network, {});
    } catch (const std::invalid_argument&) {
        pending_rejected = true;
    }
    NC_CHECK(pending_rejected);

    const auto deliveries = network.receive_ready(netchaos::SimTime::max());
    bool requested_count_rejected = false;
    try {
        (void)netchaos::make_endpoint_network_summary(
            1, 2, network, deliveries);
    } catch (const std::invalid_argument&) {
        requested_count_rejected = true;
    }
    NC_CHECK(requested_count_rejected);
}

NC_TEST(endpoint_network_summary_writer_rejects_mutated_route_totals) {
    netchaos::EndpointNetwork network{netchaos::FaultProfile{}, 1};
    netchaos::Packet packet{1, 1, 2, 1, {}};
    NC_CHECK(network.send(std::move(packet), netchaos::SimTime{0}));
    const auto deliveries = network.receive_ready(netchaos::SimTime::max());
    auto summary = netchaos::make_endpoint_network_summary(
        1, 1, network, deliveries);
    NC_CHECK(summary.routes.size() == 1U);
    summary.routes.front().stats.delivered = 7U;

    bool threw = false;
    try {
        std::ostringstream output;
        netchaos::write_endpoint_network_summary_json(summary, output);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    NC_CHECK(threw);
}

namespace {

class EndpointCommaPunctuation : public std::numpunct<char> {
protected:
    char do_decimal_point() const override { return ','; }
    char do_thousands_sep() const override { return '_'; }
    std::string do_grouping() const override { return "\3"; }
};

} // namespace

NC_TEST(endpoint_summary_json_is_locale_independent_and_preserves_stream_state) {
    netchaos::EndpointNetwork network{netchaos::FaultProfile{}, 5};
    netchaos::FaultProfile profile;
    profile.loss_rate = 0.25;
    network.set_link_profile(1, 10, profile);

    const auto deliveries = network.receive_ready(netchaos::SimTime::max());
    const auto summary = netchaos::make_endpoint_network_summary(
        5U, 0U, network, deliveries);

    std::ostringstream output;
    const std::locale custom_locale(
        std::locale::classic(), new EndpointCommaPunctuation);
    output.imbue(custom_locale);
    output.setf(std::ios_base::hex, std::ios_base::basefield);
    output.fill('#');
    output.width(12);
    const auto original_flags = output.flags();

    netchaos::write_endpoint_network_summary_json(summary, output);
    const std::string json = output.str();

    NC_CHECK(json.find("\"loss_rate\":0.25") != std::string::npos);
    NC_CHECK(json.find("0,25") == std::string::npos);
    NC_CHECK(json.find("0x") == std::string::npos);
    NC_CHECK(output.getloc() == custom_locale);
    NC_CHECK(output.flags() == original_flags);
    NC_CHECK(output.fill() == '#');
    NC_CHECK(output.width() == 12);
}


NC_TEST(endpoint_network_summary_rejects_delivery_for_unknown_route) {
    netchaos::EndpointNetwork network{netchaos::FaultProfile{}, 1};
    netchaos::Packet packet{1, 1, 2, 1, {std::byte{0x11}}};
    NC_CHECK(network.send(std::move(packet), netchaos::SimTime{0}));

    auto deliveries = network.receive_ready(netchaos::SimTime::max());
    NC_CHECK(deliveries.size() == 1U);
    deliveries.front().packet.destination = 99U;

    bool threw = false;
    try {
        (void)netchaos::make_endpoint_network_summary(
            1U, 1U, network, deliveries);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    NC_CHECK(threw);
}

NC_TEST(endpoint_network_summary_path_writer_preserves_existing_file_on_invalid_summary) {
    netchaos::EndpointNetwork network{netchaos::FaultProfile{}, 1};
    const auto summary = netchaos::make_endpoint_network_summary(
        1U, 0U, network, {});
    auto invalid = summary;
    invalid.schema_version = 2U;

    const auto path = std::filesystem::temp_directory_path() /
        "netchaoslab-invalid-endpoint-summary.json";
    {
        std::ofstream initial(path, std::ios::binary);
        NC_CHECK(static_cast<bool>(initial));
        initial << "preserve this endpoint report";
        NC_CHECK(static_cast<bool>(initial));
    }

    bool threw = false;
    try {
        netchaos::write_endpoint_network_summary_json(invalid, path);
    } catch (const std::invalid_argument&) {
        threw = true;
    }

    std::ifstream input(path, std::ios::binary);
    const std::string contents{
        std::istreambuf_iterator<char>{input},
        std::istreambuf_iterator<char>{}};
    std::error_code error;
    (void)std::filesystem::remove(path, error);

    NC_CHECK(threw);
    NC_CHECK(contents == "preserve this endpoint report");
}

NC_TEST(endpoint_summary_writer_rejects_invalid_burst_profile_probability) {
    netchaos::EndpointNetwork network{netchaos::FaultProfile{}, 2};
    netchaos::FaultProfile route_profile;
    route_profile.loss_burst_exit_rate = 0.3;
    network.set_link_profile(1U, 2U, route_profile);
    const auto summary = netchaos::make_endpoint_network_summary(
        2U, 0U, network, {});

    auto invalid = summary;
    NC_CHECK(invalid.routes.size() == 1U);
    invalid.routes.front().profile.loss_burst_rate = 1.5;

    bool threw = false;
    try {
        std::ostringstream output;
        netchaos::write_endpoint_network_summary_json(invalid, output);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    NC_CHECK(threw);
}

NC_TEST(endpoint_summary_json_includes_route_burst_loss_profile_settings) {
    netchaos::EndpointNetwork network{netchaos::FaultProfile{}, 3U};
    netchaos::FaultProfile route_profile;
    route_profile.loss_burst_enter_rate = 0.2;
    route_profile.loss_burst_exit_rate = 0.4;
    route_profile.loss_burst_rate = 0.9;
    network.set_link_profile(7U, 8U, route_profile);

    const auto summary = netchaos::make_endpoint_network_summary(
        3U, 0U, network, {});
    std::ostringstream output;
    netchaos::write_endpoint_network_summary_json(summary, output);
    const std::string json = output.str();

    NC_CHECK(json.find("\"loss_burst_enter_rate\":0.2") != std::string::npos);
    NC_CHECK(json.find("\"loss_burst_exit_rate\":0.4") != std::string::npos);
    NC_CHECK(json.find("\"loss_burst_rate\":0.9") != std::string::npos);
}

NC_TEST(endpoint_summary_writer_rejects_invalid_burst_profile_probability) {
    netchaos::EndpointNetwork network{netchaos::FaultProfile{}, 2U};
    netchaos::FaultProfile route_profile;
    network.set_link_profile(1U, 2U, route_profile);
    auto summary = netchaos::make_endpoint_network_summary(2U, 0U, network, {});
    summary.routes.front().profile.loss_burst_rate = 1.5;

    bool threw = false;
    try {
        std::ostringstream output;
        netchaos::write_endpoint_network_summary_json(summary, output);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    NC_CHECK(threw);
}

NC_TEST(endpoint_summary_aggregates_burst_drop_counts_across_routes) {
    netchaos::EndpointNetwork network{netchaos::FaultProfile{}, 11U};
    netchaos::FaultProfile burst;
    burst.loss_burst_enter_rate = 1.0;
    burst.loss_burst_exit_rate = 0.0;
    burst.loss_burst_rate = 1.0;
    network.set_link_profile(1U, 2U, burst);

    for (std::uint64_t id = 1U; id <= 3U; ++id) {
        netchaos::Packet packet{id, 1U, 2U,
                                static_cast<std::uint32_t>(id), {}};
        NC_CHECK(network.send(std::move(packet), netchaos::SimTime{
            static_cast<std::int64_t>(id)}));
    }
    const auto deliveries = network.receive_ready(netchaos::SimTime::max());
    const auto summary = netchaos::make_endpoint_network_summary(
        11U, 3U, network, deliveries);

    NC_CHECK(summary.stats.dropped == 3U);
    NC_CHECK(summary.stats.burst_dropped == 3U);
    NC_CHECK(summary.routes.size() == 1U);
    NC_CHECK(summary.routes.front().stats.burst_dropped == 3U);
}

NC_TEST(endpoint_summary_json_reports_aggregate_and_route_burst_drop_counters) {
    netchaos::EndpointNetwork network{netchaos::FaultProfile{}, 11U};
    netchaos::FaultProfile profile;
    profile.loss_burst_enter_rate = 1.0;
    profile.loss_burst_exit_rate = 0.0;
    profile.loss_burst_rate = 1.0;
    network.set_link_profile(4U, 5U, profile);

    for (std::uint64_t id = 1U; id <= 2U; ++id) {
        netchaos::Packet packet{id, 4U, 5U,
                                static_cast<std::uint32_t>(id), {}};
        NC_CHECK(network.send(std::move(packet), netchaos::SimTime{
            static_cast<std::int64_t>(id)}));
    }
    const auto deliveries = network.receive_ready(netchaos::SimTime::max());
    const auto summary = netchaos::make_endpoint_network_summary(
        11U, 2U, network, deliveries);
    std::ostringstream output;
    netchaos::write_endpoint_network_summary_json(summary, output);
    const std::string json = output.str();

    NC_CHECK(json.find("\"burst_dropped\":2") != std::string::npos);
}

NC_TEST(endpoint_summary_aggregates_queue_drop_counters_and_keeps_loss_rate_packet_based) {
    netchaos::FaultProfile defaults;
    defaults.base_latency = netchaos::SimTime{0};
    defaults.jitter = netchaos::SimTime{0};
    defaults.reorder_delay = netchaos::SimTime{0};
    netchaos::EndpointNetwork network{defaults, 77U};

    netchaos::FaultProfile route_profile = defaults;
    route_profile.duplicate_rate = 1.0;
    route_profile.max_pending_packets = 1U;
    network.set_link_profile(1U, 2U, route_profile);

    netchaos::Packet packet{1U, 1U, 2U, 1U, {}};
    NC_CHECK(network.send(std::move(packet), netchaos::SimTime{0}));
    const auto deliveries = network.receive_ready(netchaos::SimTime::max());
    const auto summary = netchaos::make_endpoint_network_summary(
        77U, 1U, network, deliveries);

    NC_CHECK(summary.stats.dropped == 0U);
    NC_CHECK(summary.stats.duplicated == 0U);
    NC_CHECK(summary.stats.queue_dropped == 1U);
    NC_CHECK(summary.stats.duplicate_queue_dropped == 1U);
    NC_CHECK(summary.routes.size() == 1U);
    NC_CHECK(summary.routes.front().stats.queue_dropped == 1U);
    NC_CHECK(summary.loss_rate == 0.0);

    std::ostringstream output;
    netchaos::write_endpoint_network_summary_json(summary, output);
    const std::string json = output.str();
    NC_CHECK(json.find("\"max_pending_packets\":1") != std::string::npos);
    NC_CHECK(json.find("\"queue_dropped\":1") != std::string::npos);
    NC_CHECK(json.find("\"duplicate_queue_dropped\":1") != std::string::npos);
}

NC_TEST(endpoint_summary_json_reports_route_byte_capacity_and_peak_queue_bytes) {
    netchaos::FaultProfile defaults;
    defaults.base_latency = netchaos::SimTime{0};
    defaults.jitter = netchaos::SimTime{0};
    defaults.reorder_delay = netchaos::SimTime{0};
    netchaos::EndpointNetwork network{defaults, 78U};
    netchaos::FaultProfile bounded = defaults;
    bounded.max_pending_bytes = 12U;
    network.set_link_profile(1U, 2U, bounded);

    netchaos::Packet packet{
        1U, 1U, 2U, 1U,
        {std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}}
    };
    NC_CHECK(network.send(std::move(packet), netchaos::SimTime{0}));
    NC_CHECK(network.pending_bytes() == 4U);
    const auto deliveries = network.receive_ready(netchaos::SimTime::max());
    const auto summary = netchaos::make_endpoint_network_summary(
        78U, 1U, network, deliveries);

    NC_CHECK(summary.stats.peak_pending_bytes == 4U);
    NC_CHECK(summary.routes.front().stats.peak_pending_bytes == 4U);
    std::ostringstream output;
    netchaos::write_endpoint_network_summary_json(summary, output);
    const std::string json = output.str();
    NC_CHECK(json.find("\"max_pending_bytes\":12") != std::string::npos);
    NC_CHECK(json.find("\"peak_pending_bytes\":4") != std::string::npos);
}

NC_TEST(endpoint_summary_rejects_route_peak_byte_usage_above_route_capacity) {
    netchaos::FaultProfile defaults;
    defaults.base_latency = netchaos::SimTime{0};
    defaults.jitter = netchaos::SimTime{0};
    defaults.reorder_delay = netchaos::SimTime{0};
    netchaos::EndpointNetwork network{defaults, 79U};
    netchaos::FaultProfile bounded = defaults;
    bounded.max_pending_bytes = 4U;
    network.set_link_profile(1U, 2U, bounded);

    netchaos::Packet packet{
        1U, 1U, 2U, 1U,
        {std::byte{1}, std::byte{2}}
    };
    NC_CHECK(network.send(std::move(packet), netchaos::SimTime{0}));
    const auto deliveries = network.receive_ready(netchaos::SimTime::max());
    auto summary = netchaos::make_endpoint_network_summary(
        79U, 1U, network, deliveries);
    summary.stats.peak_pending_bytes = 5U;
    summary.routes.front().stats.peak_pending_bytes = 5U;

    bool threw = false;
    try {
        std::ostringstream output;
        netchaos::write_endpoint_network_summary_json(summary, output);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    NC_CHECK(threw);
}
