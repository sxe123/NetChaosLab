#include "netchaos/trace.hpp"
#include <fstream>
#include <iomanip>
#include <ostream>
#include <stdexcept>
namespace netchaos {
const char* to_string(TraceKind k) noexcept {switch(k){case TraceKind::submitted:return "submitted";case TraceKind::dropped:return "dropped";case TraceKind::queued:return "queued";case TraceKind::duplicated:return "duplicated";case TraceKind::corrupted:return "corrupted";case TraceKind::delivered:return "delivered";case TraceKind::rejected:return "rejected";}return "unknown";}
void write_jsonl(const std::vector<TraceEvent>& events,std::ostream& out){
 for(const auto& e:events){out<<"{\"kind\":\""<<to_string(e.kind)<<"\",\"time_ns\":"<<e.time.count()<<",\"packet_id\":"<<e.packet_id<<",\"source\":"<<e.source<<",\"destination\":"<<e.destination<<",\"sequence\":"<<e.sequence<<",\"payload_size\":"<<e.payload_size<<",\"detail\":\"";
  for(char c:e.detail){switch(c){case '\\\\':out<<"\\\\\\\\";break;case '"':out<<"\\\\\"";break;case '\\n':out<<"\\\\n";break;case '\\r':out<<"\\\\r";break;case '\\t':out<<"\\\\t";break;default:if(static_cast<unsigned char>(c)<0x20U)out<<"?";else out<<c;}}
  out<<"\"}\n";
 }
}
void write_jsonl(const std::vector<TraceEvent>& e,const std::filesystem::path& p){std::ofstream f(p,std::ios::binary);if(!f)throw std::runtime_error("cannot open trace output: "+p.string());write_jsonl(e,f);if(!f)throw std::runtime_error("failed writing trace output: "+p.string());}
}
