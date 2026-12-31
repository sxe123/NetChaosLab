#include "netchaos/endpoint_network.hpp"
#include "netchaos/virtual_network.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

struct Options {
    std::uint64_t packets{250000};
    std::size_t payload_bytes{128};
    std::uint64_t seed{20261231};
    std::uint32_t repetitions{3};
};

struct Measurement {
    std::int64_t elapsed_ns{};
    std::uint64_t delivered{};
    std::uint64_t bytes_delivered{};
    std::uint64_t queue_dropped{};
    std::uint64_t duplicate_queue_dropped{};
    std::uint64_t peak_pending_bytes{};
};

struct Case {
    const char* name;
    netchaos::FaultProfile profile;
};

template <class T>
bool parse_integer(std::string_view text, T& value) {
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc{} &&
           result.ptr == text.data() + text.size();
}

bool parse_options(int argc, char** argv, Options& options) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view option{argv[i]};
        if (option == "--help") {
            std::cout
                << "NetChaosLab benchmark\n"
                << "  --packets N       packets per repetition (default 250000)\n"
                << "  --payload-bytes N payload size (default 128)\n"
                << "  --seed N          base deterministic seed\n"
                << "  --repetitions N   measured repetitions, 1..100 (default 3)\n";
            return false;
        }
        if (i + 1 >= argc) {
            std::cerr << "missing value for " << option << '\n';
            return false;
        }
        const std::string_view value{argv[++i]};
        if (option == "--packets") {
            if (!parse_integer(value, options.packets)) return false;
        } else if (option == "--payload-bytes") {
            if (!parse_integer(value, options.payload_bytes)) return false;
        } else if (option == "--seed") {
            if (!parse_integer(value, options.seed)) return false;
        } else if (option == "--repetitions") {
            if (!parse_integer(value, options.repetitions)) return false;
        } else {
            std::cerr << "unknown option: " << option << '\n';
            return false;
        }
    }

    if (options.packets == 0U || options.payload_bytes == 0U ||
        options.repetitions == 0U || options.repetitions > 100U) {
        std::cerr << "packets and payload must be non-zero; repetitions must be in [1, 100]\n";
        return false;
    }

    const auto max_packets = static_cast<std::uint64_t>(
        std::numeric_limits<std::int64_t>::max() / 1'000'000);
    if (options.packets > max_packets) {
        std::cerr << "packet count exceeds the benchmark virtual-time range\n";
        return false;
    }
    if (options.payload_bytes > 1024U * 1024U) {
        std::cerr << "payload size must not exceed 1 MiB\n";
        return false;
    }
    constexpr std::uint64_t max_input_bytes = 128U * 1024U * 1024U;
    if (options.packets >
        max_input_bytes / static_cast<std::uint64_t>(options.payload_bytes)) {
        std::cerr << "per-run input payload must not exceed 128 MiB\n";
        return false;
    }
    return true;
}

Measurement measure(const Case& test_case, const Options& options,
                    std::uint64_t seed) {
    netchaos::FaultProfile profile = test_case.profile;
    profile.max_packet_bytes = options.payload_bytes;
    netchaos::VirtualNetwork network{profile, seed};
    const std::vector<std::byte> payload(
        options.payload_bytes, std::byte{0x5A});

    const auto start = std::chrono::steady_clock::now();
    constexpr std::int64_t packet_interval_ns = 1'000'000;

    for (std::uint64_t i = 0; i < options.packets; ++i) {
        netchaos::Packet packet;
        packet.id = i + 1U;
        packet.source = 1U;
        packet.destination = 2U;
        packet.sequence = static_cast<std::uint32_t>(i);
        packet.payload = payload;

        (void)network.send(
            std::move(packet),
            netchaos::SimTime{
                static_cast<std::int64_t>(i) * packet_interval_ns});
    }

    const auto deliveries = network.receive_ready(netchaos::SimTime::max());
    const auto stop = std::chrono::steady_clock::now();
    const auto elapsed =
        std::chrono::duration_cast<std::chrono::nanoseconds>(stop - start).count();

    const auto& stats = network.stats();
    const std::uint64_t accepted = stats.submitted - stats.rejected;
    if (stats.submitted != options.packets ||
        stats.dropped > accepted ||
        stats.queue_dropped < stats.duplicate_queue_dropped ||
        stats.queue_dropped - stats.duplicate_queue_dropped > stats.dropped ||
        stats.delivered != accepted - stats.dropped + stats.duplicated ||
        stats.delivered != deliveries.size() ||
        network.pending() != 0U ||
        network.pending_bytes() != 0U ||
        (profile.max_pending_packets != 0U &&
         stats.peak_pending > profile.max_pending_packets) ||
        (profile.max_pending_bytes != 0U &&
         stats.peak_pending_bytes > profile.max_pending_bytes)) {
        throw std::logic_error("benchmark run violated packet accounting invariants");
    }

    return Measurement{
        elapsed,
        stats.delivered,
        stats.bytes_delivered,
        stats.queue_dropped,
        stats.duplicate_queue_dropped,
        stats.peak_pending_bytes
    };
}

double median(std::vector<std::int64_t> values) {
    std::sort(values.begin(), values.end());
    const std::size_t middle = values.size() / 2U;
    if ((values.size() % 2U) != 0U) {
        return static_cast<double>(values[middle]);
    }
    return (static_cast<double>(values[middle - 1U]) +
            static_cast<double>(values[middle])) / 2.0;
}

Measurement measure_endpoint_grid(const Options& options,
                                 std::uint64_t seed) {
    constexpr std::size_t endpoints_per_side = 8U;
    netchaos::FaultProfile profile;
    profile.base_latency = netchaos::SimTime{0};
    profile.jitter = netchaos::SimTime{0};
    profile.reorder_delay = netchaos::SimTime{0};
    profile.max_packet_bytes = options.payload_bytes;

    netchaos::EndpointNetwork network{profile, seed};
    for (std::size_t source_index = 0U;
         source_index < endpoints_per_side; ++source_index) {
        for (std::size_t destination_index = 0U;
             destination_index < endpoints_per_side; ++destination_index) {
            const auto source =
                static_cast<netchaos::EndpointId>(source_index + 1U);
            const auto destination =
                static_cast<netchaos::EndpointId>(destination_index + 100U);
            network.set_link_profile(source, destination, profile);
        }
    }

    const std::vector<std::byte> payload(
        options.payload_bytes, std::byte{0x5A});
    const auto expected_bytes =
        options.packets * static_cast<std::uint64_t>(options.payload_bytes);
    constexpr std::int64_t packet_interval_ns = 1'000'000;

    const auto start = std::chrono::steady_clock::now();
    for (std::uint64_t i = 0U; i < options.packets; ++i) {
        const std::size_t route =
            static_cast<std::size_t>(i % (endpoints_per_side * endpoints_per_side));
        const auto source = static_cast<netchaos::EndpointId>(
            1U + route / endpoints_per_side);
        const auto destination = static_cast<netchaos::EndpointId>(
            100U + route % endpoints_per_side);

        netchaos::Packet packet;
        packet.id = i + 1U;
        packet.source = source;
        packet.destination = destination;
        packet.sequence = static_cast<std::uint32_t>(i);
        packet.payload = payload;
        (void)network.send(
            std::move(packet),
            netchaos::SimTime{
                static_cast<std::int64_t>(i) * packet_interval_ns});
    }

    const auto deliveries = network.receive_ready(netchaos::SimTime::max());
    const auto stop = std::chrono::steady_clock::now();
    const auto elapsed =
        std::chrono::duration_cast<std::chrono::nanoseconds>(stop - start).count();

    const auto stats = network.stats();
    if (stats.submitted != options.packets || stats.rejected != 0U ||
        stats.dropped != 0U || stats.duplicated != 0U ||
        stats.delivered != options.packets ||
        deliveries.size() != options.packets || network.pending() != 0U ||
        network.pending_bytes() != 0U ||
        stats.bytes_submitted != expected_bytes ||
        stats.bytes_delivered != expected_bytes || stats.queue_dropped != 0U ||
        stats.duplicate_queue_dropped != 0U ||
        (profile.max_pending_packets != 0U &&
         stats.peak_pending > profile.max_pending_packets) ||
        (profile.max_pending_bytes != 0U &&
         stats.peak_pending_bytes > profile.max_pending_bytes)) {
        throw std::logic_error(
            "endpoint benchmark violated packet accounting invariants");
    }

    for (std::size_t i = 1U; i < deliveries.size(); ++i) {
        if (deliveries[i - 1U].delivered_at > deliveries[i].delivered_at) {
            throw std::logic_error(
                "endpoint benchmark returned deliveries out of order");
        }
    }

    return Measurement{
        elapsed,
        stats.delivered,
        stats.bytes_delivered,
        stats.queue_dropped,
        stats.duplicate_queue_dropped,
        stats.peak_pending_bytes
    };
}

void run_endpoint_case(const Options& options) {
    // Warm up topology creation and the multi-route delivery merge.
    (void)measure_endpoint_grid(options, options.seed);

    std::vector<std::int64_t> durations;
    durations.reserve(options.repetitions);
    Measurement last{};

    for (std::uint32_t repetition = 0U; repetition < options.repetitions;
         ++repetition) {
        last = measure_endpoint_grid(options, options.seed);
        durations.push_back(last.elapsed_ns);
    }

    const double median_ns = median(durations);
    const double packets_per_second =
        median_ns > 0.0
            ? static_cast<double>(options.packets) * 1e9 / median_ns
            : 0.0;
    const double mib_per_second =
        median_ns > 0.0
            ? static_cast<double>(options.packets) *
                  static_cast<double>(options.payload_bytes) * 1e9 /
                  median_ns / (1024.0 * 1024.0)
            : 0.0;

    std::cout << "endpoint_grid_64_routes,"
              << options.packets << ','
              << options.payload_bytes << ','
              << options.repetitions << ','
              << static_cast<double>(*std::min_element(
                     durations.begin(), durations.end())) / 1e6 << ','
              << median_ns / 1e6 << ','
              << packets_per_second << ','
              << mib_per_second << ','
              << last.delivered << ','
              << last.bytes_delivered << ','
              << last.queue_dropped << ','
              << last.duplicate_queue_dropped << ','
              << last.peak_pending_bytes << '\n';
}

void run_case(const Case& test_case, const Options& options) {
    // One untimed pass reduces first-run effects in the measured samples.
    (void)measure(test_case, options, options.seed);

    std::vector<std::int64_t> durations;
    durations.reserve(options.repetitions);
    Measurement last{};

    for (std::uint32_t repetition = 0; repetition < options.repetitions;
         ++repetition) {
        last = measure(test_case, options, options.seed);
        durations.push_back(last.elapsed_ns);
    }

    const double median_ns = median(durations);
    const double packets_per_second =
        median_ns > 0.0
            ? static_cast<double>(options.packets) * 1e9 / median_ns
            : 0.0;
    const double mib_per_second =
        median_ns > 0.0
            ? static_cast<double>(options.packets) *
                  static_cast<double>(options.payload_bytes) * 1e9 /
                  median_ns / (1024.0 * 1024.0)
            : 0.0;

    std::cout << test_case.name << ','
              << options.packets << ','
              << options.payload_bytes << ','
              << options.repetitions << ','
              << static_cast<double>(*std::min_element(
                     durations.begin(), durations.end())) / 1e6 << ','
              << median_ns / 1e6 << ','
              << packets_per_second << ','
              << mib_per_second << ','
              << last.delivered << ','
              << last.bytes_delivered << ','
              << last.queue_dropped << ','
              << last.duplicate_queue_dropped << ','
              << last.peak_pending_bytes << '\n';
}

const char* compiler_name() noexcept {
#if defined(__clang__)
    return "Clang " __clang_version__;
#elif defined(_MSC_VER)
    return "MSVC";
#elif defined(__GNUC__)
    return "GCC " __VERSION__;
#else
    return "unknown";
#endif
}

const char* platform_name() noexcept {
#if defined(_WIN32)
    return "Windows";
#elif defined(__APPLE__)
    return "Apple";
#elif defined(__linux__)
    return "Linux";
#else
    return "unknown";
#endif
}

} // namespace

int main(int argc, char** argv) {
    Options options;
    if (!parse_options(argc, argv, options)) {
        return argc == 2 && std::string_view{argv[1]} == "--help" ? 0 : 2;
    }

    netchaos::FaultProfile baseline;
    baseline.base_latency = netchaos::SimTime{0};
    baseline.jitter = netchaos::SimTime{0};
    baseline.reorder_delay = netchaos::SimTime{0};

    netchaos::FaultProfile unstable_wifi;
    unstable_wifi.loss_rate = 0.02;
    unstable_wifi.duplicate_rate = 0.003;
    unstable_wifi.corruption_rate = 0.0005;
    unstable_wifi.reorder_rate = 0.04;
    unstable_wifi.base_latency = std::chrono::milliseconds{65};
    unstable_wifi.jitter = std::chrono::milliseconds{18};
    unstable_wifi.reorder_delay = std::chrono::milliseconds{110};

    netchaos::FaultProfile queue_limited;
    queue_limited.base_latency = std::chrono::milliseconds{100};
    queue_limited.jitter = netchaos::SimTime{0};
    queue_limited.reorder_delay = netchaos::SimTime{0};
    queue_limited.max_pending_packets = 1024U;

    netchaos::FaultProfile byte_queue_limited;
    byte_queue_limited.base_latency = std::chrono::milliseconds{100};
    byte_queue_limited.jitter = netchaos::SimTime{0};
    byte_queue_limited.reorder_delay = netchaos::SimTime{0};
    byte_queue_limited.max_pending_bytes = std::min<std::size_t>(
        128U * 1024U, options.payload_bytes * 1024U);

    netchaos::FaultProfile bandwidth_limited;
    bandwidth_limited.base_latency = netchaos::SimTime{0};
    bandwidth_limited.jitter = netchaos::SimTime{0};
    bandwidth_limited.reorder_delay = netchaos::SimTime{0};
    bandwidth_limited.bandwidth_bytes_per_second = 64U * 1024U;

    const std::vector<Case> cases{
        {"baseline", baseline},
        {"unstable_wifi", unstable_wifi},
        {"bandwidth_limited_64KiBps", bandwidth_limited},
        {"drop_tail_queue_1024_packets", queue_limited},
        {"drop_tail_queue_1K_packets_bytes", byte_queue_limited}
    };

    std::cerr << "# compiler: " << compiler_name() << '\n'
              << "# platform: " << platform_name() << '\n'
              << "# cplusplus: " << __cplusplus << '\n'
              << "# hardware_threads: "
              << std::thread::hardware_concurrency() << '\n'
              << "# build_mode: "
#ifdef NDEBUG
              << "release\n";
#else
              << "debug_or_unoptimized\n";
#endif

    std::cout << "case,packets,payload_bytes,repetitions,min_ms,median_ms,"
                 "submitted_packets_per_second,offered_MiB_per_second,"
                 "delivered_packets,delivered_bytes,queue_dropped,duplicate_queue_dropped,peak_pending_bytes\n";

    try {
        for (const auto& test_case : cases) {
            run_case(test_case, options);
        }
        run_endpoint_case(options);
    } catch (const std::exception& error) {
        std::cerr << "benchmark error: " << error.what() << '\n';
        return 1;
    }

    return 0;
}
