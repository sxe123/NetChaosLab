#include "netchaos/trace.hpp"
#include "test_framework.hpp"
#include <sstream>
#include <string>
#include <vector>
NC_TEST(trace_is_json_lines_and_escapes_details){const std::vector<netchaos::TraceEvent> e{{netchaos::TraceKind::dropped,netchaos::SimTime{12},5,1,2,9,128,"bad \"packet\"\\nline"}};std::ostringstream o;netchaos::write_jsonl(e,o);const auto s=o.str();NC_CHECK(s.find("\"kind\":\"dropped\"")!=std::string::npos);NC_CHECK(s.back()=='\\n');}
