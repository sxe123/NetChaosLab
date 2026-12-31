#include "netchaos/virtual_network.hpp"
#include "test_framework.hpp"

#include <chrono>
#include <limits>
#include <stdexcept>
#include <utility>

NC_TEST(delivery_waits_for_configured_latency) {
    netchaos::FaultProfile profile;
    profile.base_latency = std::chrono::milliseconds{25};
    netchaos::VirtualNetwork network{profile, 7};
    netchaos::Packet packet{1, 10, 20, 1, {std::byte{1}}};

    NC_CHECK(network.send(packet, netchaos::SimTime{0}));
    NC_CHECK(network.receive_ready(std::chrono::milliseconds{24}).empty());
    const auto received = network.receive_ready(std::chrono::milliseconds{25});
    NC_CHECK(received.size() == 1 && received.front().packet.id == 1);
}

NC_TEST(loss_is_deterministic_for_a_fixed_seed) {
    netchaos::FaultProfile profile;
    profile.loss_rate = 0.35;
    netchaos::VirtualNetwork first{profile, 1234};
    netchaos::VirtualNetwork second{profile, 1234};

    for (std::uint64_t i = 0; i < 1000; ++i) {
        netchaos::Packet packet{i, 1, 2, static_cast<std::uint32_t>(i),
                                {std::byte{0x10}}};
        (void)first.send(packet, netchaos::SimTime{0});
        (void)second.send(std::move(packet), netchaos::SimTime{0});
    }

    NC_CHECK(first.stats().dropped == second.stats().dropped);
    NC_CHECK(first.stats().dropped > 250 && first.stats().dropped < 450);
}

NC_TEST(packet_limit_rejects_and_counts_oversized_payload) {
    netchaos::FaultProfile profile;
    profile.max_packet_bytes = 4;
    netchaos::VirtualNetwork network{profile, 1};
    netchaos::Packet packet{1, 1, 2, 1, std::vector<std::byte>(5)};

    NC_CHECK(!network.send(packet, netchaos::SimTime{0}));
    NC_CHECK(network.pending() == 0);
    NC_CHECK(network.stats().submitted == 1);
    NC_CHECK(network.stats().rejected == 1);
    NC_CHECK(network.stats().dropped == 0);
}

NC_TEST(duplicate_probability_can_duplicate_every_packet) {
    netchaos::FaultProfile profile;
    profile.duplicate_rate = 1.0;
    profile.base_latency = netchaos::SimTime{0};
    netchaos::VirtualNetwork network{profile, 99};
    netchaos::Packet packet{8, 1, 2, 8, {std::byte{8}}};

    NC_CHECK(network.send(packet, netchaos::SimTime{0}));
    NC_CHECK(network.receive_ready(netchaos::SimTime{0}).size() == 2);
}

NC_TEST(invalid_probability_is_rejected) {
    netchaos::FaultProfile profile;
    profile.loss_rate = 1.1;
    bool threw = false;
    try {
        netchaos::VirtualNetwork network{profile, 1};
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    NC_CHECK(threw);
}

NC_TEST(bandwidth_shaper_serializes_packets) {
    netchaos::FaultProfile profile;
    profile.base_latency = netchaos::SimTime{0};
    profile.bandwidth_bytes_per_second = 1000;
    netchaos::VirtualNetwork network{profile, 11};
    netchaos::Packet first{1, 1, 2, 1, std::vector<std::byte>(1000)};
    netchaos::Packet second{2, 1, 2, 2, std::vector<std::byte>(1000)};

    NC_CHECK(network.send(std::move(first), netchaos::SimTime{0}));
    NC_CHECK(network.send(std::move(second), netchaos::SimTime{0}));
    NC_CHECK(network.receive_ready(std::chrono::milliseconds{999}).empty());
    NC_CHECK(network.receive_ready(std::chrono::milliseconds{1000}).size() == 1);
    NC_CHECK(network.receive_ready(std::chrono::milliseconds{2000}).size() == 1);
}

NC_TEST(corruption_flips_a_payload_bit) {
    netchaos::FaultProfile profile;
    profile.corruption_rate = 1.0;
    profile.base_latency = netchaos::SimTime{0};
    netchaos::VirtualNetwork network{profile, 17};
    netchaos::Packet packet{1, 1, 2, 1, {std::byte{0}}};

    NC_CHECK(network.send(std::move(packet), netchaos::SimTime{0}));
    const auto received = network.receive_ready(netchaos::SimTime{0});
    NC_CHECK(received.size() == 1);
    NC_CHECK(received[0].packet.payload[0] != std::byte{0});
    NC_CHECK(network.stats().corrupted == 1);
}

NC_TEST(jitter_is_seed_reproducible) {
    netchaos::FaultProfile profile;
    profile.base_latency = std::chrono::milliseconds{20};
    profile.jitter = std::chrono::milliseconds{10};
    netchaos::VirtualNetwork first{profile, 555};
    netchaos::VirtualNetwork second{profile, 555};

    for (std::uint64_t i = 0; i < 100; ++i) {
        netchaos::Packet packet{i, 1, 2, static_cast<std::uint32_t>(i),
                                {std::byte{0xAA}}};
        (void)first.send(packet, std::chrono::milliseconds{static_cast<std::int64_t>(i)});
        (void)second.send(std::move(packet),
                          std::chrono::milliseconds{static_cast<std::int64_t>(i)});
    }

    const auto first_received = first.receive_ready(std::chrono::seconds{1});
    const auto second_received = second.receive_ready(std::chrono::seconds{1});
    NC_CHECK(first_received.size() == second_received.size());
    for (std::size_t i = 0; i < first_received.size(); ++i) {
        NC_CHECK(first_received[i].packet.id == second_received[i].packet.id);
        NC_CHECK(first_received[i].delivered_at == second_received[i].delivered_at);
    }
}

NC_TEST(reset_clears_pending_events_and_statistics) {
    netchaos::FaultProfile profile;
    profile.base_latency = std::chrono::seconds{1};
    netchaos::VirtualNetwork network{profile, 1};
    netchaos::Packet packet{1, 1, 2, 1, {std::byte{1}}};

    NC_CHECK(network.send(std::move(packet), netchaos::SimTime{0}));
    NC_CHECK(network.pending() == 1);
    NC_CHECK(network.pending_bytes() == 1U);
    network.reset(netchaos::FaultProfile{}, 2);
    NC_CHECK(network.pending() == 0);
    NC_CHECK(network.pending_bytes() == 0U);
    NC_CHECK(network.stats().submitted == 0);
    NC_CHECK(network.stats().rejected == 0);
    NC_CHECK(network.stats().peak_pending_bytes == 0U);
    NC_CHECK(network.pending_bytes() == 0U);
    NC_CHECK(network.stats().peak_pending_bytes == 1U);
    NC_CHECK(network.stats().queue_dropped == 0U);
    NC_CHECK(network.stats().duplicate_queue_dropped == 0U);
}

NC_TEST(scheduling_saturates_at_maximum_virtual_time) {
    netchaos::FaultProfile profile;
    profile.base_latency = netchaos::SimTime{1};
    netchaos::VirtualNetwork network{profile, 1};
    netchaos::Packet packet{1, 1, 2, 1, {std::byte{1}}};

    NC_CHECK(network.send(std::move(packet), netchaos::SimTime::max()));
    const auto received = network.receive_ready(netchaos::SimTime::max());
    NC_CHECK(received.size() == 1);
    NC_CHECK(received.front().delivered_at == netchaos::SimTime::max());
}

NC_TEST(maximum_reorder_delay_does_not_overflow_integer_conversion) {
    netchaos::FaultProfile profile;
    profile.base_latency = netchaos::SimTime{0};
    profile.reorder_rate = 1.0;
    profile.reorder_delay = netchaos::SimTime::max();
    netchaos::VirtualNetwork network{profile, 42};
    netchaos::Packet packet{1, 1, 2, 1, {std::byte{1}}};

    NC_CHECK(network.send(std::move(packet), netchaos::SimTime{0}));
    NC_CHECK(network.receive_ready(netchaos::SimTime::max()).size() == 1);
}

NC_TEST(queue_trace_keeps_packet_metadata_without_copying_packet_payloads) {
    netchaos::FaultProfile profile;
    profile.base_latency = std::chrono::milliseconds{5};
    netchaos::VirtualNetwork network{profile, 19};
    std::vector<netchaos::TraceEvent> events;
    network.set_trace_sink([&events](const netchaos::TraceEvent& event) {
        events.push_back(event);
    });

    netchaos::Packet packet{
        77, 10, 20, 3,
        {std::byte{0x01}, std::byte{0x02}, std::byte{0x03}}
    };
    NC_CHECK(network.send(std::move(packet), netchaos::SimTime{11}));
    NC_CHECK(events.size() == 2U);
    NC_CHECK(events[0].kind == netchaos::TraceKind::submitted);
    NC_CHECK(events[1].kind == netchaos::TraceKind::queued);
    NC_CHECK(events[1].time == netchaos::SimTime{11});
    NC_CHECK(events[1].packet_id == 77U);
    NC_CHECK(events[1].source == 10U);
    NC_CHECK(events[1].destination == 20U);
    NC_CHECK(events[1].sequence == 3U);
    NC_CHECK(events[1].payload_size == 3U);
    NC_CHECK(events[1].detail == "scheduled for delivery");
}

NC_TEST(delivery_heap_moves_payloads_and_preserves_equal_time_fifo_order) {
    netchaos::FaultProfile profile;
    profile.base_latency = netchaos::SimTime{0};
    netchaos::VirtualNetwork network{profile, 11};

    for (std::uint64_t i = 0; i < 128U; ++i) {
        netchaos::Packet packet{
            i + 1U, 1U, 2U, static_cast<std::uint32_t>(i),
            std::vector<std::byte>(4096U, static_cast<std::byte>(i & 0xFFU))
        };
        NC_CHECK(network.send(std::move(packet), netchaos::SimTime{0}));
    }

    const auto deliveries = network.receive_ready(netchaos::SimTime{0});
    NC_CHECK(deliveries.size() == 128U);
    for (std::size_t i = 0; i < deliveries.size(); ++i) {
        NC_CHECK(deliveries[i].packet.id == i + 1U);
        NC_CHECK(deliveries[i].packet.payload.size() == 4096U);
        NC_CHECK(deliveries[i].packet.payload.front() ==
                 static_cast<std::byte>(i & 0xFFU));
    }
    NC_CHECK(network.pending() == 0U);
}

NC_TEST(gilbert_elliott_burst_loss_groups_drops_into_correlated_runs) {
    netchaos::FaultProfile profile;
    profile.loss_rate = 0.0;
    profile.loss_burst_enter_rate = 1.0;
    profile.loss_burst_exit_rate = 0.0;
    profile.loss_burst_rate = 1.0;

    netchaos::VirtualNetwork network{profile, 91};
    for (std::uint64_t i = 0U; i < 8U; ++i) {
        netchaos::Packet packet{i + 1U, 1U, 2U,
                                static_cast<std::uint32_t>(i), {}};
        NC_CHECK(network.send(std::move(packet), netchaos::SimTime{
            static_cast<std::int64_t>(i)}));
    }

    NC_CHECK(network.stats().dropped == 8U);
    NC_CHECK(network.stats().burst_dropped == 8U);
    NC_CHECK(network.pending() == 0U);
    NC_CHECK(network.receive_ready(netchaos::SimTime::max()).empty());
}

NC_TEST(gilbert_elliott_exit_transition_returns_packets_to_good_state) {
    netchaos::FaultProfile profile;
    profile.loss_rate = 0.0;
    profile.loss_burst_enter_rate = 1.0;
    profile.loss_burst_exit_rate = 1.0;
    profile.loss_burst_rate = 1.0;

    netchaos::VirtualNetwork network{profile, 92};
    for (std::uint64_t i = 0U; i < 4U; ++i) {
        netchaos::Packet packet{i + 1U, 1U, 2U,
                                static_cast<std::uint32_t>(i), {}};
        NC_CHECK(network.send(std::move(packet), netchaos::SimTime{
            static_cast<std::int64_t>(i)}));
    }

    NC_CHECK(network.stats().dropped == 2U);
    NC_CHECK(network.stats().burst_dropped == 2U);
    const auto deliveries = network.receive_ready(netchaos::SimTime::max());
    NC_CHECK(deliveries.size() == 2U);
    NC_CHECK(deliveries[0].packet.id == 2U);
    NC_CHECK(deliveries[1].packet.id == 4U);
}

NC_TEST(gilbert_elliott_reset_clears_the_bad_link_state) {
    netchaos::FaultProfile burst;
    burst.loss_burst_enter_rate = 1.0;
    burst.loss_burst_exit_rate = 0.0;
    burst.loss_burst_rate = 1.0;

    netchaos::VirtualNetwork network{burst, 93};
    netchaos::Packet first{1, 1, 2, 1, {}};
    NC_CHECK(network.send(std::move(first), netchaos::SimTime{0}));
    NC_CHECK(network.stats().dropped == 1U);
    NC_CHECK(network.stats().burst_dropped == 1U);

    netchaos::FaultProfile reset_profile;
    reset_profile.loss_rate = 0.0;
    reset_profile.loss_burst_enter_rate = 0.0;
    reset_profile.loss_burst_exit_rate = 0.0;
    reset_profile.loss_burst_rate = 1.0;
    network.reset(reset_profile, 94);

    netchaos::Packet second{2, 1, 2, 2, {}};
    NC_CHECK(network.send(std::move(second), netchaos::SimTime{0}));
    NC_CHECK(network.stats().dropped == 0U);
    NC_CHECK(network.receive_ready(netchaos::SimTime::max()).size() == 1U);
}

NC_TEST(gilbert_elliott_defaults_preserve_legacy_independent_loss_behavior) {
    netchaos::FaultProfile legacy;
    legacy.loss_rate = 0.35;
    netchaos::FaultProfile explicit_disabled = legacy;
    explicit_disabled.loss_burst_enter_rate = 0.0;

    netchaos::VirtualNetwork first{legacy, 20261231};
    netchaos::VirtualNetwork second{explicit_disabled, 20261231};
    for (std::uint64_t i = 0U; i < 1000U; ++i) {
        netchaos::Packet left{i + 1U, 1U, 2U,
                              static_cast<std::uint32_t>(i), {}};
        netchaos::Packet right = left;
        (void)first.send(std::move(left), netchaos::SimTime{0});
        (void)second.send(std::move(right), netchaos::SimTime{0});
    }
    NC_CHECK(first.stats().dropped == second.stats().dropped);
    NC_CHECK(first.stats().delivered == second.stats().delivered);
}

NC_TEST(virtual_network_rejects_invalid_gilbert_elliott_probabilities) {
    const auto rejects = [](double enter, double exit, double burst_loss) {
        netchaos::FaultProfile profile;
        profile.loss_burst_enter_rate = enter;
        profile.loss_burst_exit_rate = exit;
        profile.loss_burst_rate = burst_loss;
        try {
            netchaos::VirtualNetwork network{profile, 1U};
            return false;
        } catch (const std::invalid_argument&) {
            return true;
        }
    };

    NC_CHECK(rejects(-0.1, 0.1, 1.0));
    NC_CHECK(rejects(0.1, 1.1, 1.0));
    NC_CHECK(rejects(0.1, 0.1, 1.5));
}

NC_TEST(virtual_network_drop_tail_queue_limit_bounds_pending_packets) {
    netchaos::FaultProfile profile;
    profile.base_latency = netchaos::SimTime{0};
    profile.jitter = netchaos::SimTime{0};
    profile.reorder_delay = netchaos::SimTime{0};
    profile.max_pending_packets = 2U;

    netchaos::VirtualNetwork network{profile, 410U};
    for (std::uint64_t id = 1U; id <= 3U; ++id) {
        netchaos::Packet packet{id, 1U, 2U,
                                static_cast<std::uint32_t>(id), {}};
        NC_CHECK(network.send(std::move(packet), netchaos::SimTime{
            static_cast<std::int64_t>(id)}));
    }

    NC_CHECK(network.pending() == 2U);
    NC_CHECK(network.stats().peak_pending == 2U);
    NC_CHECK(network.stats().submitted == 3U);
    NC_CHECK(network.stats().dropped == 1U);
    NC_CHECK(network.stats().queue_dropped == 1U);
    NC_CHECK(network.stats().duplicate_queue_dropped == 0U);

    const auto deliveries = network.receive_ready(netchaos::SimTime::max());
    NC_CHECK(deliveries.size() == 2U);
    NC_CHECK(network.pending() == 0U);
}

NC_TEST(virtual_network_counts_duplicate_queue_overflow_without_dropping_original) {
    netchaos::FaultProfile profile;
    profile.base_latency = netchaos::SimTime{0};
    profile.jitter = netchaos::SimTime{0};
    profile.reorder_delay = netchaos::SimTime{0};
    profile.duplicate_rate = 1.0;
    profile.max_pending_packets = 1U;

    netchaos::VirtualNetwork network{profile, 411U};
    netchaos::Packet packet{1U, 1U, 2U, 1U, {std::byte{0x42}}};
    NC_CHECK(network.send(std::move(packet), netchaos::SimTime{0}));

    NC_CHECK(network.pending() == 1U);
    NC_CHECK(network.stats().dropped == 0U);
    NC_CHECK(network.stats().duplicated == 0U);
    NC_CHECK(network.stats().queue_dropped == 1U);
    NC_CHECK(network.stats().duplicate_queue_dropped == 1U);

    const auto deliveries = network.receive_ready(netchaos::SimTime::max());
    NC_CHECK(deliveries.size() == 1U);
    NC_CHECK(deliveries.front().packet.id == 1U);
}

NC_TEST(virtual_network_queue_capacity_is_released_when_packets_are_received) {
    netchaos::FaultProfile profile;
    profile.base_latency = netchaos::SimTime{0};
    profile.jitter = netchaos::SimTime{0};
    profile.reorder_delay = netchaos::SimTime{0};
    profile.max_pending_packets = 1U;

    netchaos::VirtualNetwork network{profile, 412U};
    netchaos::Packet first{1U, 1U, 2U, 1U, {}};
    NC_CHECK(network.send(std::move(first), netchaos::SimTime{0}));
    NC_CHECK(network.pending() == 1U);

    const auto first_delivery = network.receive_ready(netchaos::SimTime{0});
    NC_CHECK(first_delivery.size() == 1U);

    netchaos::Packet second{2U, 1U, 2U, 2U, {}};
    NC_CHECK(network.send(std::move(second), netchaos::SimTime{1}));
    NC_CHECK(network.pending() == 1U);
    NC_CHECK(network.stats().queue_dropped == 0U);
    NC_CHECK(network.receive_ready(netchaos::SimTime::max()).size() == 1U);
}

NC_TEST(duplicate_trace_callback_observes_the_scheduled_copy_counter) {
    netchaos::FaultProfile profile;
    profile.base_latency = netchaos::SimTime{0};
    profile.jitter = netchaos::SimTime{0};
    profile.reorder_delay = netchaos::SimTime{0};
    profile.duplicate_rate = 1.0;
    netchaos::VirtualNetwork network{profile, 413U};

    bool duplicate_callback_observed_count = false;
    network.set_trace_sink([&](const netchaos::TraceEvent& event) {
        if (event.kind == netchaos::TraceKind::duplicated) {
            duplicate_callback_observed_count =
                network.stats().duplicated == 1U;
        }
    });

    netchaos::Packet packet{1U, 1U, 2U, 1U, {}};
    NC_CHECK(network.send(std::move(packet), netchaos::SimTime{0}));
    NC_CHECK(duplicate_callback_observed_count);
}

NC_TEST(queue_overflow_does_not_advance_the_bandwidth_serialization_clock) {
    netchaos::FaultProfile profile;
    profile.base_latency = netchaos::SimTime{0};
    profile.jitter = netchaos::SimTime{0};
    profile.reorder_delay = netchaos::SimTime{0};
    profile.bandwidth_bytes_per_second = 1000U;
    profile.max_pending_packets = 1U;

    netchaos::VirtualNetwork network{profile, 414U};
    netchaos::Packet first{
        1U, 1U, 2U, 1U, std::vector<std::byte>(1000U, std::byte{0x10})};
    NC_CHECK(network.send(std::move(first), netchaos::SimTime{0}));

    netchaos::Packet rejected{
        2U, 1U, 2U, 2U, std::vector<std::byte>(1000U, std::byte{0x20})};
    NC_CHECK(network.send(std::move(rejected), netchaos::SimTime{0}));
    NC_CHECK(network.stats().queue_dropped == 1U);
    NC_CHECK(network.pending() == 1U);

    const auto first_delivery =
        network.receive_ready(std::chrono::seconds{1});
    NC_CHECK(first_delivery.size() == 1U);
    NC_CHECK(first_delivery.front().delivered_at ==
             std::chrono::seconds{1});

    netchaos::Packet third{
        3U, 1U, 2U, 3U, std::vector<std::byte>(1000U, std::byte{0x30})};
    NC_CHECK(network.send(std::move(third), netchaos::SimTime{0}));
    const auto third_delivery =
        network.receive_ready(std::chrono::seconds{2});
    NC_CHECK(third_delivery.size() == 1U);
    NC_CHECK(third_delivery.front().packet.id == 3U);
    NC_CHECK(third_delivery.front().delivered_at ==
             std::chrono::seconds{2});
}

NC_TEST(virtual_network_byte_capacity_rejects_payload_without_corrupting_queue_accounting) {
    netchaos::FaultProfile profile;
    profile.base_latency = netchaos::SimTime{0};
    profile.jitter = netchaos::SimTime{0};
    profile.reorder_delay = netchaos::SimTime{0};
    profile.max_pending_bytes = 4U;

    netchaos::VirtualNetwork network{profile, 501U};
    netchaos::Packet first{
        1U, 1U, 2U, 1U,
        {std::byte{1}, std::byte{2}, std::byte{3}}
    };
    NC_CHECK(network.send(std::move(first), netchaos::SimTime{0}));
    NC_CHECK(network.pending_bytes() == 3U);
    NC_CHECK(network.stats().peak_pending_bytes == 3U);

    netchaos::Packet second{
        2U, 1U, 2U, 2U,
        {std::byte{4}, std::byte{5}}
    };
    NC_CHECK(network.send(std::move(second), netchaos::SimTime{1}));
    NC_CHECK(network.pending() == 1U);
    NC_CHECK(network.pending_bytes() == 3U);
    NC_CHECK(network.stats().queue_dropped == 1U);
    NC_CHECK(network.stats().dropped == 1U);
    NC_CHECK(network.stats().peak_pending_bytes == 3U);

    const auto first_delivery = network.receive_ready(netchaos::SimTime::max());
    NC_CHECK(first_delivery.size() == 1U);
    NC_CHECK(network.pending_bytes() == 0U);

    netchaos::Packet exact_fit{
        3U, 1U, 2U, 3U,
        {std::byte{6}, std::byte{7}, std::byte{8}, std::byte{9}}
    };
    NC_CHECK(network.send(std::move(exact_fit), netchaos::SimTime{2}));
    NC_CHECK(network.pending_bytes() == 4U);
    NC_CHECK(network.stats().peak_pending_bytes == 4U);
    NC_CHECK(network.receive_ready(netchaos::SimTime::max()).size() == 1U);
    NC_CHECK(network.pending_bytes() == 0U);
}

NC_TEST(virtual_network_duplicate_copy_obeys_pending_byte_capacity) {
    netchaos::FaultProfile profile;
    profile.base_latency = netchaos::SimTime{0};
    profile.jitter = netchaos::SimTime{0};
    profile.reorder_delay = netchaos::SimTime{0};
    profile.duplicate_rate = 1.0;
    profile.max_pending_bytes = 4U;

    netchaos::VirtualNetwork network{profile, 502U};
    netchaos::Packet packet{
        1U, 1U, 2U, 1U,
        {std::byte{1}, std::byte{2}, std::byte{3}, std::byte{4}}
    };
    NC_CHECK(network.send(std::move(packet), netchaos::SimTime{0}));
    NC_CHECK(network.pending() == 1U);
    NC_CHECK(network.pending_bytes() == 4U);
    NC_CHECK(network.stats().queue_dropped == 1U);
    NC_CHECK(network.stats().duplicate_queue_dropped == 1U);
    NC_CHECK(network.stats().peak_pending_bytes == 4U);
    NC_CHECK(network.receive_ready(netchaos::SimTime::max()).size() == 1U);
    NC_CHECK(network.pending_bytes() == 0U);
}

NC_TEST(virtual_network_does_not_attempt_duplicate_when_original_cannot_enter_queue) {
    netchaos::FaultProfile profile;
    profile.base_latency = netchaos::SimTime{0};
    profile.jitter = netchaos::SimTime{0};
    profile.reorder_delay = netchaos::SimTime{0};
    profile.duplicate_rate = 1.0;
    profile.max_pending_bytes = 1U;

    netchaos::VirtualNetwork network{profile, 503U};
    netchaos::Packet first{1U, 1U, 2U, 1U, {std::byte{1}}};
    NC_CHECK(network.send(std::move(first), netchaos::SimTime{0}));
    NC_CHECK(network.pending() == 1U);
    NC_CHECK(network.stats().duplicate_queue_dropped == 1U);

    netchaos::Packet second{2U, 1U, 2U, 2U, {std::byte{2}}};
    NC_CHECK(network.send(std::move(second), netchaos::SimTime{1}));
    NC_CHECK(network.pending() == 1U);
    NC_CHECK(network.stats().dropped == 1U);
    NC_CHECK(network.stats().queue_dropped == 2U);
    NC_CHECK(network.stats().duplicate_queue_dropped == 1U);
    NC_CHECK(network.stats().duplicated == 0U);
}
