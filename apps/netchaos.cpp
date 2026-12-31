#include "netchaos/scenario.hpp"
#include "netchaos/summary.hpp"
#include "netchaos/trace.hpp"
#include "netchaos/virtual_network.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <locale>
#include <limits>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {

struct Options {
    std::uint64_t packets{10000}, seed{42};
    std::size_t payload_bytes{128};
    netchaos::FaultProfile profile{};
    std::optional<std::filesystem::path> trace_path;
    std::optional<std::filesystem::path> summary_json_path;
};

struct ReplayOptions {
    std::optional<std::filesystem::path> input_path;
    std::optional<std::filesystem::path> output_path;
    bool verbose{false};
};

bool same_output_destination(const std::filesystem::path& left,
                             const std::filesystem::path& right) {
    std::error_code equivalent_error;
    if (std::filesystem::equivalent(left, right, equivalent_error)) {
        return true;
    }

    std::error_code left_error;
    std::error_code right_error;
    const auto left_canonical =
        std::filesystem::weakly_canonical(left, left_error);
    const auto right_canonical =
        std::filesystem::weakly_canonical(right, right_error);
    if (!left_error && !right_error) {
        return left_canonical == right_canonical;
    }

    left_error.clear();
    right_error.clear();
    const auto left_absolute = std::filesystem::absolute(left, left_error);
    const auto right_absolute = std::filesystem::absolute(right, right_error);
    if (!left_error && !right_error) {
        return left_absolute.lexically_normal() ==
               right_absolute.lexically_normal();
    }
    return left.lexically_normal() == right.lexically_normal();
}

template <class T>
bool parse_integer(std::string_view text, T& value) {
    const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
    return result.ec == std::errc{} && result.ptr == text.data() + text.size();
}

bool parse_double(std::string_view text, double& value) {
    std::istringstream input{std::string{text}};
    input.imbue(std::locale::classic());
    if (!(input >> value) ||
        input.peek() != std::char_traits<char>::eof() ||
        !std::isfinite(value) || value < 0.0 || value > 1.0) {
        return false;
    }
    return true;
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
        << "  --loss-burst-enter P --loss-burst-exit P --loss-burst-rate P\n"
        << "  --latency-ms N --jitter-ms N --reorder-delay-ms N\n"
        << "  --bandwidth-kib N --max-packet-bytes N --max-pending-packets N --max-pending-bytes N --trace PATH\n"
        << "  --summary-json PATH writes a versioned machine-readable report.\n"
        << "Replay a recorded event stream:\n"
        << "  netchaos-cli --replay-trace FILE [--replay-output PATH] [--replay-verbose]\n"
        << "  --replay-verbose writes replayed JSONL events to stdout; summary goes to stderr.\n"
        << "Scenario values are loaded first; command-line options override them.\n";
}

bool has_replay_option(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument{argv[i]};
        if (argument == "--replay-trace" || argument == "--replay-output" ||
            argument == "--replay-verbose") {
            return true;
        }
    }
    return false;
}

bool parse_replay_options(int argc, char** argv, ReplayOptions& options) {
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument{argv[i]};
        if (argument == "--replay-verbose") {
            if (options.verbose) {
                std::cerr << "repeated --replay-verbose option\n";
                return false;
            }
            options.verbose = true;
        } else if (argument == "--replay-trace" ||
                   argument == "--replay-output") {
            if (i + 1 >= argc) {
                std::cerr << "missing value for " << argument << '\n';
                return false;
            }
            const std::filesystem::path value{argv[++i]};
            if (argument == "--replay-trace") {
                if (options.input_path) {
                    std::cerr << "repeated --replay-trace option\n";
                    return false;
                }
                options.input_path = value;
            } else {
                if (options.output_path) {
                    std::cerr << "repeated --replay-output option\n";
                    return false;
                }
                options.output_path = value;
            }
        } else {
            std::cerr << "option '" << argument
                      << "' cannot be combined with trace replay mode\n";
            return false;
        }
    }

    if (!options.input_path) {
        std::cerr << "--replay-trace FILE is required in replay mode\n";
        return false;
    }
    return true;
}

int run_trace_replay(const ReplayOptions& options) {
    try {
        netchaos::TraceReplay replay{
            netchaos::read_jsonl(*options.input_path)};

        // The enum declaration order is the stable index order used here.
        static constexpr std::array<const char*, 7> kind_names{
            "submitted", "dropped", "queued", "duplicated",
            "corrupted", "delivered", "rejected"
        };
        std::array<std::uint64_t, kind_names.size()> counts{};
        bool has_time = false;
        netchaos::SimTime minimum_time{};
        netchaos::SimTime maximum_time{};

        while (const netchaos::TraceEvent* event = replay.next()) {
            const auto kind_index =
                static_cast<std::size_t>(event->kind);
            if (kind_index < counts.size()) {
                ++counts[kind_index];
            }

            if (!has_time) {
                minimum_time = event->time;
                maximum_time = event->time;
                has_time = true;
            } else {
                minimum_time = std::min(minimum_time, event->time);
                maximum_time = std::max(maximum_time, event->time);
            }
        }

        if (options.output_path) {
            netchaos::write_jsonl(replay.events(), *options.output_path);
        }
        if (options.verbose) {
            // Keep stdout as valid JSONL when verbose replay is requested.
            netchaos::write_jsonl(replay.events(), std::cout);
        }

        std::ostream& summary = options.verbose ? std::cerr : std::cout;
        summary << "NetChaosLab trace replay summary\n"
                << "  input: " << options.input_path->string() << '\n'
                << "  events: " << replay.events().size() << '\n';

        for (std::size_t i = 0; i < kind_names.size(); ++i) {
            summary << "  " << kind_names[i] << ": " << counts[i] << '\n';
        }

        if (has_time) {
            summary << "  virtual time range: " << minimum_time.count()
                    << " .. " << maximum_time.count() << " ns\n";
        } else {
            summary << "  virtual time range: empty trace\n";
        }

        if (options.output_path) {
            summary << "  replay output: " << options.output_path->string() << '\n';
        }
        summary << "  playback: original event emission order; no wall-clock delays\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "replay error: " << error.what() << '\n';
        return 1;
    }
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
        } else if (argument == "--loss-burst-enter") {
            if (!parse_double(value, options.profile.loss_burst_enter_rate)) return false;
        } else if (argument == "--loss-burst-exit") {
            if (!parse_double(value, options.profile.loss_burst_exit_rate)) return false;
        } else if (argument == "--loss-burst-rate") {
            if (!parse_double(value, options.profile.loss_burst_rate)) return false;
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
        } else if (argument == "--max-pending-packets") {
            if (!parse_integer(value, options.profile.max_pending_packets)) return false;
        } else if (argument == "--max-pending-bytes") {
            if (!parse_integer(value, options.profile.max_pending_bytes)) return false;
        } else if (argument == "--trace") {
            options.trace_path = std::filesystem::path{value};
        } else if (argument == "--summary-json") {
            options.summary_json_path = std::filesystem::path{value};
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

    if (has_replay_option(argc, argv)) {
        ReplayOptions replay_options;
        if (!parse_replay_options(argc, argv, replay_options)) {
            return 2;
        }
        return run_trace_replay(replay_options);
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

    if (options.trace_path && options.summary_json_path &&
        same_output_destination(*options.trace_path, *options.summary_json_path)) {
        std::cerr << "trace and summary outputs must use different files\\n";
        return 2;
    }
    if (scenario_path && options.trace_path &&
        same_output_destination(*scenario_path, *options.trace_path)) {
        std::cerr << "trace output must not overwrite the input scenario\\n";
        return 2;
    }
    if (scenario_path && options.summary_json_path &&
        same_output_destination(*scenario_path, *options.summary_json_path)) {
        std::cerr << "summary output must not overwrite the input scenario\\n";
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
        const auto summary = netchaos::make_simulation_summary(
            options.seed, options.packets, options.payload_bytes, options.profile,
            network.stats(), deliveries);
        const auto& stats = summary.stats;
        const double loss_percent = summary.loss_rate * 100.0;
        const double average_ms = summary.latency.average_ns / 1e6;
        const auto nanoseconds_to_ms = [](std::uint64_t value) {
            return static_cast<double>(value) / 1e6;
        };
        const double p50_ms = nanoseconds_to_ms(summary.latency.p50_ns);
        const double p95_ms = nanoseconds_to_ms(summary.latency.p95_ns);
        const double p99_ms = nanoseconds_to_ms(summary.latency.p99_ns);

        std::cout << "NetChaosLab simulation summary\n"
                  << "  seed: " << options.seed << "\n"
                  << "  submitted: " << stats.submitted << "\n"
                  << "  rejected: " << stats.rejected << "\n"
                  << "  delivered: " << stats.delivered << "\n"
                  << "  dropped: " << stats.dropped << " (" << loss_percent << "%)\n"
                  << "  queue dropped: " << stats.queue_dropped << " (duplicate copies: "
                  << stats.duplicate_queue_dropped << ")\n"
                  << "  burst dropped: " << stats.burst_dropped << "\n"
                  << "  duplicated: " << stats.duplicated << " scheduled copies\n"
                  << "  corrupted: " << stats.corrupted << "\n"
                  << "  bytes offered: " << stats.bytes_submitted << "\n"
                  << "  bytes received: " << stats.bytes_delivered << "\n"
                  << "  peak pending: " << stats.peak_pending << "\n"
                  << "  peak pending bytes: " << stats.peak_pending_bytes << "\n"
                  << "  latency avg: " << average_ms << " ms\n"
                  << "  latency p50: " << p50_ms << " ms\n"
                  << "  latency p95: " << p95_ms << " ms\n"
                  << "  latency p99: " << p99_ms << " ms\n";

        if (options.trace_path) {
            netchaos::write_jsonl(trace, *options.trace_path);
            std::cout << "  trace: " << options.trace_path->string() << '\n';
        }
        if (options.summary_json_path) {
            netchaos::write_summary_json(summary, *options.summary_json_path);
            std::cout << "  summary JSON: " << options.summary_json_path->string() << '\n';
        }
    } catch (const std::exception& error) {
        std::cerr << "error: " << error.what() << '\n';
        return 1;
    }

    return 0;
}
