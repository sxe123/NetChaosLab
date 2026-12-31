#include "netchaos/scenario.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <fstream>
#include <limits>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace netchaos {
namespace {

constexpr std::size_t max_scenario_json_bytes = 1024U * 1024U;

bool is_valid_utf8(std::string_view text) noexcept {
    std::size_t position = 0;
    while (position < text.size()) {
        const auto first = static_cast<unsigned char>(text[position]);
        if (first <= 0x7FU) {
            ++position;
            continue;
        }
        std::size_t sequence_length = 0;
        if (first >= 0xC2U && first <= 0xDFU) {
            sequence_length = 2U;
        } else if (first >= 0xE0U && first <= 0xEFU) {
            sequence_length = 3U;
        } else if (first >= 0xF0U && first <= 0xF4U) {
            sequence_length = 4U;
        } else {
            return false;
        }
        if (sequence_length > text.size() - position) {
            return false;
        }
        const auto second = static_cast<unsigned char>(text[position + 1U]);
        if ((second & 0xC0U) != 0x80U) return false;
        if ((first == 0xE0U && second < 0xA0U) ||
            (first == 0xEDU && second > 0x9FU) ||
            (first == 0xF0U && second < 0x90U) ||
            (first == 0xF4U && second > 0x8FU)) return false;
        for (std::size_t offset = 2U; offset < sequence_length; ++offset) {
            const auto continuation = static_cast<unsigned char>(
                text[position + offset]);
            if ((continuation & 0xC0U) != 0x80U) return false;
        }
        position += sequence_length;
    }
    return true;
}

class JsonScenarioParser {
public:
    explicit JsonScenarioParser(std::string_view input) : input_(input) {}

    std::unordered_map<std::string, std::string> parse() {
        skip_space();
        expect('{');
        skip_space();

        std::unordered_map<std::string, std::string> fields;
        if (consume('}')) {
            finish();
            return fields;
        }

        for (;;) {
            skip_space();
            const std::string key = parse_string();
            skip_space();
            expect(':');
            skip_space();
            const std::string value = parse_number();

            if (!fields.emplace(key, value).second) {
                fail("duplicate field '" + key + "'");
            }

            skip_space();
            if (consume('}')) {
                break;
            }
            expect(',');
        }

        finish();
        return fields;
    }

private:
    [[noreturn]] void fail(const std::string& message) const {
        throw std::invalid_argument("scenario JSON at byte " +
                                    std::to_string(position_) + ": " + message);
    }

    void skip_space() {
        while (position_ < input_.size()) {
            const char ch = input_[position_];
            if (ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r') {
                break;
            }
            ++position_;
        }
    }

    bool consume(char expected) {
        if (position_ < input_.size() && input_[position_] == expected) {
            ++position_;
            return true;
        }
        return false;
    }

    void expect(char expected) {
        if (!consume(expected)) {
            fail(std::string("expected '") + expected + "'");
        }
    }

    static int hex_value(char ch) noexcept {
        if (ch >= '0' && ch <= '9') return ch - '0';
        if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
        if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
        return -1;
    }

    std::uint32_t parse_hex4() {
        if (input_.size() - position_ < 4U) {
            fail("incomplete unicode escape");
        }

        std::uint32_t value = 0;
        for (unsigned int i = 0; i < 4U; ++i) {
            const int digit = hex_value(input_[position_++]);
            if (digit < 0) {
                fail("invalid unicode escape");
            }
            value = (value << 4U) | static_cast<std::uint32_t>(digit);
        }
        return value;
    }

    static void append_utf8(std::string& output, std::uint32_t codepoint) {
        if (codepoint <= 0x7FU) {
            output.push_back(static_cast<char>(codepoint));
        } else if (codepoint <= 0x7FFU) {
            output.push_back(static_cast<char>(0xC0U | (codepoint >> 6U)));
            output.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
        } else if (codepoint <= 0xFFFFU) {
            output.push_back(static_cast<char>(0xE0U | (codepoint >> 12U)));
            output.push_back(static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3FU)));
            output.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
        } else {
            output.push_back(static_cast<char>(0xF0U | (codepoint >> 18U)));
            output.push_back(static_cast<char>(0x80U | ((codepoint >> 12U) & 0x3FU)));
            output.push_back(static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3FU)));
            output.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
        }
    }

    std::string parse_string() {
        expect('"');
        std::string output;

        while (position_ < input_.size()) {
            const unsigned char ch =
                static_cast<unsigned char>(input_[position_++]);

            if (ch == static_cast<unsigned char>('"')) {
                if (!is_valid_utf8(output)) {
                    fail("field name contains invalid UTF-8");
                }
                return output;
            }
            if (ch < 0x20U) {
                fail("unescaped control character in field name");
            }
            if (ch != static_cast<unsigned char>('\\')) {
                output.push_back(static_cast<char>(ch));
                continue;
            }

            if (position_ >= input_.size()) {
                fail("incomplete string escape");
            }

            const char escaped = input_[position_++];
            switch (escaped) {
            case '"': output.push_back('"'); break;
            case '\\': output.push_back('\\'); break;
            case '/': output.push_back('/'); break;
            case 'b': output.push_back('\b'); break;
            case 'f': output.push_back('\f'); break;
            case 'n': output.push_back('\n'); break;
            case 'r': output.push_back('\r'); break;
            case 't': output.push_back('\t'); break;
            case 'u': {
                std::uint32_t codepoint = parse_hex4();
                if (codepoint >= 0xD800U && codepoint <= 0xDBFFU) {
                    if (input_.size() - position_ < 6U ||
                        input_[position_] != '\\' || input_[position_ + 1U] != 'u') {
                        fail("high surrogate must be followed by a low surrogate");
                    }
                    position_ += 2U;
                    const std::uint32_t low = parse_hex4();
                    if (low < 0xDC00U || low > 0xDFFFU) {
                        fail("invalid low surrogate");
                    }
                    codepoint = 0x10000U + ((codepoint - 0xD800U) << 10U) +
                                (low - 0xDC00U);
                } else if (codepoint >= 0xDC00U && codepoint <= 0xDFFFU) {
                    fail("unexpected low surrogate");
                }
                append_utf8(output, codepoint);
                break;
            }
            default:
                fail("invalid string escape");
            }
        }

        fail("unterminated field name");
    }

    std::string parse_number() {
        const std::size_t start = position_;
        (void)consume('-');

        if (consume('0')) {
            if (position_ < input_.size() &&
                input_[position_] >= '0' && input_[position_] <= '9') {
                fail("leading zero in number");
            }
        } else {
            if (position_ >= input_.size() ||
                input_[position_] < '1' || input_[position_] > '9') {
                fail("scenario values must be JSON numbers");
            }
            while (position_ < input_.size() &&
                   input_[position_] >= '0' && input_[position_] <= '9') {
                ++position_;
            }
        }

        if (consume('.')) {
            const std::size_t fraction_start = position_;
            while (position_ < input_.size() &&
                   input_[position_] >= '0' && input_[position_] <= '9') {
                ++position_;
            }
            if (position_ == fraction_start) {
                fail("fraction requires at least one digit");
            }
        }

        if (position_ < input_.size() &&
            (input_[position_] == 'e' || input_[position_] == 'E')) {
            ++position_;
            if (position_ < input_.size() &&
                (input_[position_] == '+' || input_[position_] == '-')) {
                ++position_;
            }
            const std::size_t exponent_start = position_;
            while (position_ < input_.size() &&
                   input_[position_] >= '0' && input_[position_] <= '9') {
                ++position_;
            }
            if (position_ == exponent_start) {
                fail("exponent requires at least one digit");
            }
        }

        return std::string(input_.substr(start, position_ - start));
    }

    void finish() {
        skip_space();
        if (position_ != input_.size()) {
            fail("unexpected content after JSON object");
        }
    }

    std::string_view input_;
    std::size_t position_{0};
};

std::uint64_t parse_unsigned(const std::string& value, const char* field) {
    std::uint64_t parsed = 0;
    const auto result =
        std::from_chars(value.data(), value.data() + value.size(), parsed);
    if (result.ec != std::errc{} || result.ptr != value.data() + value.size()) {
        throw std::invalid_argument(std::string("scenario field '") + field +
                                    "' must be a non-negative integer");
    }
    return parsed;
}

double parse_probability(const std::string& value, const char* field) {
    // Use the classic locale so JSON decimal points are independent of the
    // user's regional settings. This also keeps compatibility with GCC 10,
    // whose standard library may not provide floating-point from_chars.
    std::istringstream input(value);
    input.imbue(std::locale::classic());

    double parsed = 0.0;
    if (!(input >> parsed) ||
        input.peek() != std::char_traits<char>::eof() ||
        !std::isfinite(parsed) || parsed < 0.0 || parsed > 1.0) {
        throw std::invalid_argument(std::string("scenario field '") + field +
                                    "' must be a finite JSON number in [0, 1]");
    }
    return parsed;
}

std::uint64_t parse_milliseconds(const std::string& value, const char* field) {
    const auto parsed = parse_unsigned(value, field);
    const auto maximum = static_cast<std::uint64_t>(
        std::numeric_limits<std::int64_t>::max() / 1'000'000);
    if (parsed > maximum) {
        throw std::invalid_argument(std::string("scenario field '") + field +
                                    "' exceeds the nanosecond time range");
    }
    return parsed;
}

} // namespace

Scenario parse_scenario_json(std::string_view json) {
    if (json.size() > max_scenario_json_bytes) {
        throw std::invalid_argument("scenario JSON exceeds the 1 MiB size limit");
    }

    const auto fields = JsonScenarioParser{json}.parse();
    Scenario scenario;

    for (const auto& field : fields) {
        const auto& key = field.first;
        const auto& value = field.second;

        if (key == "packets") {
            scenario.packets = parse_unsigned(value, "packets");
        } else if (key == "seed") {
            scenario.seed = parse_unsigned(value, "seed");
        } else if (key == "payload_bytes") {
            const auto parsed = parse_unsigned(value, "payload_bytes");
            if (parsed > static_cast<std::uint64_t>(
                             std::numeric_limits<std::size_t>::max())) {
                throw std::invalid_argument("scenario field 'payload_bytes' is too large");
            }
            scenario.payload_bytes = static_cast<std::size_t>(parsed);
        } else if (key == "max_packet_bytes") {
            const auto parsed = parse_unsigned(value, "max_packet_bytes");
            if (parsed == 0 || parsed > static_cast<std::uint64_t>(
                                           std::numeric_limits<std::size_t>::max())) {
                throw std::invalid_argument(
                    "scenario field 'max_packet_bytes' must fit size_t and be greater than zero");
            }
            scenario.profile.max_packet_bytes = static_cast<std::size_t>(parsed);
        } else if (key == "max_pending_packets") {
            const auto parsed = parse_unsigned(value, "max_pending_packets");
            if (parsed > static_cast<std::uint64_t>(
                             std::numeric_limits<std::size_t>::max())) {
                throw std::invalid_argument(
                    "scenario field 'max_pending_packets' must fit size_t");
            }
            scenario.profile.max_pending_packets = static_cast<std::size_t>(parsed);
        } else if (key == "max_pending_bytes") {
            const auto parsed = parse_unsigned(value, "max_pending_bytes");
            if (parsed > static_cast<std::uint64_t>(
                             std::numeric_limits<std::size_t>::max())) {
                throw std::invalid_argument(
                    "scenario field 'max_pending_bytes' must fit size_t");
            }
            scenario.profile.max_pending_bytes = static_cast<std::size_t>(parsed);
        } else if (key == "loss") {
            scenario.profile.loss_rate = parse_probability(value, "loss");
        } else if (key == "duplicate") {
            scenario.profile.duplicate_rate = parse_probability(value, "duplicate");
        } else if (key == "corruption") {
            scenario.profile.corruption_rate = parse_probability(value, "corruption");
        } else if (key == "reorder") {
            scenario.profile.reorder_rate = parse_probability(value, "reorder");
        } else if (key == "loss_burst_enter") {
            scenario.profile.loss_burst_enter_rate =
                parse_probability(value, "loss_burst_enter");
        } else if (key == "loss_burst_exit") {
            scenario.profile.loss_burst_exit_rate =
                parse_probability(value, "loss_burst_exit");
        } else if (key == "loss_burst_rate") {
            scenario.profile.loss_burst_rate =
                parse_probability(value, "loss_burst_rate");
        } else if (key == "latency_ms") {
            scenario.profile.base_latency =
                std::chrono::milliseconds{parse_milliseconds(value, "latency_ms")};
        } else if (key == "jitter_ms") {
            scenario.profile.jitter =
                std::chrono::milliseconds{parse_milliseconds(value, "jitter_ms")};
        } else if (key == "reorder_delay_ms") {
            scenario.profile.reorder_delay =
                std::chrono::milliseconds{parse_milliseconds(value, "reorder_delay_ms")};
        } else if (key == "bandwidth_kib") {
            const auto parsed = parse_unsigned(value, "bandwidth_kib");
            if (parsed > std::numeric_limits<std::uint64_t>::max() / 1024ULL) {
                throw std::invalid_argument("scenario field 'bandwidth_kib' is too large");
            }
            scenario.profile.bandwidth_bytes_per_second = parsed * 1024ULL;
        } else {
            throw std::invalid_argument("unknown scenario field '" + key + "'");
        }
    }

    if (scenario.payload_bytes > scenario.profile.max_packet_bytes) {
        throw std::invalid_argument(
            "scenario payload_bytes exceeds max_packet_bytes");
    }
    return scenario;
}

Scenario read_scenario_json(const std::filesystem::path& path) {
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (!error && size > 1024U * 1024U) {
        throw std::invalid_argument("scenario file exceeds the 1 MiB size limit");
    }

    std::ifstream input(path, std::ios::binary);
    if (!input) {
        throw std::runtime_error("cannot open scenario file: " + path.string());
    }

    std::string contents;
    contents.reserve(!error ? static_cast<std::size_t>(size) : 4096U);
    char buffer[8192];
    for (;;) {
        const std::size_t remaining =
            max_scenario_json_bytes + 1U - contents.size();
        const std::size_t request = std::min(sizeof(buffer), remaining);
        input.read(buffer, static_cast<std::streamsize>(request));
        const std::streamsize bytes_read = input.gcount();
        if (bytes_read > 0) {
            contents.append(buffer, static_cast<std::size_t>(bytes_read));
        }
        if (contents.size() > max_scenario_json_bytes) {
            throw std::invalid_argument("scenario file exceeds the 1 MiB size limit");
        }
        if (input.bad()) {
            throw std::runtime_error("failed while reading scenario file: " + path.string());
        }
        if (input.eof()) {
            break;
        }
        if (input.fail()) {
            throw std::runtime_error("failed while reading scenario file: " + path.string());
        }
    }
    return parse_scenario_json(contents);
}

} // namespace netchaos
