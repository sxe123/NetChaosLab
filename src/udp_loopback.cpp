#include "netchaos/udp_loopback.hpp"

#include <utility>
#include <stdexcept>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <cerrno>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace netchaos {
namespace {

#ifdef _WIN32
using NativeSocket = SOCKET;
using SocketLength = int;
constexpr NativeSocket invalid_socket = INVALID_SOCKET;
constexpr std::uintptr_t invalid_socket_handle =
    static_cast<std::uintptr_t>(invalid_socket);

class WinsockRuntime {
public:
    WinsockRuntime() {
        WSADATA data{};
        const int result = WSAStartup(MAKEWORD(2, 2), &data);
        if (result != 0) {
            throw std::runtime_error(
                "WSAStartup failed with error " + std::to_string(result));
        }
    }

    ~WinsockRuntime() {
        WSACleanup();
    }
};

void ensure_socket_runtime() {
    static WinsockRuntime runtime;
    (void)runtime;
}

int last_socket_error() noexcept {
    return WSAGetLastError();
}

void close_socket(NativeSocket socket) noexcept {
    (void)closesocket(socket);
}

void ensure_socket_open(std::uintptr_t handle) {
    if (handle == invalid_socket_handle) {
        throw std::logic_error("operation on a moved-from UDP loopback socket");
    }
}

bool socket_failed(int result) noexcept {
    return result == SOCKET_ERROR;
}
#else
using NativeSocket = int;
using SocketLength = socklen_t;
constexpr NativeSocket invalid_socket = -1;
constexpr std::uintptr_t invalid_socket_handle =
    static_cast<std::uintptr_t>(invalid_socket);

void ensure_socket_runtime() noexcept {}

int last_socket_error() noexcept {
    return errno;
}

void close_socket(NativeSocket socket) noexcept {
    (void)::close(socket);
}

void ensure_socket_open(std::uintptr_t handle) {
    if (handle == invalid_socket_handle) {
        throw std::logic_error("operation on a moved-from UDP loopback socket");
    }
}

bool socket_failed(int result) noexcept {
    return result < 0;
}
#endif

std::string socket_error_message(const char* operation) {
    const int error = last_socket_error();
    return std::string(operation) + " failed with socket error " +
           std::to_string(error);
}

constexpr std::chrono::milliseconds max_receive_timeout =
    std::chrono::hours{24};

NativeSocket native_socket(std::uintptr_t handle) noexcept {
    return static_cast<NativeSocket>(handle);
}

} // namespace

UdpLoopbackSocket::UdpLoopbackSocket()
    : native_handle_(invalid_socket_handle) {
    ensure_socket_runtime();

    const NativeSocket socket_handle =
        ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (socket_handle == invalid_socket) {
        throw std::runtime_error(socket_error_message("socket"));
    }

    try {
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = htons(0);
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

#ifdef _WIN32
        const int bind_result = ::bind(
            socket_handle, reinterpret_cast<const sockaddr*>(&address),
            static_cast<int>(sizeof(address)));
#else
        const int bind_result = ::bind(
            socket_handle, reinterpret_cast<const sockaddr*>(&address),
            static_cast<SocketLength>(sizeof(address)));
#endif
        if (socket_failed(bind_result)) {
            throw std::runtime_error(socket_error_message("bind"));
        }

        sockaddr_in bound_address{};
        SocketLength address_length =
            static_cast<SocketLength>(sizeof(bound_address));
#ifdef _WIN32
        const int name_result = ::getsockname(
            socket_handle, reinterpret_cast<sockaddr*>(&bound_address),
            &address_length);
#else
        const int name_result = ::getsockname(
            socket_handle, reinterpret_cast<sockaddr*>(&bound_address),
            &address_length);
#endif
        if (socket_failed(name_result)) {
            throw std::runtime_error(socket_error_message("getsockname"));
        }

        const std::uint16_t port = ntohs(bound_address.sin_port);
        if (port == 0U) {
            throw std::runtime_error(
                "operating system assigned an invalid UDP loopback port");
        }

        native_handle_ = static_cast<std::uintptr_t>(socket_handle);
        local_port_ = port;
    } catch (...) {
        close_socket(socket_handle);
        throw;
    }
}

UdpLoopbackSocket::~UdpLoopbackSocket() {
    if (native_handle_ != invalid_socket_handle) {
        close_socket(native_socket(native_handle_));
        native_handle_ = invalid_socket_handle;
    }
}

UdpLoopbackSocket::UdpLoopbackSocket(UdpLoopbackSocket&& other) noexcept
    : native_handle_(other.native_handle_),
      local_port_(other.local_port_) {
    other.native_handle_ = invalid_socket_handle;
    other.local_port_ = 0U;
}

UdpLoopbackSocket& UdpLoopbackSocket::operator=(
    UdpLoopbackSocket&& other) noexcept {
    if (this == &other) {
        return *this;
    }

    if (native_handle_ != invalid_socket_handle) {
        close_socket(native_socket(native_handle_));
    }

    native_handle_ = other.native_handle_;
    local_port_ = other.local_port_;
    other.native_handle_ = invalid_socket_handle;
    other.local_port_ = 0U;
    return *this;
}


std::uint16_t UdpLoopbackSocket::local_port() const noexcept {
    return local_port_;
}

void UdpLoopbackSocket::send_to(
    std::uint16_t destination_port,
    std::span<const std::byte> payload) const {
    ensure_socket_open(native_handle_);
    if (destination_port == 0U) {
        throw std::invalid_argument("destination UDP port must be non-zero");
    }
    if (payload.size() > max_udp_datagram_bytes) {
        throw std::invalid_argument(
            "payload exceeds the maximum IPv4 UDP datagram size");
    }

    sockaddr_in destination{};
    destination.sin_family = AF_INET;
    destination.sin_port = htons(destination_port);
    destination.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    static constexpr char empty_payload = 0;
    const char* data = payload.empty()
                           ? &empty_payload
                           : reinterpret_cast<const char*>(payload.data());

#ifdef _WIN32
    const int sent = ::sendto(
        native_socket(native_handle_), data, static_cast<int>(payload.size()), 0,
        reinterpret_cast<const sockaddr*>(&destination),
        static_cast<int>(sizeof(destination)));
    if (sent == SOCKET_ERROR) {
        throw std::runtime_error(socket_error_message("sendto"));
    }
#else
    const ssize_t sent = ::sendto(
        native_socket(native_handle_), data, payload.size(), 0,
        reinterpret_cast<const sockaddr*>(&destination),
        static_cast<SocketLength>(sizeof(destination)));
    if (sent < 0) {
        throw std::runtime_error(socket_error_message("sendto"));
    }
#endif

    if (static_cast<std::size_t>(sent) != payload.size()) {
        throw std::runtime_error("sendto did not transmit the complete datagram");
    }
}

std::optional<UdpDatagram> UdpLoopbackSocket::receive_for(
    std::chrono::milliseconds timeout,
    std::size_t max_payload_bytes) const {
    ensure_socket_open(native_handle_);
    if (timeout < std::chrono::milliseconds::zero() ||
        timeout > max_receive_timeout) {
        throw std::invalid_argument(
            "UDP receive timeout must be between 0 and 24 hours");
    }
    if (max_payload_bytes > max_udp_datagram_bytes) {
        throw std::invalid_argument(
            "maximum receive payload exceeds the IPv4 UDP datagram limit");
    }

    const NativeSocket socket_handle = native_socket(native_handle_);
#ifndef _WIN32
    if (socket_handle < 0 || socket_handle >= FD_SETSIZE) {
        throw std::runtime_error(
            "UDP socket descriptor cannot be represented by fd_set");
    }
#endif

    fd_set readable;
    FD_ZERO(&readable);
    FD_SET(socket_handle, &readable);

    timeval wait_time{};
    wait_time.tv_sec = static_cast<long>(timeout.count() / 1000);
    wait_time.tv_usec =
        static_cast<long>((timeout.count() % 1000) * 1000);

#ifdef _WIN32
    const int ready = ::select(
        0, &readable, nullptr, nullptr, &wait_time);
#else
    const int ready = ::select(
        socket_handle + 1, &readable, nullptr, nullptr, &wait_time);
#endif
    if (socket_failed(ready)) {
        throw std::runtime_error(socket_error_message("select"));
    }
    if (ready == 0) {
        return std::nullopt;
    }

    std::vector<std::byte> buffer(max_udp_datagram_bytes);
    sockaddr_in source{};
    SocketLength source_length = static_cast<SocketLength>(sizeof(source));

#ifdef _WIN32
    const int received = ::recvfrom(
        socket_handle, reinterpret_cast<char*>(buffer.data()),
        static_cast<int>(buffer.size()), 0,
        reinterpret_cast<sockaddr*>(&source), &source_length);
    if (received == SOCKET_ERROR) {
        throw std::runtime_error(socket_error_message("recvfrom"));
    }
#else
    const ssize_t received = ::recvfrom(
        socket_handle, buffer.data(), buffer.size(), 0,
        reinterpret_cast<sockaddr*>(&source), &source_length);
    if (received < 0) {
        throw std::runtime_error(socket_error_message("recvfrom"));
    }
#endif

    const std::size_t received_bytes = static_cast<std::size_t>(received);
    if (received_bytes > max_payload_bytes) {
        throw std::invalid_argument(
            "received UDP datagram exceeds max_payload_bytes");
    }

    buffer.resize(received_bytes);
    return UdpDatagram{std::move(buffer), ntohs(source.sin_port)};
}

} // namespace netchaos
