#include "netchaos/trace.hpp"

#include <charconv>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <limits>
#include <locale>
#include <ostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_map>
#include <utility>

namespace netchaos {
namespace {

constexpr std::size_t max_trace_file_bytes = 64U * 1024U * 1024U;
constexpr std::size_t max_trace_line_bytes = 1024U * 1024U;
constexpr std::size_t max_trace_events = 1'000'000U;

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

        const auto second =
            static_cast<unsigned char>(text[position + 1U]);
        if ((second & 0xC0U) != 0x80U) {
            return false;
        }
        if ((first == 0xE0U && second < 0xA0U) ||
            (first == 0xEDU && second > 0x9FU) ||
            (first == 0xF0U && second < 0x90U) ||
            (first == 0xF4U && second > 0x8FU)) {
            return false;
        }

        for (std::size_t offset = 2U; offset < sequence_length; ++offset) {
            const auto continuation =
                static_cast<unsigned char>(text[position + offset]);
            if ((continuation & 0xC0U) != 0x80U) {
                return false;
            }
        }
        position += sequence_length;
    }
    return true;
}

class ClassicLocaleGuard {
public:
    explicit ClassicLocaleGuard(std::ostream& output)
        : output_(output),
          previous_(output.getloc()),
          previous_flags_(output.flags()),
          previous_fill_(output.fill()),
          previous_precision_(output.precision()),
          previous_width_(output.width()) {
        output_.imbue(std::locale::classic());
        output_.flags(std::ios_base::dec);
        output_.fill(' ');
        output_.width(0);
    }

    ~ClassicLocaleGuard() {
        output_.flags(previous_flags_);
        output_.fill(previous_fill_);
        output_.precision(previous_precision_);
        output_.width(previous_width_);
        try {
            output_.imbue(previous_);
        } catch (...) {
            // Destructors must not replace an active stream exception.
        }
    }

    ClassicLocaleGuard(const ClassicLocaleGuard&) = delete;
    ClassicLocaleGuard& operator=(const ClassicLocaleGuard&) = delete;

private:
    std::ostream& output_;
    std::locale previous_;
    std::ios_base::fmtflags previous_flags_;
    char previous_fill_;
    std::streamsize previous_precision_;
    std::streamsize previous_width_;
};

void validate_trace_event_utf8(const std::vector<TraceEvent>& events) {
    for (const auto& event : events) {
        if (!is_valid_utf8(event.detail)) {
            throw std::invalid_argument(
                "trace detail contains invalid UTF-8");
        }
    }
}

struct JsonValue {
    std::string value;
    bool is_string{false};
};

class JsonTraceParser {
public:
    explicit JsonTraceParser(std::string_view input) : input_(input) {}

    std::unordered_map<std::string, JsonValue> parse() {
        skip_space();
        expect('{');
        skip_space();

        std::unordered_map<std::string, JsonValue> fields;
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

            JsonValue value;
            if (position_ < input_.size() && input_[position_] == '"') {
                value.value = parse_string();
                value.is_string = true;
            } else {
                value.value = parse_integer();
            }

            if (!fields.emplace(key, std::move(value)).second) {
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
        throw std::invalid_argument("JSON at byte " +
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
                    fail("string contains invalid UTF-8");
                }
                return output;
            }
            if (ch < 0x20U) {
                fail("unescaped control character in string");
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

        fail("unterminated string");
    }

    std::string parse_integer() {
        const std::size_t start = position_;
        (void)consume('-');

        if (consume('0')) {
            if (position_ < input_.size() &&
                input_[position_] >= '0' && input_[position_] <= '9') {
                fail("leading zero in integer");
            }
        } else {
            if (position_ >= input_.size() ||
                input_[position_] < '1' || input_[position_] > '9') {
                fail("expected a JSON integer");
            }
            while (position_ < input_.size() &&
                   input_[position_] >= '0' && input_[position_] <= '9') {
                ++position_;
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

const JsonValue& require_field(
    const std::unordered_map<std::string, JsonValue>& fields,
    const char* name, bool must_be_string) {
    const auto found = fields.find(name);
    if (found == fields.end()) {
        throw std::invalid_argument(std::string("missing field '") + name + "'");
    }
    if (found->second.is_string != must_be_string) {
        throw std::invalid_argument(std::string("field '") + name +
                                    (must_be_string ? "' must be a JSON string"
                                                    : "' must be a JSON integer"));
    }
    return found->second;
}

template <typename T>
T parse_integer_field(const JsonValue& field, const char* name) {
    T value{};
    const auto result = std::from_chars(
        field.value.data(), field.value.data() + field.value.size(), value);
    if (result.ec != std::errc{} ||
        result.ptr != field.value.data() + field.value.size()) {
        throw std::invalid_argument(std::string("field '") + name +
                                    "' is outside its supported integer range");
    }
    return value;
}

TraceKind parse_kind(const std::string& value) {
    if (value == "submitted") return TraceKind::submitted;
    if (value == "dropped") return TraceKind::dropped;
    if (value == "queued") return TraceKind::queued;
    if (value == "duplicated") return TraceKind::duplicated;
    if (value == "corrupted") return TraceKind::corrupted;
    if (value == "delivered") return TraceKind::delivered;
    if (value == "rejected") return TraceKind::rejected;
    throw std::invalid_argument("unknown trace kind '" + value + "'");
}

TraceEvent parse_trace_line(std::string_view line) {
    const auto fields = JsonTraceParser{line}.parse();
    static constexpr const char* allowed[] = {
        "kind", "time_ns", "packet_id", "source", "destination",
        "sequence", "payload_size", "detail"
    };

    for (const auto& field : fields) {
        bool known = false;
        for (const char* name : allowed) {
            if (field.first == name) {
                known = true;
                break;
            }
        }
        if (!known) {
            throw std::invalid_argument("unknown field '" + field.first + "'");
        }
    }

    const auto& kind = require_field(fields, "kind", true);
    const auto& time = require_field(fields, "time_ns", false);
    const auto& packet_id = require_field(fields, "packet_id", false);
    const auto& source = require_field(fields, "source", false);
    const auto& destination = require_field(fields, "destination", false);
    const auto& sequence = require_field(fields, "sequence", false);
    const auto& payload_size = require_field(fields, "payload_size", false);
    const auto& detail = require_field(fields, "detail", true);

    const auto parsed_source = parse_integer_field<std::uint64_t>(source, "source");
    const auto parsed_destination =
        parse_integer_field<std::uint64_t>(destination, "destination");
    const auto parsed_sequence =
        parse_integer_field<std::uint64_t>(sequence, "sequence");
    const auto parsed_payload_size =
        parse_integer_field<std::uint64_t>(payload_size, "payload_size");

    if (parsed_source > std::numeric_limits<EndpointId>::max()) {
        throw std::invalid_argument("field 'source' exceeds the endpoint ID range");
    }
    if (parsed_destination > std::numeric_limits<EndpointId>::max()) {
        throw std::invalid_argument(
            "field 'destination' exceeds the endpoint ID range");
    }
    if (parsed_sequence > std::numeric_limits<std::uint32_t>::max()) {
        throw std::invalid_argument("field 'sequence' exceeds the uint32 range");
    }
    if (parsed_payload_size >
        static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max())) {
        throw std::invalid_argument("field 'payload_size' exceeds the size_t range");
    }

    return TraceEvent{
        parse_kind(kind.value),
        SimTime{parse_integer_field<std::int64_t>(time, "time_ns")},
        parse_integer_field<std::uint64_t>(packet_id, "packet_id"),
        static_cast<EndpointId>(parsed_source),
        static_cast<EndpointId>(parsed_destination),
        static_cast<std::uint32_t>(parsed_sequence),
        static_cast<std::size_t>(parsed_payload_size),
        detail.value
    };
}

bool is_blank_line(const std::string& line) noexcept {
    for (const char ch : line) {
        if (ch != ' ' && ch != '\t' && ch != '\n' && ch != '\r') {
            return false;
        }
    }
    return true;
}

} // namespace

const char* to_string(TraceKind kind) noexcept {
    switch (kind) {
    case TraceKind::submitted: return "submitted";
    case TraceKind::dropped: return "dropped";
    case TraceKind::queued: return "queued";
    case TraceKind::duplicated: return "duplicated";
    case TraceKind::corrupted: return "corrupted";
    case TraceKind::delivered: return "delivered";
    case TraceKind::rejected: return "rejected";
    }
    return "unknown";
}

void write_jsonl(const std::vector<TraceEvent>& events, std::ostream& output) {
    validate_trace_event_utf8(events);
    ClassicLocaleGuard locale_guard{output};

    for (const auto& event : events) {
        output << "{\"kind\":\"" << to_string(event.kind)
               << "\",\"time_ns\":" << event.time.count()
               << ",\"packet_id\":" << event.packet_id
               << ",\"source\":" << event.source
               << ",\"destination\":" << event.destination
               << ",\"sequence\":" << event.sequence
               << ",\"payload_size\":" << event.payload_size
               << ",\"detail\":\"";
        for (const char ch : event.detail) {
            switch (ch) {
            case '\\': output << "\\\\"; break;
            case '"': output << "\\\""; break;
            case '\n': output << "\\n"; break;
            case '\r': output << "\\r"; break;
            case '\t': output << "\\t"; break;
            default:
                if (static_cast<unsigned char>(ch) < 0x20U) {
                    output << "\\u" << std::hex << std::setw(4) << std::setfill('0')
                           << static_cast<unsigned int>(static_cast<unsigned char>(ch))
                           << std::dec << std::setfill(' ');
                } else {
                    output << ch;
                }
            }
        }
        output << "\"}\n";
    }
    if (!output) {
        throw std::runtime_error("failed while writing trace JSONL stream");
    }
}

void write_jsonl(const std::vector<TraceEvent>& events,
                 const std::filesystem::path& path) {
    validate_trace_event_utf8(events);
    std::ofstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("cannot open trace output: " + path.string());
    write_jsonl(events, file);
}

std::vector<TraceEvent> read_jsonl(std::istream& input) {
    std::vector<TraceEvent> events;
    std::string line;
    std::size_t line_number = 0;
    std::size_t total_bytes = 0;

    while (std::getline(input, line)) {
        ++line_number;
        if (line.size() > max_trace_line_bytes) {
            throw std::invalid_argument("trace JSONL line " +
                                        std::to_string(line_number) +
                                        " exceeds the 1 MiB limit");
        }
        const std::size_t line_bytes = line.size() + 1U;
        if (line_bytes > max_trace_file_bytes - total_bytes) {
            throw std::invalid_argument("trace JSONL exceeds the 64 MiB limit");
        }
        total_bytes += line_bytes;

        if (is_blank_line(line)) {
            continue;
        }
        if (events.size() >= max_trace_events) {
            throw std::invalid_argument("trace JSONL exceeds the 1,000,000 event limit");
        }

        try {
            events.push_back(parse_trace_line(line));
        } catch (const std::exception& error) {
            throw std::invalid_argument("trace JSONL line " +
                                        std::to_string(line_number) + ": " +
                                        error.what());
        }
    }

    if (input.bad()) {
        throw std::runtime_error("failed while reading trace JSONL stream");
    }
    return events;
}

std::vector<TraceEvent> read_jsonl(const std::filesystem::path& path) {
    std::error_code error;
    const auto size = std::filesystem::file_size(path, error);
    if (!error && size > max_trace_file_bytes) {
        throw std::invalid_argument("trace file exceeds the 64 MiB size limit");
    }

    std::ifstream file(path, std::ios::binary);
    if (!file) {
        throw std::runtime_error("cannot open trace input: " + path.string());
    }
    return read_jsonl(file);
}

TraceReplay::TraceReplay(std::vector<TraceEvent> events)
    : events_(std::move(events)) {}

const TraceEvent* TraceReplay::next() noexcept {
    if (position_ >= events_.size()) {
        return nullptr;
    }
    return &events_[position_++];
}

void TraceReplay::rewind() noexcept {
    position_ = 0;
}

bool TraceReplay::empty() const noexcept {
    return position_ >= events_.size();
}

std::size_t TraceReplay::position() const noexcept {
    return position_;
}

std::size_t TraceReplay::remaining() const noexcept {
    return events_.size() - position_;
}

const std::vector<TraceEvent>& TraceReplay::events() const noexcept {
    return events_;
}

} // namespace netchaos
