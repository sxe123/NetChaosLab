#include "netchaos/endpoint_summary.hpp"
#include "test_framework.hpp"

#include <sstream>
#include <stdexcept>
#include <string>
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
