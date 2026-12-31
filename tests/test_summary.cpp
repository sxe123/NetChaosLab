#include "netchaos/summary.hpp"
#include "test_framework.hpp"

#include <limits>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

NC_TEST(summary_reports_counts_loss_and_nearest_rank_latency_percentiles) {
    netchaos::FaultProfile profile;
    profile.loss_rate = 0.25;
    profile.base_latency = netchaos::SimTime{12};

    netchaos::NetworkStats stats;
    stats.submitted = 5;
    stats.rejected = 1;
    stats.dropped = 1;
    stats.delivered = 4;
    stats.duplicated = 1;
    stats.corrupted = 1;
    stats.bytes_submitted = 500;
    stats.bytes_delivered = 400;
    stats.peak_pending = 7;

    const std::vector<netchaos::Delivery> deliveries{
        {{1, 1, 2, 1, std::vector<std::byte>(100U, std::byte{0})}, netchaos::SimTime{0}, netchaos::SimTime{40}},
        {{2, 1, 2, 2, std::vector<std::byte>(100U, std::byte{0})}, netchaos::SimTime{0}, netchaos::SimTime{10}},
        {{3, 1, 2, 3, std::vector<std::byte>(100U, std::byte{0})}, netchaos::SimTime{0}, netchaos::SimTime{30}},
        {{4, 1, 2, 4, std::vector<std::byte>(100U, std::byte{0})}, netchaos::SimTime{0}, netchaos::SimTime{20}}
    };

    const auto summary = netchaos::make_simulation_summary(
        1234, 5, 100, profile, stats, deliveries);

    NC_CHECK(summary.schema_version == 1);
    NC_CHECK(summary.seed == 1234);
    NC_CHECK(summary.requested_packets == 5);
    NC_CHECK(summary.accepted_packets == 4);
    NC_CHECK(summary.loss_rate == 0.25);
    NC_CHECK(summary.latency.sample_count == 4);
    NC_CHECK(summary.latency.min_ns == 10);
    NC_CHECK(summary.latency.max_ns == 40);
    NC_CHECK(summary.latency.average_ns == 25.0);
    NC_CHECK(summary.latency.p50_ns == 20);
    NC_CHECK(summary.latency.p95_ns == 40);
    NC_CHECK(summary.latency.p99_ns == 40);

    std::ostringstream output;
    netchaos::write_summary_json(summary, output);
    const std::string json = output.str();
    NC_CHECK(json.find("\"schema_version\": 1") != std::string::npos);
    NC_CHECK(json.find("\"duplicate_copies_scheduled\": 1") != std::string::npos);
    NC_CHECK(json.find("\"loss_rate\": 0.25") != std::string::npos);
    NC_CHECK(json.find("\"p95_ns\": 40") != std::string::npos);
    NC_CHECK(json.find("null") == std::string::npos);
}

NC_TEST(summary_uses_null_latency_fields_when_no_packets_are_delivered) {
    netchaos::NetworkStats stats;
    stats.submitted = 3;
    stats.dropped = 3;

    const auto summary = netchaos::make_simulation_summary(
        9, 3, 64, netchaos::FaultProfile{}, stats, {});
    NC_CHECK(summary.accepted_packets == 3);
    NC_CHECK(summary.loss_rate == 1.0);
    NC_CHECK(summary.latency.sample_count == 0);
    NC_CHECK(summary.latency.average_ns == 0.0);

    std::ostringstream output;
    netchaos::write_summary_json(summary, output);
    const std::string json = output.str();
    NC_CHECK(json.find("\"min_ns\": null") != std::string::npos);
    NC_CHECK(json.find("\"average_ns\": null") != std::string::npos);
    NC_CHECK(json.find("\"p99_ns\": null") != std::string::npos);
}

NC_TEST(summary_handles_the_full_signed_virtual_time_distance) {
    netchaos::Delivery delivery;
    delivery.sent_at = netchaos::SimTime::min();
    delivery.delivered_at = netchaos::SimTime::max();
    netchaos::NetworkStats stats;
    stats.submitted = 1;
    stats.delivered = 1;

    const auto summary = netchaos::make_simulation_summary(
        1, 1, 0, netchaos::FaultProfile{}, stats, {delivery});
    NC_CHECK(summary.latency.sample_count == 1);
    NC_CHECK(summary.latency.min_ns == std::numeric_limits<std::uint64_t>::max());
    NC_CHECK(summary.latency.max_ns == std::numeric_limits<std::uint64_t>::max());
}

NC_TEST(summary_rejects_a_delivery_timestamp_before_send_time) {
    netchaos::Delivery delivery;
    delivery.sent_at = netchaos::SimTime{10};
    delivery.delivered_at = netchaos::SimTime{9};
    netchaos::NetworkStats stats;
    stats.submitted = 1;
    stats.delivered = 1;

    bool threw = false;
    try {
        (void)netchaos::make_simulation_summary(
            1, 1, 0, netchaos::FaultProfile{}, stats, {delivery});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    NC_CHECK(threw);
}

NC_TEST(summary_rejects_invalid_profiles_and_inconsistent_network_counters) {
    netchaos::FaultProfile invalid_profile;
    invalid_profile.loss_rate = 1.5;
    bool invalid_profile_rejected = false;
    try {
        (void)netchaos::make_simulation_summary(
            1, 0, 0, invalid_profile, netchaos::NetworkStats{}, {});
    } catch (const std::invalid_argument&) {
        invalid_profile_rejected = true;
    }
    NC_CHECK(invalid_profile_rejected);

    netchaos::NetworkStats inconsistent_stats;
    inconsistent_stats.submitted = 1;
    inconsistent_stats.rejected = 2;
    bool inconsistent_stats_rejected = false;
    try {
        (void)netchaos::make_simulation_summary(
            1, 1, 0, netchaos::FaultProfile{}, inconsistent_stats, {});
    } catch (const std::invalid_argument&) {
        inconsistent_stats_rejected = true;
    }
    NC_CHECK(inconsistent_stats_rejected);
}

NC_TEST(summary_rejects_incomplete_delivery_samples) {
    netchaos::NetworkStats stats;
    stats.submitted = 2;
    stats.delivered = 2;

    netchaos::Delivery one_delivery;
    one_delivery.sent_at = netchaos::SimTime{0};
    one_delivery.delivered_at = netchaos::SimTime{10};

    bool threw = false;
    try {
        (void)netchaos::make_simulation_summary(
            1, 2, 0, netchaos::FaultProfile{}, stats, {one_delivery});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    NC_CHECK(threw);
}

NC_TEST(summary_rejects_inconsistent_delivered_byte_totals) {
    netchaos::NetworkStats stats;
    stats.submitted = 1;
    stats.delivered = 1;
    stats.bytes_delivered = 2;

    netchaos::Delivery delivery;
    delivery.packet.payload = {std::byte{1}, std::byte{2}, std::byte{3}};
    delivery.sent_at = netchaos::SimTime{0};
    delivery.delivered_at = netchaos::SimTime{1};

    bool threw = false;
    try {
        (void)netchaos::make_simulation_summary(
            1, 1, 3, netchaos::FaultProfile{}, stats, {delivery});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    NC_CHECK(threw);
}

NC_TEST(summary_writer_rejects_mutated_invalid_summary_objects) {
    netchaos::NetworkStats stats;
    const auto valid = netchaos::make_simulation_summary(
        1, 0, 0, netchaos::FaultProfile{}, stats, {});

    auto invalid_version = valid;
    invalid_version.schema_version = 2;
    bool version_rejected = false;
    try {
        std::ostringstream output;
        netchaos::write_summary_json(invalid_version, output);
    } catch (const std::invalid_argument&) {
        version_rejected = true;
    }
    NC_CHECK(version_rejected);

    auto invalid_loss = valid;
    invalid_loss.loss_rate = std::numeric_limits<double>::quiet_NaN();
    bool loss_rejected = false;
    try {
        std::ostringstream output;
        netchaos::write_summary_json(invalid_loss, output);
    } catch (const std::invalid_argument&) {
        loss_rejected = true;
    }
    NC_CHECK(loss_rejected);
}

NC_TEST(summary_rejects_requested_count_and_corruption_counter_mismatches) {
    netchaos::NetworkStats stats;
    stats.submitted = 2;
    stats.delivered = 2;

    bool requested_count_rejected = false;
    try {
        (void)netchaos::make_simulation_summary(
            1, 3, 0, netchaos::FaultProfile{}, stats,
            {netchaos::Delivery{}, netchaos::Delivery{}});
    } catch (const std::invalid_argument&) {
        requested_count_rejected = true;
    }
    NC_CHECK(requested_count_rejected);

    stats.corrupted = 3;
    bool corruption_count_rejected = false;
    try {
        (void)netchaos::make_simulation_summary(
            1, 2, 0, netchaos::FaultProfile{}, stats,
            {netchaos::Delivery{}, netchaos::Delivery{}});
    } catch (const std::invalid_argument&) {
        corruption_count_rejected = true;
    }
    NC_CHECK(corruption_count_rejected);
}

NC_TEST(summary_path_writer_preserves_existing_file_when_summary_is_invalid) {
    const auto path =
        std::filesystem::temp_directory_path() / "netchaoslab-invalid-summary-test.json";
    {
        std::ofstream initial(path, std::ios::binary);
        NC_CHECK(static_cast<bool>(initial));
        initial << "preserve this report";
        NC_CHECK(static_cast<bool>(initial));
    }

    netchaos::NetworkStats stats;
    auto invalid = netchaos::make_simulation_summary(
        1, 0, 0, netchaos::FaultProfile{}, stats, {});
    invalid.schema_version = 99;

    bool threw = false;
    try {
        netchaos::write_summary_json(invalid, path);
    } catch (const std::invalid_argument&) {
        threw = true;
    }

    std::ifstream input(path, std::ios::binary);
    const std::string contents{
        std::istreambuf_iterator<char>{input},
        std::istreambuf_iterator<char>{}};
    std::error_code error;
    (void)std::filesystem::remove(path, error);

    NC_CHECK(threw);
    NC_CHECK(contents == "preserve this report");
}

namespace {

class CommaDecimalPunctuation : public std::numpunct<char> {
protected:
    char do_decimal_point() const override { return ','; }
    char do_thousands_sep() const override { return '_'; }
    std::string do_grouping() const override { return "\3"; }
};

} // namespace

NC_TEST(summary_json_uses_json_number_format_under_custom_stream_locale) {
    netchaos::NetworkStats stats;
    stats.submitted = 4;
    stats.dropped = 1;
    stats.delivered = 3;

    std::vector<netchaos::Delivery> deliveries(3);
    for (auto& delivery : deliveries) {
        delivery.sent_at = netchaos::SimTime{0};
        delivery.delivered_at = netchaos::SimTime{1};
    }

    const auto summary = netchaos::make_simulation_summary(
        1, 4, 0, netchaos::FaultProfile{}, stats, deliveries);

    std::ostringstream output;
    const std::locale custom_locale(
        std::locale::classic(), new CommaDecimalPunctuation);
    output.imbue(custom_locale);
    output.setf(std::ios_base::hex, std::ios_base::basefield);
    output.fill('#');
    output.width(12);

    netchaos::write_summary_json(summary, output);
    const std::string json = output.str();

    NC_CHECK(json.find("\"loss_rate\": 0.25") != std::string::npos);
    NC_CHECK(json.find("\"submitted\": 4") != std::string::npos);
    NC_CHECK(json.find("0,25") == std::string::npos);
    NC_CHECK(json.find("4_") == std::string::npos);
    NC_CHECK(output.getloc() == custom_locale);
    NC_CHECK((output.flags() & std::ios_base::basefield) ==
             std::ios_base::hex);
    NC_CHECK(output.fill() == '#');
    NC_CHECK(output.width() == 12);
}

NC_TEST(summary_rejects_invalid_burst_loss_profile_probabilities) {
    netchaos::FaultProfile profile;
    profile.loss_burst_enter_rate = 1.2;
    netchaos::NetworkStats stats;

    bool threw = false;
    try {
        (void)netchaos::make_simulation_summary(
            1U, 0U, 0U, profile, stats, {});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    NC_CHECK(threw);
}

NC_TEST(summary_json_includes_gilbert_elliott_profile_settings) {
    netchaos::FaultProfile profile;
    profile.loss_burst_enter_rate = 0.2;
    profile.loss_burst_exit_rate = 0.4;
    profile.loss_burst_rate = 0.9;

    const auto summary = netchaos::make_simulation_summary(
        1U, 0U, 0U, profile, netchaos::NetworkStats{}, {});
    std::ostringstream output;
    netchaos::write_summary_json(summary, output);
    const std::string json = output.str();

    NC_CHECK(json.find("\"loss_burst_enter_rate\": 0.20000000000000001") != std::string::npos ||
             json.find("\"loss_burst_enter_rate\": 0.2") != std::string::npos);
    NC_CHECK(json.find("\"loss_burst_exit_rate\": 0.40000000000000002") != std::string::npos ||
             json.find("\"loss_burst_exit_rate\": 0.4") != std::string::npos);
    NC_CHECK(json.find("\"loss_burst_rate\": 0.90000000000000002") != std::string::npos ||
             json.find("\"loss_burst_rate\": 0.9") != std::string::npos);
}

NC_TEST(summary_json_reports_the_burst_dropped_packet_counter) {
    netchaos::NetworkStats stats;
    const auto summary = netchaos::make_simulation_summary(
        1U, 0U, 0U, netchaos::FaultProfile{}, stats, {});
    std::ostringstream output;
    netchaos::write_summary_json(summary, output);
    NC_CHECK(output.str().find("\"burst_dropped\": 0") != std::string::npos);
}

NC_TEST(summary_json_reports_queue_overflow_and_duplicate_copy_counters) {
    netchaos::NetworkStats stats;
    stats.submitted = 1U;
    stats.delivered = 1U;
    stats.queue_dropped = 1U;
    stats.duplicate_queue_dropped = 1U;

    netchaos::Delivery delivery;
    delivery.packet.id = 1U;
    delivery.sent_at = netchaos::SimTime{0};
    delivery.delivered_at = netchaos::SimTime{40};

    const auto summary = netchaos::make_simulation_summary(
        1U, 1U, 0U, netchaos::FaultProfile{}, stats, {delivery});
    std::ostringstream output;
    netchaos::write_summary_json(summary, output);
    const std::string json = output.str();

    NC_CHECK(json.find("\"max_pending_packets\": 0") != std::string::npos);
    NC_CHECK(json.find("\"max_pending_bytes\": 0") != std::string::npos);
    NC_CHECK(json.find("\"peak_pending_bytes\": 0") != std::string::npos);
    NC_CHECK(json.find("\"queue_dropped\": 1") != std::string::npos);
    NC_CHECK(json.find("\"duplicate_queue_dropped\": 1") != std::string::npos);
    NC_CHECK(json.find("\"dropped\": 0") != std::string::npos);
}

NC_TEST(summary_rejects_inconsistent_duplicate_queue_drop_counter) {
    netchaos::NetworkStats stats;
    stats.duplicate_queue_dropped = 1U;

    bool threw = false;
    try {
        (void)netchaos::make_simulation_summary(
            1U, 0U, 0U, netchaos::FaultProfile{}, stats, {});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    NC_CHECK(threw);
}

NC_TEST(summary_json_reports_byte_queue_capacity_and_peak_pending_bytes) {
    netchaos::FaultProfile profile;
    profile.max_pending_bytes = 4096U;
    netchaos::NetworkStats stats;
    stats.peak_pending_bytes = 2048U;

    const auto summary = netchaos::make_simulation_summary(
        1U, 0U, 0U, profile, stats, {});
    std::ostringstream output;
    netchaos::write_summary_json(summary, output);
    const std::string json = output.str();

    NC_CHECK(json.find("\"max_pending_bytes\": 4096") != std::string::npos);
    NC_CHECK(json.find("\"peak_pending_bytes\": 2048") != std::string::npos);
}

NC_TEST(summary_rejects_peak_byte_usage_above_configured_capacity) {
    netchaos::FaultProfile profile;
    profile.max_pending_bytes = 4U;
    netchaos::NetworkStats stats;
    stats.peak_pending_bytes = 5U;

    bool threw = false;
    try {
        (void)netchaos::make_simulation_summary(
            1U, 0U, 0U, profile, stats, {});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    NC_CHECK(threw);
}
