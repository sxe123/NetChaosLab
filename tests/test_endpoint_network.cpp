#include "netchaos/endpoint_network.hpp"
#include "test_framework.hpp"

#include <chrono>
#include <stdexcept>
#include <utility>
#include <vector>

NC_TEST(endpoint_network_applies_distinct_directed_link_latencies) {
    netchaos::EndpointNetwork network{netchaos::FaultProfile{}, 123};

    netchaos::FaultProfile fast;
    fast.base_latency = std::chrono::milliseconds{5};
    netchaos::FaultProfile slow;
    slow.base_latency = std::chrono::milliseconds{20};

    network.set_link_profile(1, 2, fast);
    network.set_link_profile(1, 3, slow);

    netchaos::Packet to_fast{1, 1, 2, 1, {std::byte{0x11}}};
    netchaos::Packet to_slow{2, 1, 3, 2, {std::byte{0x22}}};
    NC_CHECK(network.send(std::move(to_fast), netchaos::SimTime{0}));
    NC_CHECK(network.send(std::move(to_slow), netchaos::SimTime{0}));

    const auto first = network.receive_ready(std::chrono::milliseconds{5});
    NC_CHECK(first.size() == 1);
    NC_CHECK(first.front().packet.destination == 2);
    NC_CHECK(network.pending() == 1);
    NC_CHECK(network.stats().peak_pending == 2);

    const auto second = network.receive_ready(std::chrono::milliseconds{20});
    NC_CHECK(second.size() == 1);
    NC_CHECK(second.front().packet.destination == 3);
    NC_CHECK(network.pending() == 0);
}

NC_TEST(endpoint_network_profiles_are_directional) {
    netchaos::EndpointNetwork network{netchaos::FaultProfile{}, 7};

    netchaos::FaultProfile outbound;
    outbound.base_latency = std::chrono::milliseconds{4};
    netchaos::FaultProfile inbound;
    inbound.base_latency = std::chrono::milliseconds{40};

    network.set_link_profile(10, 20, outbound);
    network.set_link_profile(20, 10, inbound);

    netchaos::Packet a_to_b{1, 10, 20, 1, {std::byte{1}}};
    netchaos::Packet b_to_a{2, 20, 10, 1, {std::byte{2}}};
    NC_CHECK(network.send(std::move(a_to_b), netchaos::SimTime{0}));
    NC_CHECK(network.send(std::move(b_to_a), netchaos::SimTime{0}));

    const auto early = network.receive_ready(std::chrono::milliseconds{4});
    NC_CHECK(early.size() == 1);
    NC_CHECK(early.front().packet.source == 10);
    NC_CHECK(early.front().packet.destination == 20);

    const auto late = network.receive_ready(std::chrono::milliseconds{40});
    NC_CHECK(late.size() == 1);
    NC_CHECK(late.front().packet.source == 20);
    NC_CHECK(late.front().packet.destination == 10);
}

NC_TEST(endpoint_network_unconfigured_links_use_the_default_profile) {
    netchaos::FaultProfile defaults;
    defaults.base_latency = std::chrono::milliseconds{12};
    netchaos::EndpointNetwork network{defaults, 9};

    netchaos::Packet packet{1, 4, 5, 1, {std::byte{5}}};
    NC_CHECK(network.send(std::move(packet), netchaos::SimTime{0}));
    NC_CHECK(network.receive_ready(std::chrono::milliseconds{11}).empty());
    NC_CHECK(network.receive_ready(std::chrono::milliseconds{12}).size() == 1);
}

NC_TEST(endpoint_network_aggregates_per_link_statistics) {
    netchaos::EndpointNetwork network{netchaos::FaultProfile{}, 42};

    netchaos::FaultProfile lossy;
    lossy.loss_rate = 1.0;
    network.set_link_profile(1, 2, lossy);

    netchaos::FaultProfile bounded;
    bounded.max_packet_bytes = 1;
    network.set_link_profile(1, 3, bounded);

    netchaos::Packet dropped{1, 1, 2, 1, {std::byte{1}}};
    netchaos::Packet rejected{2, 1, 3, 1, {std::byte{1}, std::byte{2}}};
    NC_CHECK(network.send(std::move(dropped), netchaos::SimTime{0}));
    NC_CHECK(!network.send(std::move(rejected), netchaos::SimTime{0}));

    const auto stats = network.stats();
    NC_CHECK(stats.submitted == 2);
    NC_CHECK(stats.dropped == 1);
    NC_CHECK(stats.rejected == 1);
    NC_CHECK(stats.delivered == 0);
    NC_CHECK(stats.peak_pending == 0);
    NC_CHECK(network.link_stats(1, 2) != nullptr);
    NC_CHECK(network.link_stats(1, 2)->dropped == 1);
    NC_CHECK(network.link_stats(1, 3)->rejected == 1);
}

NC_TEST(endpoint_network_keeps_trace_sink_for_new_links) {
    netchaos::EndpointNetwork network{netchaos::FaultProfile{}, 77};
    std::vector<netchaos::TraceEvent> events;
    network.set_trace_sink([&events](const netchaos::TraceEvent& event) {
        events.push_back(event);
    });

    netchaos::Packet packet{9, 7, 8, 1, {std::byte{0x80}}};
    NC_CHECK(network.send(std::move(packet), netchaos::SimTime{0}));
    NC_CHECK(!events.empty());
    NC_CHECK(events.front().kind == netchaos::TraceKind::submitted);
    NC_CHECK(events.front().source == 7);
    NC_CHECK(events.front().destination == 8);
}

NC_TEST(endpoint_network_rejects_profile_changes_after_traffic_starts) {
    netchaos::EndpointNetwork network{netchaos::FaultProfile{}, 1};
    netchaos::Packet packet{1, 1, 2, 1, {std::byte{1}}};
    NC_CHECK(network.send(std::move(packet), netchaos::SimTime{0}));

    bool threw = false;
    try {
        network.set_link_profile(1, 2, netchaos::FaultProfile{});
    } catch (const std::logic_error&) {
        threw = true;
    }
    NC_CHECK(threw);
}

NC_TEST(endpoint_network_resets_links_and_counters) {
    netchaos::EndpointNetwork network{netchaos::FaultProfile{}, 1};
    netchaos::Packet packet{1, 1, 2, 1, {std::byte{1}}};
    NC_CHECK(network.send(std::move(packet), netchaos::SimTime{0}));
    NC_CHECK(network.pending() == 1);

    netchaos::FaultProfile next_default;
    next_default.base_latency = std::chrono::milliseconds{3};
    network.reset(next_default, 2);

    NC_CHECK(network.pending() == 0);
    NC_CHECK(network.pending_bytes() == 0U);
    NC_CHECK(network.stats().peak_pending_bytes == 0U);
    NC_CHECK(network.stats().submitted == 0);
    NC_CHECK(network.link_stats(1, 2) == nullptr);

    netchaos::Packet next_packet{2, 1, 2, 2, {std::byte{2}}};
    NC_CHECK(network.send(std::move(next_packet), netchaos::SimTime{0}));
    NC_CHECK(network.receive_ready(std::chrono::milliseconds{3}).size() == 1);
}


NC_TEST(endpoint_network_orders_merged_deliveries_by_virtual_time) {
    netchaos::EndpointNetwork network{netchaos::FaultProfile{}, 99};

    netchaos::FaultProfile later;
    later.base_latency = std::chrono::milliseconds{10};
    netchaos::FaultProfile earlier;
    earlier.base_latency = std::chrono::milliseconds{2};

    // The slower route sorts first by endpoint ID, but its delivery must not
    // appear before the faster route in the merged result.
    network.set_link_profile(1, 20, later);
    network.set_link_profile(2, 20, earlier);

    netchaos::Packet slow_packet{1, 1, 20, 1, {std::byte{1}}};
    netchaos::Packet fast_packet{2, 2, 20, 1, {std::byte{2}}};
    NC_CHECK(network.send(std::move(slow_packet), netchaos::SimTime{0}));
    NC_CHECK(network.send(std::move(fast_packet), netchaos::SimTime{0}));

    const auto deliveries = network.receive_ready(std::chrono::milliseconds{10});
    NC_CHECK(deliveries.size() == 2);
    NC_CHECK(deliveries[0].packet.source == 2);
    NC_CHECK(deliveries[1].packet.source == 1);
    NC_CHECK(deliveries[0].delivered_at < deliveries[1].delivered_at);
}

NC_TEST(endpoint_network_route_rng_streams_do_not_depend_on_other_routes) {
    netchaos::FaultProfile profile;
    profile.loss_rate = 0.35;
    netchaos::EndpointNetwork first{profile, 0xAABBCCDDULL};
    netchaos::EndpointNetwork second{profile, 0xAABBCCDDULL};

    for (std::uint64_t i = 0; i < 500; ++i) {
        netchaos::Packet first_route{i + 1, 10, 20,
                                     static_cast<std::uint32_t>(i), {std::byte{1}}};
        netchaos::Packet other_route{i + 1, 10, 30,
                                     static_cast<std::uint32_t>(i), {std::byte{2}}};
        (void)first.send(first_route, netchaos::SimTime{0});
        (void)first.send(other_route, netchaos::SimTime{0});

        netchaos::Packet reversed_other{i + 1, 10, 30,
                                        static_cast<std::uint32_t>(i), {std::byte{2}}};
        netchaos::Packet reversed_first{i + 1, 10, 20,
                                        static_cast<std::uint32_t>(i), {std::byte{1}}};
        (void)second.send(std::move(reversed_other), netchaos::SimTime{0});
        (void)second.send(std::move(reversed_first), netchaos::SimTime{0});
    }

    (void)first.receive_ready(netchaos::SimTime::max());
    (void)second.receive_ready(netchaos::SimTime::max());

    NC_CHECK(first.link_stats(10, 20)->dropped ==
             second.link_stats(10, 20)->dropped);
    NC_CHECK(first.link_stats(10, 20)->delivered ==
             second.link_stats(10, 20)->delivered);
    NC_CHECK(first.link_stats(10, 30)->dropped ==
             second.link_stats(10, 30)->dropped);
}

NC_TEST(endpoint_network_returns_detached_route_snapshots_in_sorted_order) {
    netchaos::EndpointNetwork network{netchaos::FaultProfile{}, 17};

    netchaos::FaultProfile slow;
    slow.base_latency = std::chrono::milliseconds{20};
    netchaos::FaultProfile fast;
    fast.base_latency = std::chrono::milliseconds{3};

    network.set_link_profile(9, 2, slow);
    network.set_link_profile(1, 8, fast);

    netchaos::Packet slow_packet{1, 9, 2, 1, {std::byte{0x11}}};
    netchaos::Packet fast_packet{2, 1, 8, 1, {std::byte{0x22}}};
    NC_CHECK(network.send(std::move(slow_packet), netchaos::SimTime{0}));
    NC_CHECK(network.send(std::move(fast_packet), netchaos::SimTime{0}));

    const auto pending_snapshots = network.link_snapshots();
    NC_CHECK(pending_snapshots.size() == 2U);
    NC_CHECK(pending_snapshots[0].pending_packets == 1U);
    NC_CHECK(pending_snapshots[0].pending_bytes == 1U);
    NC_CHECK(pending_snapshots[1].pending_packets == 1U);
    NC_CHECK(pending_snapshots[1].pending_bytes == 1U);

    (void)network.receive_ready(netchaos::SimTime::max());

    // The previously returned pending snapshots remain unchanged.
    NC_CHECK(pending_snapshots[0].pending_packets == 1U);
    NC_CHECK(pending_snapshots[0].pending_bytes == 1U);
    const auto snapshots = network.link_snapshots();
    NC_CHECK(snapshots.size() == 2U);
    NC_CHECK(snapshots[0].source == 1U);
    NC_CHECK(snapshots[0].destination == 8U);
    NC_CHECK(snapshots[0].profile.base_latency == std::chrono::milliseconds{3});
    NC_CHECK(snapshots[0].stats.submitted == 1U);
    NC_CHECK(snapshots[0].stats.delivered == 1U);
    NC_CHECK(snapshots[0].pending_packets == 0U);
    NC_CHECK(snapshots[0].pending_bytes == 0U);
    NC_CHECK(snapshots[1].source == 9U);
    NC_CHECK(snapshots[1].destination == 2U);
    NC_CHECK(snapshots[1].profile.base_latency == std::chrono::milliseconds{20});
    NC_CHECK(snapshots[1].stats.submitted == 1U);
    NC_CHECK(snapshots[1].stats.delivered == 1U);
    NC_CHECK(snapshots[1].pending_packets == 0U);
    NC_CHECK(snapshots[1].pending_bytes == 0U);

    network.reset(netchaos::FaultProfile{}, 18);
    NC_CHECK(network.link_snapshots().empty());
    NC_CHECK(snapshots.size() == 2U);
    NC_CHECK(snapshots[0].stats.delivered == 1U);
}

NC_TEST(endpoint_network_k_way_merge_preserves_route_order_for_large_equal_time_batches) {
    netchaos::EndpointNetwork network{netchaos::FaultProfile{}, 101};
    netchaos::FaultProfile zero_latency;
    zero_latency.base_latency = netchaos::SimTime{0};
    zero_latency.jitter = netchaos::SimTime{0};
    zero_latency.reorder_delay = netchaos::SimTime{0};

    constexpr std::size_t route_count = 24U;
    constexpr std::size_t packets_per_route = 32U;
    for (std::size_t route = 0U; route < route_count; ++route) {
        const auto source = static_cast<netchaos::EndpointId>(route + 1U);
        const auto destination =
            static_cast<netchaos::EndpointId>(route + 100U);
        network.set_link_profile(source, destination, zero_latency);

        for (std::size_t packet_index = 0U;
             packet_index < packets_per_route; ++packet_index) {
            const std::uint64_t packet_id =
                static_cast<std::uint64_t>(route * packets_per_route +
                                           packet_index + 1U);
            netchaos::Packet packet{
                packet_id,
                source,
                destination,
                static_cast<std::uint32_t>(packet_index),
                {static_cast<std::byte>(packet_index & 0xFFU)}
            };
            NC_CHECK(network.send(std::move(packet), netchaos::SimTime{0}));
        }
    }

    const auto deliveries = network.receive_ready(netchaos::SimTime{0});
    NC_CHECK(deliveries.size() == route_count * packets_per_route);
    for (std::size_t route = 0U; route < route_count; ++route) {
        for (std::size_t packet_index = 0U;
             packet_index < packets_per_route; ++packet_index) {
            const std::size_t output_index =
                route * packets_per_route + packet_index;
            const std::uint64_t expected_id =
                static_cast<std::uint64_t>(route * packets_per_route +
                                           packet_index + 1U);
            NC_CHECK(deliveries[output_index].packet.id == expected_id);
            NC_CHECK(deliveries[output_index].delivered_at ==
                     netchaos::SimTime{0});
        }
    }
    NC_CHECK(network.pending() == 0U);
}

NC_TEST(endpoint_network_enforces_queue_capacity_independently_per_route) {
    netchaos::FaultProfile defaults;
    defaults.base_latency = netchaos::SimTime{0};
    defaults.jitter = netchaos::SimTime{0};
    defaults.reorder_delay = netchaos::SimTime{0};
    netchaos::EndpointNetwork network{defaults, 901U};

    netchaos::FaultProfile bounded = defaults;
    bounded.max_pending_packets = 1U;
    network.set_link_profile(1U, 2U, bounded);
    network.set_link_profile(3U, 4U, bounded);

    for (std::uint64_t id = 1U; id <= 2U; ++id) {
        netchaos::Packet first{id, 1U, 2U,
                               static_cast<std::uint32_t>(id), {}};
        netchaos::Packet second{id + 10U, 3U, 4U,
                                static_cast<std::uint32_t>(id), {}};
        NC_CHECK(network.send(std::move(first), netchaos::SimTime{0}));
        NC_CHECK(network.send(std::move(second), netchaos::SimTime{0}));
    }

    NC_CHECK(network.pending() == 2U);
    NC_CHECK(network.stats().dropped == 2U);
    NC_CHECK(network.stats().queue_dropped == 2U);
    const auto first = network.link_stats(1U, 2U);
    const auto second = network.link_stats(3U, 4U);
    NC_CHECK(first != nullptr && first->queue_dropped == 1U);
    NC_CHECK(second != nullptr && second->queue_dropped == 1U);

    const auto deliveries = network.receive_ready(netchaos::SimTime::max());
    NC_CHECK(deliveries.size() == 2U);
}

NC_TEST(endpoint_network_enforces_pending_byte_capacity_independently_per_route) {
    netchaos::FaultProfile defaults;
    defaults.base_latency = netchaos::SimTime{0};
    defaults.jitter = netchaos::SimTime{0};
    defaults.reorder_delay = netchaos::SimTime{0};
    netchaos::EndpointNetwork network{defaults, 902U};

    netchaos::FaultProfile bounded = defaults;
    bounded.max_pending_bytes = 3U;
    network.set_link_profile(1U, 2U, bounded);
    network.set_link_profile(3U, 4U, bounded);

    netchaos::Packet first{
        1U, 1U, 2U, 1U,
        {std::byte{1}, std::byte{2}, std::byte{3}}
    };
    netchaos::Packet second{
        2U, 3U, 4U, 1U,
        {std::byte{4}, std::byte{5}, std::byte{6}}
    };
    NC_CHECK(network.send(std::move(first), netchaos::SimTime{0}));
    NC_CHECK(network.send(std::move(second), netchaos::SimTime{0}));
    NC_CHECK(network.pending_bytes() == 6U);
    NC_CHECK(network.stats().peak_pending_bytes == 6U);

    netchaos::Packet overflow_first{
        3U, 1U, 2U, 2U, {std::byte{7}}
    };
    netchaos::Packet overflow_second{
        4U, 3U, 4U, 2U, {std::byte{8}}
    };
    NC_CHECK(network.send(std::move(overflow_first), netchaos::SimTime{1}));
    NC_CHECK(network.send(std::move(overflow_second), netchaos::SimTime{1}));
    NC_CHECK(network.pending_bytes() == 6U);
    NC_CHECK(network.stats().queue_dropped == 2U);
    NC_CHECK(network.receive_ready(netchaos::SimTime::max()).size() == 2U);
    NC_CHECK(network.pending_bytes() == 0U);
}
