#include "netchaos/trace.hpp"

#include <fstream>
#include <iomanip>
#include <ostream>
#include <stdexcept>

namespace netchaos {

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
}

void write_jsonl(const std::vector<TraceEvent>& events, const std::filesystem::path& path) {
    std::ofstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("cannot open trace output: " + path.string());
    write_jsonl(events, file);
    if (!file) throw std::runtime_error("failed while writing trace output: " + path.string());
}

} // namespace netchaos
