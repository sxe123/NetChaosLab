#include "netchaos/udp_loopback.hpp"
#include "test_framework.hpp"

#include <chrono>
#include <cstddef>
#include <stdexcept>
#include <utility>
#include <vector>

NC_TEST(udp_loopback_binds_only_to_an_ephemeral_local_port) {
    netchaos::UdpLoopbackSocket socket;
    NC_CHECK(socket.local_port() != 0U);
}

NC_TEST(udp_loopback_transfers_datagrams_and_reports_source_port) {
    netchaos::UdpLoopbackSocket sender;
    netchaos::UdpLoopbackSocket receiver;
    const std::vector<std::byte> payload{
        std::byte{0x10}, std::byte{0x20}, std::byte{0x30}, std::byte{0xFF}};

    sender.send_to(receiver.local_port(), payload);
    const auto datagram = receiver.receive_for(std::chrono::seconds{1});

    NC_CHECK(datagram.has_value());
    NC_CHECK(datagram->source_port == sender.local_port());
    NC_CHECK(datagram->payload == payload);
}

NC_TEST(udp_loopback_supports_empty_datagrams_and_bidirectional_traffic) {
    netchaos::UdpLoopbackSocket first;
    netchaos::UdpLoopbackSocket second;

    first.send_to(second.local_port(), {});
    const auto empty = second.receive_for(std::chrono::seconds{1});
    NC_CHECK(empty.has_value());
    NC_CHECK(empty->payload.empty());
    NC_CHECK(empty->source_port == first.local_port());

    const std::vector<std::byte> response{std::byte{0x7A}};
    second.send_to(first.local_port(), response);
    const auto returned = first.receive_for(std::chrono::seconds{1});
    NC_CHECK(returned.has_value());
    NC_CHECK(returned->payload == response);
    NC_CHECK(returned->source_port == second.local_port());
}

NC_TEST(udp_loopback_receive_returns_empty_on_timeout) {
    netchaos::UdpLoopbackSocket socket;
    const auto result = socket.receive_for(std::chrono::milliseconds{5});
    NC_CHECK(!result.has_value());
}

NC_TEST(udp_loopback_rejects_invalid_ports_payloads_and_timeouts) {
    netchaos::UdpLoopbackSocket socket;
    bool zero_port_rejected = false;
    bool oversized_payload_rejected = false;
    bool negative_timeout_rejected = false;
    bool oversized_timeout_rejected = false;

    try {
        socket.send_to(0U, {});
    } catch (const std::invalid_argument&) {
        zero_port_rejected = true;
    }

    const std::vector<std::byte> oversized(
        netchaos::max_udp_datagram_bytes + 1U, std::byte{0});
    try {
        socket.send_to(socket.local_port(), oversized);
    } catch (const std::invalid_argument&) {
        oversized_payload_rejected = true;
    }

    try {
        (void)socket.receive_for(std::chrono::milliseconds{-1});
    } catch (const std::invalid_argument&) {
        negative_timeout_rejected = true;
    }

    try {
        (void)socket.receive_for(std::chrono::hours{25});
    } catch (const std::invalid_argument&) {
        oversized_timeout_rejected = true;
    }

    NC_CHECK(zero_port_rejected);
    NC_CHECK(oversized_payload_rejected);
    NC_CHECK(negative_timeout_rejected);
    NC_CHECK(oversized_timeout_rejected);
}

NC_TEST(udp_loopback_rejects_datagrams_above_the_requested_receive_limit) {
    netchaos::UdpLoopbackSocket sender;
    netchaos::UdpLoopbackSocket receiver;
    const std::vector<std::byte> payload(32U, std::byte{0xA5});
    sender.send_to(receiver.local_port(), payload);

    bool threw = false;
    try {
        (void)receiver.receive_for(std::chrono::seconds{1}, 16U);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    NC_CHECK(threw);
}

NC_TEST(udp_loopback_socket_move_transfers_ownership_exactly_once) {
    netchaos::UdpLoopbackSocket original;
    netchaos::UdpLoopbackSocket receiver;
    const std::uint16_t original_port = original.local_port();

    netchaos::UdpLoopbackSocket moved{std::move(original)};
    NC_CHECK(original.local_port() == 0U);
    NC_CHECK(moved.local_port() == original_port);

    netchaos::UdpLoopbackSocket replacement;
    const std::uint16_t replacement_port = replacement.local_port();
    replacement = std::move(moved);
    NC_CHECK(moved.local_port() == 0U);
    NC_CHECK(replacement.local_port() == original_port);

    replacement = std::move(replacement);
    NC_CHECK(replacement.local_port() == original_port);

    const std::vector<std::byte> payload{std::byte{0x42}};
    replacement.send_to(receiver.local_port(), payload);
    const auto datagram = receiver.receive_for(std::chrono::seconds{1});
    NC_CHECK(datagram.has_value());
    NC_CHECK(datagram->source_port == original_port);
    NC_CHECK(datagram->payload == payload);
    NC_CHECK(replacement_port != 0U);
}

NC_TEST(udp_loopback_moved_from_sockets_reject_io_without_touching_native_handles) {
    netchaos::UdpLoopbackSocket original;
    netchaos::UdpLoopbackSocket moved{std::move(original)};

    bool send_rejected = false;
    bool receive_rejected = false;
    try {
        original.send_to(moved.local_port(), {});
    } catch (const std::logic_error&) {
        send_rejected = true;
    }
    try {
        (void)original.receive_for(std::chrono::milliseconds{0});
    } catch (const std::logic_error&) {
        receive_rejected = true;
    }

    NC_CHECK(send_rejected);
    NC_CHECK(receive_rejected);
}
