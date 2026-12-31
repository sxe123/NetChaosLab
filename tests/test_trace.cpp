#include "netchaos/trace.hpp"
#include "test_framework.hpp"

#include <sstream>
#include <string>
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
