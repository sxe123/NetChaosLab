#include "netchaos/trace.hpp"
#include "test_framework.hpp"

#include <filesystem>
#include <fstream>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

NC_TEST(trace_is_json_lines_and_escapes_details) {
    const std::vector<netchaos::TraceEvent> events{
        {netchaos::TraceKind::dropped, netchaos::SimTime{12}, 5, 1, 2, 9, 128,
         "bad \"packet\"\nline"}
    };
    std::ostringstream output;
    netchaos::write_jsonl(events, output);
    const auto text = output.str();
    NC_CHECK(text.find("\"kind\":\"dropped\"") != std::string::npos);
    NC_CHECK(text.find("bad \\\"packet\\\"\\nline") != std::string::npos);
    NC_CHECK(text.back() == '\n');
}

NC_TEST(trace_jsonl_round_trips_all_event_kinds_and_escaped_detail) {
    std::string detail{"quote \" slash \\\nline\t"};
    detail.push_back('\x01');
    const std::vector<netchaos::TraceEvent> original{
        {netchaos::TraceKind::submitted, netchaos::SimTime{-9}, 1, 10, 20, 3, 64, detail},
        {netchaos::TraceKind::dropped, netchaos::SimTime{2}, 2, 10, 20, 4, 64, "loss"},
        {netchaos::TraceKind::queued, netchaos::SimTime{3}, 3, 10, 20, 5, 64, "queued"},
        {netchaos::TraceKind::duplicated, netchaos::SimTime{4}, 4, 10, 20, 6, 64, "copy"},
        {netchaos::TraceKind::corrupted, netchaos::SimTime{5}, 5, 10, 20, 7, 64, "bit"},
        {netchaos::TraceKind::delivered, netchaos::SimTime{6}, 6, 10, 20, 8, 64, "done"},
        {netchaos::TraceKind::rejected, netchaos::SimTime{7}, 7, 10, 20, 9, 65, "oversize"}
    };

    std::ostringstream output;
    netchaos::write_jsonl(original, output);
    std::istringstream input{output.str()};
    const auto loaded = netchaos::read_jsonl(input);

    NC_CHECK(loaded.size() == original.size());
    for (std::size_t i = 0; i < original.size(); ++i) {
        NC_CHECK(loaded[i].kind == original[i].kind);
        NC_CHECK(loaded[i].time == original[i].time);
        NC_CHECK(loaded[i].packet_id == original[i].packet_id);
        NC_CHECK(loaded[i].source == original[i].source);
        NC_CHECK(loaded[i].destination == original[i].destination);
        NC_CHECK(loaded[i].sequence == original[i].sequence);
        NC_CHECK(loaded[i].payload_size == original[i].payload_size);
        NC_CHECK(loaded[i].detail == original[i].detail);
    }
}

NC_TEST(trace_jsonl_accepts_blank_lines_and_a_final_line_without_newline) {
    std::istringstream input{
        "\r\n  \n"
        R"({"kind":"queued","time_ns":-5,"packet_id":18446744073709551615,"source":1,"destination":4294967295,"sequence":4294967295,"payload_size":0,"detail":"last line"})"};
    const auto events = netchaos::read_jsonl(input);

    NC_CHECK(events.size() == 1);
    NC_CHECK(events.front().time.count() == -5);
    NC_CHECK(events.front().packet_id == UINT64_MAX);
    NC_CHECK(events.front().destination == UINT32_MAX);
    NC_CHECK(events.front().sequence == UINT32_MAX);
    NC_CHECK(events.front().detail == "last line");
}

NC_TEST(trace_jsonl_decodes_unicode_surrogate_pairs) {
    std::istringstream input{
        R"({"kind":"submitted","time_ns":0,"packet_id":1,"source":1,"destination":2,"sequence":1,"payload_size":0,"detail":"rocket \uD83D\uDE80"})"};
    const auto events = netchaos::read_jsonl(input);
    NC_CHECK(events.size() == 1);
    NC_CHECK(events.front().detail == "rocket \xF0\x9F\x9A\x80");
}

NC_TEST(trace_jsonl_rejects_invalid_schema_and_numbers) {
    const auto rejected = [](const std::string& contents) {
        std::istringstream input{contents};
        try {
            (void)netchaos::read_jsonl(input);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };

    const std::string valid =
        R"({"kind":"queued","time_ns":0,"packet_id":1,"source":1,"destination":2,"sequence":1,"payload_size":0,"detail":""})";
    NC_CHECK(!rejected(valid));
    NC_CHECK(rejected(
        R"({"kind":"mystery","time_ns":0,"packet_id":1,"source":1,"destination":2,"sequence":1,"payload_size":0,"detail":""})"));
    NC_CHECK(rejected(
        R"({"kind":"queued","kind":"queued","time_ns":0,"packet_id":1,"source":1,"destination":2,"sequence":1,"payload_size":0,"detail":""})"));
    NC_CHECK(rejected(
        R"({"kind":"queued","time_ns":0,"packet_id":1,"source":1,"destination":2,"sequence":1,"payload_size":0})"));
    NC_CHECK(rejected(
        R"({"kind":"queued","time_ns":0,"packet_id":1,"source":1,"destination":2,"sequence":1,"payload_size":0,"detail":"","extra":1})"));
    NC_CHECK(rejected(
        R"({"kind":"queued","time_ns":0,"packet_id":1,"source":1,"destination":2,"sequence":1.5,"payload_size":0,"detail":""})"));
    NC_CHECK(rejected(
        R"({"kind":"queued","time_ns":9223372036854775808,"packet_id":1,"source":1,"destination":2,"sequence":1,"payload_size":0,"detail":""})"));
    NC_CHECK(rejected(
        R"({"kind":"queued","time_ns":0,"packet_id":1,"source":4294967296,"destination":2,"sequence":1,"payload_size":0,"detail":""})"));
    NC_CHECK(rejected(
        R"({"kind":"queued","time_ns":0,"packet_id":1,"source":1,"destination":2,"sequence":1,"payload_size":0,"detail":"bad\q"})"));
    NC_CHECK(rejected(
        R"({"kind":"queued","time_ns":0,"packet_id":1,"source":1,"destination":2,"sequence":1,"payload_size":0,"detail":"\uD800"})"));
}

NC_TEST(trace_jsonl_reports_the_line_number_of_invalid_records) {
    std::istringstream input{
        "\n"
        R"({"kind":"queued","time_ns":0,"packet_id":1,"source":1,"destination":2,"sequence":1,"payload_size":0,"detail":""})"
        "\n"
        R"({"kind":"unknown","time_ns":0,"packet_id":1,"source":1,"destination":2,"sequence":1,"payload_size":0,"detail":""})"};
    bool contains_line_number = false;
    try {
        (void)netchaos::read_jsonl(input);
    } catch (const std::invalid_argument& error) {
        contains_line_number =
            std::string{error.what()}.find("line 3") != std::string::npos;
    }
    NC_CHECK(contains_line_number);
}

NC_TEST(trace_jsonl_file_reader_loads_a_saved_trace) {
    const auto path =
        std::filesystem::temp_directory_path() / "netchaoslab-trace-reader-test.jsonl";
    const std::vector<netchaos::TraceEvent> original{
        {netchaos::TraceKind::delivered, netchaos::SimTime{77}, 99, 5, 6, 7, 8,
         "file read"}
    };
    netchaos::write_jsonl(original, path);
    const auto loaded = netchaos::read_jsonl(path);
    std::error_code error;
    (void)std::filesystem::remove(path, error);

    NC_CHECK(loaded.size() == 1);
    NC_CHECK(loaded.front().packet_id == 99);
    NC_CHECK(loaded.front().detail == "file read");
}

NC_TEST(trace_replay_preserves_record_order_and_can_rewind) {
    std::vector<netchaos::TraceEvent> events{
        {netchaos::TraceKind::submitted, netchaos::SimTime{30}, 1, 1, 2, 1, 1, ""},
        {netchaos::TraceKind::queued, netchaos::SimTime{10}, 1, 1, 2, 1, 1, ""},
        {netchaos::TraceKind::delivered, netchaos::SimTime{20}, 1, 1, 2, 1, 1, ""}
    };
    netchaos::TraceReplay replay{std::move(events)};

    NC_CHECK(replay.position() == 0);
    NC_CHECK(replay.remaining() == 3);
    NC_CHECK(!replay.empty());
    NC_CHECK(replay.next()->kind == netchaos::TraceKind::submitted);
    NC_CHECK(replay.position() == 1);
    NC_CHECK(replay.next()->time == netchaos::SimTime{10});
    NC_CHECK(replay.next()->kind == netchaos::TraceKind::delivered);
    NC_CHECK(replay.empty());
    NC_CHECK(replay.remaining() == 0);
    NC_CHECK(replay.next() == nullptr);

    replay.rewind();
    NC_CHECK(replay.position() == 0);
    NC_CHECK(replay.next()->kind == netchaos::TraceKind::submitted);
}

NC_TEST(trace_reader_accepts_an_empty_stream) {
    std::istringstream input;
    const auto events = netchaos::read_jsonl(input);
    netchaos::TraceReplay replay{events};

    NC_CHECK(events.empty());
    NC_CHECK(replay.empty());
    NC_CHECK(replay.next() == nullptr);
}

NC_TEST(trace_reader_rejects_invalid_utf8_sequences) {
    const std::string prefix =
        "{\"kind\":\"submitted\",\"time_ns\":0,\"packet_id\":1,"
        "\"source\":1,\"destination\":2,\"sequence\":1,"
        "\"payload_size\":0,\"detail\":\"";
    const std::string suffix = "\"}\n";

    const std::vector<std::string> invalid_sequences{
        std::string{"\xC0\xAF", 2},       // Overlong two-byte sequence.
        std::string{"\xED\xA0\x80", 3}, // UTF-8 encoded surrogate.
        std::string{"\xF4\x90\x80\x80", 4}, // Above U+10FFFF.
        std::string{"\xE2\x82", 2}      // Truncated three-byte sequence.
    };

    for (const auto& invalid : invalid_sequences) {
        std::istringstream input{prefix + invalid + suffix};
        bool threw = false;
        try {
            (void)netchaos::read_jsonl(input);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        NC_CHECK(threw);
    }
}

NC_TEST(trace_writer_rejects_invalid_utf8_before_writing_any_records) {
    netchaos::TraceEvent valid;
    valid.kind = netchaos::TraceKind::submitted;
    valid.detail = "valid";

    netchaos::TraceEvent invalid;
    invalid.kind = netchaos::TraceKind::queued;
    invalid.detail = std::string{"\xC0\xAF", 2};

    std::ostringstream output;
    bool threw = false;
    try {
        netchaos::write_jsonl({valid, invalid}, output);
    } catch (const std::invalid_argument&) {
        threw = true;
    }

    NC_CHECK(threw);
    NC_CHECK(output.str().empty());
}

NC_TEST(trace_path_writer_preserves_existing_file_when_utf8_is_invalid) {
    const auto path =
        std::filesystem::temp_directory_path() / "netchaoslab-invalid-trace-test.jsonl";
    {
        std::ofstream initial(path, std::ios::binary);
        NC_CHECK(static_cast<bool>(initial));
        initial << "preserve this content";
        NC_CHECK(static_cast<bool>(initial));
    }

    netchaos::TraceEvent invalid;
    invalid.kind = netchaos::TraceKind::submitted;
    invalid.detail = std::string{"\xC0\xAF", 2};

    bool threw = false;
    try {
        netchaos::write_jsonl({invalid}, path);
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
    NC_CHECK(contents == "preserve this content");
}

namespace {

class GroupingPunctuation : public std::numpunct<char> {
protected:
    char do_decimal_point() const override { return ','; }
    char do_thousands_sep() const override { return '_'; }
    std::string do_grouping() const override { return "\3"; }
};

} // namespace

NC_TEST(trace_jsonl_uses_unlocalized_numbers_and_restores_stream_state) {
    netchaos::TraceEvent event;
    event.kind = netchaos::TraceKind::submitted;
    event.time = netchaos::SimTime{123456789};
    event.packet_id = 123456789U;
    event.source = 12345U;
    event.destination = 54321U;
    event.sequence = 67890U;
    event.payload_size = 123456U;
    event.detail = "locale";

    std::ostringstream output;
    const std::locale custom_locale(
        std::locale::classic(), new GroupingPunctuation);
    output.imbue(custom_locale);
    output.setf(std::ios_base::hex, std::ios_base::basefield);
    output.fill('#');
    output.width(12);
    const auto original_flags = output.flags();

    netchaos::write_jsonl({event}, output);
    const std::string json = output.str();

    NC_CHECK(json.find("\"time_ns\":123456789") != std::string::npos);
    NC_CHECK(json.find("\"packet_id\":123456789") != std::string::npos);
    NC_CHECK(json.find("\"payload_size\":123456") != std::string::npos);
    NC_CHECK(json.find("123_456") == std::string::npos);
    NC_CHECK(output.getloc() == custom_locale);
    NC_CHECK(output.flags() == original_flags);
    NC_CHECK(output.fill() == '#');
    NC_CHECK(output.width() == 12);
}
