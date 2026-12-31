#pragma once

#include "netchaos/types.hpp"

#include <cstddef>
#include <filesystem>
#include <iosfwd>
#include <vector>

namespace netchaos {

// JSONL records are emitted in callback order. Their timestamps are virtual
// event times and are not necessarily monotonic in file order.
[[nodiscard]] const char* to_string(TraceKind kind) noexcept;
void write_jsonl(const std::vector<TraceEvent>& events, std::ostream& output);
void write_jsonl(const std::vector<TraceEvent>& events,
                 const std::filesystem::path& path);

// Reads the strict JSONL format produced by write_jsonl(). Blank lines are
// ignored; malformed, incomplete, duplicate, or unknown fields are rejected.
[[nodiscard]] std::vector<TraceEvent> read_jsonl(std::istream& input);
[[nodiscard]] std::vector<TraceEvent> read_jsonl(
    const std::filesystem::path& path);

// Replays recorded events in their original emission order. This is an event
// stream player, not a network simulator: traces do not contain payload bytes.
class TraceReplay {
public:
    explicit TraceReplay(std::vector<TraceEvent> events);

    // Returns the next event, or nullptr after the final event.
    [[nodiscard]] const TraceEvent* next() noexcept;
    void rewind() noexcept;

    [[nodiscard]] bool empty() const noexcept;
    [[nodiscard]] std::size_t position() const noexcept;
    [[nodiscard]] std::size_t remaining() const noexcept;
    [[nodiscard]] const std::vector<TraceEvent>& events() const noexcept;

private:
    std::vector<TraceEvent> events_;
    std::size_t position_{0};
};

} // namespace netchaos
