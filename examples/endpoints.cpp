#include "netchaos/netchaos.hpp"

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
    client_to_server.max_pending_packets = 16U;
    client_to_server.max_pending_bytes = 4096U;

    netchaos::FaultProfile server_to_client;
    server_to_client.loss_rate = 0.01;
    server_to_client.base_latency = std::chrono::milliseconds{45};
    server_to_client.jitter = std::chrono::milliseconds{8};
    server_to_client.max_pending_packets = 16U;
    server_to_client.max_pending_bytes = 4096U;

    network.set_link_profile(100, 1, client_to_server);
    network.set_link_profile(1, 100, server_to_client);

    netchaos::Packet request{1, 100, 1, 1, {std::byte{0x2A}}};
    netchaos::Packet response{2, 1, 100, 1, {std::byte{0x2B}}};

    if (!network.send(std::move(request), netchaos::SimTime{0}) ||
        !network.send(std::move(response), netchaos::SimTime{0})) {
        std::cerr << "packet rejected by endpoint link limits\n";
        return 1;
    }

    const auto live_routes = network.link_snapshots();
    std::cout << "live route queues before receive\\n";
    for (const auto& route : live_routes) {
        std::cout << route.source << " -> " << route.destination
                  << ": " << route.pending_packets << " packets, "
                  << route.pending_bytes << " bytes pending\\n";
    }

    const auto deliveries =
        network.receive_ready(std::chrono::milliseconds{200});
    const auto report = netchaos::make_endpoint_network_summary(
        2026, 2, network, deliveries);
    netchaos::write_endpoint_network_summary_json(
        report, "endpoint-report.json");

    std::cout << "delivered: " << report.stats.delivered << '\n'
              << "dropped: " << report.stats.dropped << '\n'
              << "rejected: " << report.stats.rejected << '\n'
              << "route reports: " << report.routes.size() << '\n'
              << "JSON report: endpoint-report.json\n";
    for (const auto& route : report.routes) {
        std::cout << route.source << " -> " << route.destination
                  << ": loss " << route.loss_rate * 100.0 << "%, "
                  << route.stats.delivered << " delivered\n";
    }
    return 0;
}
