#include "netchaos/scenario.hpp"
#include "test_framework.hpp"

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <system_error>

NC_TEST(scenario_json_parses_numeric_options) {
    const auto scenario = netchaos::parse_scenario_json(
        R"({
            "packets": 25000,
            "payload_bytes": 1200,
            "seed": 777,
            "loss": 0.015,
            "duplicate": 0.001,
            "corruption": 0.002,
            "reorder": 0.03,
            "loss_burst_enter": 0.2,
            "loss_burst_exit": 0.4,
            "loss_burst_rate": 0.9,
            "latency_ms": 35,
            "jitter_ms": 25,
            "reorder_delay_ms": 90,
            "bandwidth_kib": 256,
            "max_packet_bytes": 2048
        })");

    NC_CHECK(scenario.packets == 25000);
    NC_CHECK(scenario.payload_bytes == 1200);
    NC_CHECK(scenario.seed == 777);
    NC_CHECK(scenario.profile.loss_rate == 0.015);
    NC_CHECK(scenario.profile.duplicate_rate == 0.001);
    NC_CHECK(scenario.profile.corruption_rate == 0.002);
    NC_CHECK(scenario.profile.reorder_rate == 0.03);
    NC_CHECK(scenario.profile.loss_burst_enter_rate == 0.2);
    NC_CHECK(scenario.profile.loss_burst_exit_rate == 0.4);
    NC_CHECK(scenario.profile.loss_burst_rate == 0.9);
    NC_CHECK(scenario.profile.base_latency.count() == 35000000);
    NC_CHECK(scenario.profile.jitter.count() == 25000000);
    NC_CHECK(scenario.profile.reorder_delay.count() == 90000000);
    NC_CHECK(scenario.profile.bandwidth_bytes_per_second == 256U * 1024U);
    NC_CHECK(scenario.profile.max_packet_bytes == 2048);
}

NC_TEST(scenario_json_keeps_defaults_for_omitted_fields) {
    const auto scenario = netchaos::parse_scenario_json(R"({"seed": 5})");

    NC_CHECK(scenario.seed == 5);
    NC_CHECK(scenario.packets == 10000);
    NC_CHECK(scenario.payload_bytes == 128);
    NC_CHECK(scenario.profile.loss_rate == 0.0);
    NC_CHECK(scenario.profile.loss_burst_enter_rate == 0.0);
    NC_CHECK(scenario.profile.loss_burst_exit_rate == 0.1);
    NC_CHECK(scenario.profile.loss_burst_rate == 1.0);
    NC_CHECK(scenario.profile.max_pending_packets == 0U);
    NC_CHECK(scenario.profile.base_latency.count() == 40000000);
}

NC_TEST(scenario_json_rejects_unknown_fields) {
    bool threw = false;
    try {
        (void)netchaos::parse_scenario_json(R"({"packetz": 10})");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    NC_CHECK(threw);
}

NC_TEST(scenario_json_rejects_duplicate_fields) {
    bool threw = false;
    try {
        (void)netchaos::parse_scenario_json(R"({"seed": 1, "seed": 2})");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    NC_CHECK(threw);
}

NC_TEST(scenario_json_rejects_fractional_integer_fields) {
    bool threw = false;
    try {
        (void)netchaos::parse_scenario_json(R"({"packets": 1.5})");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    NC_CHECK(threw);
}

NC_TEST(scenario_json_rejects_probabilities_outside_unit_interval) {
    bool threw = false;
    try {
        (void)netchaos::parse_scenario_json(R"({"loss": 1.01})");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    NC_CHECK(threw);
}

NC_TEST(scenario_json_rejects_trailing_commas_and_extra_content) {
    bool trailing_comma = false;
    bool extra_content = false;
    try {
        (void)netchaos::parse_scenario_json(R"({"seed": 1,})");
    } catch (const std::invalid_argument&) {
        trailing_comma = true;
    }
    try {
        (void)netchaos::parse_scenario_json(R"({"seed": 1} false)");
    } catch (const std::invalid_argument&) {
        extra_content = true;
    }
    NC_CHECK(trailing_comma);
    NC_CHECK(extra_content);
}

NC_TEST(scenario_json_rejects_payload_larger_than_maximum) {
    bool threw = false;
    try {
        (void)netchaos::parse_scenario_json(
            R"({"payload_bytes": 2048, "max_packet_bytes": 1024})");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    NC_CHECK(threw);
}

NC_TEST(scenario_json_accepts_escaped_ascii_field_names) {
    const auto scenario = netchaos::parse_scenario_json(R"({"se\u0065d": 11})");
    NC_CHECK(scenario.seed == 11);
}

NC_TEST(scenario_json_rejects_negative_unsigned_fields) {
    bool threw = false;
    try {
        (void)netchaos::parse_scenario_json(R"({"packets": -1})");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    NC_CHECK(threw);
}

NC_TEST(scenario_json_rejects_time_and_bandwidth_overflow) {
    bool time_threw = false;
    bool bandwidth_threw = false;
    try {
        (void)netchaos::parse_scenario_json(
            R"({"latency_ms": 18446744073709551615})");
    } catch (const std::invalid_argument&) {
        time_threw = true;
    }
    try {
        (void)netchaos::parse_scenario_json(
            R"({"bandwidth_kib": 18446744073709551615})");
    } catch (const std::invalid_argument&) {
        bandwidth_threw = true;
    }
    NC_CHECK(time_threw);
    NC_CHECK(bandwidth_threw);
}

NC_TEST(scenario_json_accepts_exponent_probabilities) {
    const auto scenario = netchaos::parse_scenario_json(R"({"loss": 1.5e-2})");
    NC_CHECK(scenario.profile.loss_rate > 0.0149);
    NC_CHECK(scenario.profile.loss_rate < 0.0151);
}

NC_TEST(scenario_file_reader_loads_a_saved_profile) {
    const auto path =
        std::filesystem::temp_directory_path() / "netchaoslab-scenario-test.json";
    {
        std::ofstream output(path, std::ios::binary);
        NC_CHECK(static_cast<bool>(output));
        output << R"({"packets": 123, "seed": 456, "loss": 0.25})";
        NC_CHECK(static_cast<bool>(output));
    }

    const auto scenario = netchaos::read_scenario_json(path);
    std::error_code error;
    (void)std::filesystem::remove(path, error);

    NC_CHECK(scenario.packets == 123);
    NC_CHECK(scenario.seed == 456);
    NC_CHECK(scenario.profile.loss_rate == 0.25);
}

NC_TEST(scenario_json_rejects_invalid_utf8_field_names) {
    const std::string invalid_key{"\xC0\xAF", 2};
    const std::string json = std::string{"{\""} + invalid_key + "\": 1}";
    bool threw = false;
    try {
        (void)netchaos::parse_scenario_json(json);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    NC_CHECK(threw);
}

NC_TEST(scenario_file_reader_rejects_oversized_files) {
    const auto path =
        std::filesystem::temp_directory_path() / "netchaoslab-scenario-oversized.json";
    {
        std::ofstream output(path, std::ios::binary);
        NC_CHECK(static_cast<bool>(output));
        const std::string block(8192U, ' ');
        for (std::size_t i = 0; i < 129U; ++i) {
            output.write(block.data(), static_cast<std::streamsize>(block.size()));
        }
        output.put(' ');
        NC_CHECK(static_cast<bool>(output));
    }

    bool threw = false;
    try {
        (void)netchaos::read_scenario_json(path);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    std::error_code error;
    (void)std::filesystem::remove(path, error);
    NC_CHECK(threw);
}

NC_TEST(scenario_json_rejects_invalid_burst_loss_probabilities) {
    const char* invalid_scenarios[] = {
        R"({"loss_burst_enter": -0.1})",
        R"({"loss_burst_exit": 1.1})",
        R"({"loss_burst_rate": 2})"
    };
    for (const auto* json : invalid_scenarios) {
        bool threw = false;
        try {
            (void)netchaos::parse_scenario_json(json);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        NC_CHECK(threw);
    }
}

NC_TEST(scenario_json_parses_max_pending_packets_queue_limit) {
    const auto scenario = netchaos::parse_scenario_json(
        R"({"max_pending_packets": 2048})");
    NC_CHECK(scenario.profile.max_pending_packets == 2048U);
}

NC_TEST(scenario_json_rejects_max_pending_packets_outside_size_t) {
    bool threw = false;
    try {
        (void)netchaos::parse_scenario_json(
            R"({"max_pending_packets": 18446744073709551615})");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    NC_CHECK(threw == (sizeof(std::size_t) < sizeof(std::uint64_t)));
}

NC_TEST(scenario_json_parses_and_defaults_max_pending_bytes) {
    const auto defaults = netchaos::parse_scenario_json(R"({"seed":9})");
    NC_CHECK(defaults.profile.max_pending_bytes == 0U);

    const auto configured = netchaos::parse_scenario_json(
        R"({"max_pending_bytes": 16384})");
    NC_CHECK(configured.profile.max_pending_bytes == 16384U);
}

NC_TEST(scenario_json_rejects_max_pending_bytes_outside_size_t) {
    bool threw = false;
    try {
        (void)netchaos::parse_scenario_json(
            R"({"max_pending_bytes": 18446744073709551615})");
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    NC_CHECK(threw == (sizeof(std::size_t) < sizeof(std::uint64_t)));
}
