#include "netchaos/scenario.hpp"
#include "netchaos/trace.hpp"
#include "netchaos/virtual_network.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <limits>
#include <optional>
#include <string_view>
#include <vector>

namespace {

struct Options {
    std::uint64_t packets{10000}, seed{42};
    std::size_t payload_bytes{128};
    netchaos::FaultProfile profile{};
    std::optional<std::filesystem::path> trace_path;
};

template <class T>
bool parse_integer(std::string_view text, T& value) {
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size();
}

bool parse_double(std::string_view text, double& value) {
    try {
        std::size_t consumed = 0;
        value = std::stod(std::string{text}, &consumed);
        return consumed == text.size();
    } catch (...) {
        return false;
    }
}

bool parse_nonnegative_milliseconds(std::string_view text,
                                    std::chrono::nanoseconds& output) {
    std::int64_t value = 0;
    if (!parse_integer(text, value) || value < 0 ||
        value > std::numeric_limits<std::int64_t>::max() / 1'000'000) {
        return false;
    }
    output = std::chrono::milliseconds{value};
    return true;
}

void usage() {
    std::cout
        << "NetChaosLab - deterministic multiplayer network fault simulator\n"
        << "Usage: netchaos-cli [--scenario FILE] [options]\n"
        << "  --packets N --payload-bytes N --seed N\n"
        << "  --loss P --duplicate P --corruption P --reorder P\n"
        << "  --latency-ms N --jitter-ms N --reorder-delay-ms N\n"
        << "  --bandwidth-kib N --max-packet-bytes N --trace PATH --help\n"
        << "Scenario values are loaded first; command-line options override them.\n";
}

bool find_scenario_path(int argc, char** argv,
                        std::optional<std::filesystem::path>& scenario_path) {
    for (int i = 1; i < argc; ++i) {
        if (std::string_view{argv[i]} != "--scenario") {
            continue;
        }
        if (scenario_path || i + 1 >= argc) {
            std::cerr << "invalid or repeated --scenario option\n";
            return false;
        }
        scenario_path = std::filesystem::path{argv[++i]};
    }
    return true;
}

void apply_scenario(const netchaos::Scenario& scenario, Options& options) {
    options.packets = scenario.packets;
    options.seed = scenario.seed;
    options.payload_bytes = scenario.payload_bytes;
    options.profile = scenario.profile;
}

bool parse(int argc, char** argv, Options& options) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument{argv[i]};
        if (argument == "--help") {
            usage();
            return false;
        }
        if (argument == "--scenario") {
            if (i + 1 >= argc) {
                std::cerr << "missing value for --scenario\n";
                return false;
            }
            ++i;
            continue;
        }
        if (i + 1 >= argc) {
            std::cerr << "missing value for " << argument << '\n';
            return false;
        }

        const std::string_view value{argv[++i]};
        if (argument == "--packets") {
            if (!parse_integer(value, options.packets)) return false;
        } else if (argument == "--payload-bytes") {
            if (!parse_integer(value, options.payload_bytes)) return false;
        } else if (argument == "--seed") {
            if (!parse_integer(value, options.seed)) return false;
        } else if (argument == "--loss") {
            if (!parse_double(value, options.profile.loss_rate)) return false;
        } else if (argument == "--duplicate") {
            if (!parse_double(value, options.profile.duplicate_rate)) return false;
        } else if (argument == "--corruption") {
            if (!parse_double(value, options.profile.corruption_rate)) return false;
        } else if (argument == "--reorder") {
            if (!parse_double(value, options.profile.reorder_rate)) return false;
        } else if (argument == "--latency-ms") {
            if (!parse_nonnegative_milliseconds(value, options.profile.base_latency)) return false;
        } else if (argument == "--jitter-ms") {
            if (!parse_nonnegative_milliseconds(value, options.profile.jitter)) return false;
        } else if (argument == "--reorder-delay-ms") {
            if (!parse_nonnegative_milliseconds(value, options.profile.reorder_delay)) return false;
        } else if (argument == "--bandwidth-kib") {
            std::uint64_t kib = 0;
            if (!parse_integer(value, kib) ||
                kib > std::numeric_limits<std::uint64_t>::max() / 1024ULL) return false;
            options.profile.bandwidth_bytes_per_second = kib * 1024ULL;
        } else if (argument == "--max-packet-bytes") {
            if (!parse_integer(value, options.profile.max_packet_bytes)) return false;
        } else if (argument == "--trace") {
            options.trace_path = std::filesystem::path{value};
        } else {
            std::cerr << "unknown option: " << argument << '\n';
            return false;
        }
    }
    return true;
}

} // namespace

int main(int argc, char** argv) {
    Options options;
    if (argc == 2 && std::string_view{argv[1]} == "--help") {
        usage();
        return 0;
    }

    std::optional<std::filesystem::path> scenario_path;
    if (!find_scenario_path(argc, argv, scenario_path)) {
        return 2;
    }
    if (scenario_path) {
        try {
            apply_scenario(netchaos::read_scenario_json(*scenario_path), options);
        } catch (const std::exception& error) {
            std::cerr << "scenario error: " << error.what() << '\n';
            return 2;
        }
    }

    if (!parse(argc, argv, options)) {
        return 2;
    }

    if (options.payload_bytes > options.profile.max_packet_bytes) {
        std::cerr << "payload size exceeds max packet size\n";
        return 2;
    }

    const auto max_safe_milliseconds =
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max() / 1'000'000);
    if (options.packets > max_safe_milliseconds) {
        std::cerr << "packet count exceeds the representable simulation time range\n";
        return 2;
    }

    try {
        netchaos::VirtualNetwork network{options.profile, options.seed};
        std::vector<netchaos::TraceEvent> trace;
        if (options.trace_path) {
            network.set_trace_sink([&trace](const auto& event) {
                trace.push_back(event);
            });
        }

        const std::vector<std::byte> payload(options.payload_bytes, std::byte{0x5A});
        constexpr auto packet_interval = std::chrono::microseconds{1000};
        for (std::uint64_t i = 0; i < options.packets; ++i) {
            netchaos::Packet packet;
            packet.id = i + 1;
            packet.source = 1;
            packet.destination = 2;
            packet.sequence = static_cast<std::uint32_t>(i);
            packet.payload = payload;
            (void)network.send(std::move(packet),
                               packet_interval * static_cast<std::int64_t>(i));
        }

        const auto deliveries = network.receive_ready(netchaos::SimTime::max());
        const auto& stats = network.stats();
        const auto offered = stats.submitted - stats.rejected;
        const double loss_percent =
            offered != 0
                ? 100.0 * static_cast<double>(stats.dropped) /
                      static_cast<double>(offered)
                : 0.0;

        std::vector<std::int64_t> latencies;
        latencies.reserve(deliveries.size());
        for (const auto& delivery : deliveries) {
            latencies.push_back((delivery.delivered_at - delivery.sent_at).count());
        }
        std::sort(latencies.begin(), latencies.end());

        const auto percentile_ms = [&latencies](double quantile) {
            if (latencies.empty()) return 0.0;
            const auto index = static_cast<std::size_t>(
                std::ceil(quantile * static_cast<double>(latencies.size()))) - 1U;
            return static_cast<double>(
                       latencies[std::min(index, latencies.size() - 1U)]) /
                   1e6;
        };

        double average_ms = 0.0;
        for (const auto latency : latencies) {
            average_ms += static_cast<double>(latency);
        }
        if (!latencies.empty()) {
            average_ms /= static_cast<double>(latencies.size()) * 1e6;
        }

        std::cout << "NetChaosLab simulation summary\n"
                  << "  seed: " << options.seed << "\n"
                  << "  submitted: " << stats.submitted << "\n"
                  << "  rejected: " << stats.rejected << "\n"
                  << "  delivered: " << stats.delivered << "\n"
                  << "  dropped: " << stats.dropped << " (" << loss_percent << "%)\n"
                  << "  duplicated: " << stats.duplicated << " scheduled copies\n"
                  << "  corrupted: " << stats.corrupted << "\n"
                  << "  bytes offered: " << stats.bytes_submitted << "\n"
                  << "  bytes received: " << stats.bytes_delivered << "\n"
                  << "  peak pending: " << stats.peak_pending << "\n"
                  << "  latency avg: " << average_ms << " ms\n"
                  << "  latency p50: " << percentile_ms(0.50) << " ms\n"
                  << "  latency p95: " << percentile_ms(0.95) << " ms\n"
                  << "  latency p99: " << percentile_ms(0.99) << " ms\n";

        if (options.trace_path) {
            netchaos::write_jsonl(trace, *options.trace_path);
            std::cout << "  trace: " << options.trace_path->string() << '\n';
        }
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 1;
    }

    return 0;
}
