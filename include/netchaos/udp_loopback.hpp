#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace netchaos {

inline constexpr std::size_t max_udp_datagram_bytes = 65507U;

struct UdpDatagram {
    std::vector<std::byte> payload;
    std::uint16_t source_port{};
};

// A synchronous IPv4 UDP socket bound exclusively to 127.0.0.1.
// This adapter is intended for local protocol/codec integration tests, not
// as a production transport or a network-facing socket proxy.
class UdpLoopbackSocket {
public:
    UdpLoopbackSocket();
    ~UdpLoopbackSocket();

    UdpLoopbackSocket(const UdpLoopbackSocket&) = delete;
    UdpLoopbackSocket& operator=(const UdpLoopbackSocket&) = delete;
    UdpLoopbackSocket(UdpLoopbackSocket&& other) noexcept;
    UdpLoopbackSocket& operator=(UdpLoopbackSocket&& other) noexcept;

    [[nodiscard]] std::uint16_t local_port() const noexcept;

    // Sends one datagram to another UdpLoopbackSocket on this machine.
    // Empty datagrams are valid; payloads above the IPv4 UDP limit are rejected.
    void send_to(std::uint16_t destination_port,
                 std::span<const std::byte> payload) const;

    // Waits up to timeout for one datagram. Returns nullopt on timeout.
    // A received datagram larger than max_payload_bytes is consumed and
    // rejected with invalid_argument rather than silently truncated.
    [[nodiscard]] std::optional<UdpDatagram> receive_for(
        std::chrono::milliseconds timeout,
        std::size_t max_payload_bytes = max_udp_datagram_bytes) const;

private:
    std::uintptr_t native_handle_;
    std::uint16_t local_port_{};
};

} // namespace netchaos
