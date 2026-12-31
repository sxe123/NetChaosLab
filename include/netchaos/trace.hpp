#pragma once
#include "netchaos/types.hpp"
#include <filesystem>
#include <iosfwd>
#include <vector>
namespace netchaos {
[[nodiscard]] const char* to_string(TraceKind kind) noexcept;
void write_jsonl(const std::vector<TraceEvent>& events,std::ostream& output);
void write_jsonl(const std::vector<TraceEvent>& events,const std::filesystem::path& path);
}
