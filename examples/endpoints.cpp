#include "netchaos/endpoint_network.hpp"

#include <chrono>
#include <cstddef>
#include <iostream>
#include <utility>

int main() {
    netchaos::EndpointNetwork network{netchaos::FaultProfile{}, 2026};

    netchaos::FaultProfile client_to_server;
    client_to_server.loss_rate = 0.03;
    client_to_server.base_latency = std::chrono::milliseconds{65};
    client_to_server.jitter = std::chrono::milliseconds{20};
    client_to_server.bandwidth_bytes_per_second = 256U * 1024U;

    netchaos::FaultProfile server_to_client;
    server_to_client.loss_rate = 0.01;
    server_to_client.base_latency = std::chrono::milliseconds{45};
    server_to_client.jitter = std::chrono::milliseconds{8};

    network.set_link_profile(100, 1, client_to_server);
    network.set_link_profile(1, 100, server_to_client);

    netchaos::Packet request{1, 100, 1, 1, {std::byte{0x2A}}};
    netchaos::Packet response{2, 1, 100, 1, {std::byte{0x2B}}};

    if (!network.send(std::move(request), netchaos::SimTime{0}) ||
        !network.send(std::move(response), netchaos::SimTime{0})) {
        std::cerr << "packet rejected by endpoint link limits\n";
        return 1;
    }

    const auto deliveries =
        network.receive_ready(std::chrono::milliseconds{200});
    const auto stats = network.stats();

    std::cout << "delivered: " << deliveries.size() << '\n'
              << "dropped: " << stats.dropped << '\n'
              << "rejected: " << stats.rejected << '\n';
    return 0;
}
