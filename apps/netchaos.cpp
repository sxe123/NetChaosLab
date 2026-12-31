#include "netchaos/trace.hpp"
#include "netchaos/virtual_network.hpp"
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <optional>
#include <string_view>
#include <vector>
namespace {
struct Options {
 std::uint64_t packets{10000},seed{42}; double loss{0},duplicate{0},corruption{0},reorder{0};
 std::uint64_t latency_ms{40},jitter_ms{0},reorder_delay_ms{80},bandwidth_kib{0};
 std::size_t payload_bytes{128},max_packet_bytes{64U*1024U};
 std::optional<std::filesystem::path> trace_path;
};
template<class T> bool parse_integer(std::string_view s,T& v){auto r=std::from_chars(s.data(),s.data()+s.size(),v);return r.ec==std::errc{}&&r.ptr==s.data()+s.size();}
bool parse_double(std::string_view s,double& v){try{std::size_t n=0;v=std::stod(std::string{s},&n);return n==s.size();}catch(...){return false;}}
void usage(){std::cout<<"NetChaosLab - deterministic multiplayer network fault simulator\nUsage: netchaos-cli [options]\n  --packets N --payload-bytes N --seed N\n  --loss P --duplicate P --corruption P --reorder P\n  --latency-ms N --jitter-ms N --reorder-delay-ms N\n  --bandwidth-kib N --max-packet-bytes N --trace PATH --help\n";}
bool parse(int argc,char** argv,Options& o){
 for(int i=1;i<argc;++i){std::string_view a{argv[i]};if(a=="--help"){usage();return false;}if(i+1>=argc){std::cerr<<"missing value for "<<a<<'\n';return false;}std::string_view v{argv[++i]};
 if(a=="--packets"){if(!parse_integer(v,o.packets))return false;}else if(a=="--payload-bytes"){if(!parse_integer(v,o.payload_bytes))return false;}else if(a=="--seed"){if(!parse_integer(v,o.seed))return false;}
 else if(a=="--loss"){if(!parse_double(v,o.loss))return false;}else if(a=="--duplicate"){if(!parse_double(v,o.duplicate))return false;}else if(a=="--corruption"){if(!parse_double(v,o.corruption))return false;}else if(a=="--reorder"){if(!parse_double(v,o.reorder))return false;}
 else if(a=="--latency-ms"){if(!parse_integer(v,o.latency_ms))return false;}else if(a=="--jitter-ms"){if(!parse_integer(v,o.jitter_ms))return false;}else if(a=="--reorder-delay-ms"){if(!parse_integer(v,o.reorder_delay_ms))return false;}else if(a=="--bandwidth-kib"){if(!parse_integer(v,o.bandwidth_kib))return false;}else if(a=="--max-packet-bytes"){if(!parse_integer(v,o.max_packet_bytes))return false;}else if(a=="--trace"){o.trace_path=std::filesystem::path{v};}else{std::cerr<<"unknown option: "<<a<<'\n';return false;}}
 return true;
}
}
int main(int argc,char** argv){
 Options o;if(argc==2&&std::string_view{argv[1]}=="--help"){usage();return 0;}if(!parse(argc,argv,o))return 2;
 if(o.payload_bytes>o.max_packet_bytes){std::cerr<<"payload size exceeds max packet size\n";return 2;}
 netchaos::FaultProfile p;p.loss_rate=o.loss;p.duplicate_rate=o.duplicate;p.corruption_rate=o.corruption;p.reorder_rate=o.reorder;
 p.base_latency=std::chrono::milliseconds{o.latency_ms};p.jitter=std::chrono::milliseconds{o.jitter_ms};p.reorder_delay=std::chrono::milliseconds{o.reorder_delay_ms};
 p.bandwidth_bytes_per_second=o.bandwidth_kib*1024ULL;p.max_packet_bytes=o.max_packet_bytes;
 try{
 netchaos::VirtualNetwork n{p,o.seed};std::vector<netchaos::TraceEvent> trace;if(o.trace_path)n.set_trace_sink([&](const auto& e){trace.push_back(e);});
 std::vector<std::byte> payload(o.payload_bytes,std::byte{0x5A});constexpr auto interval=std::chrono::microseconds{1000};
 for(std::uint64_t i=0;i<o.packets;++i){netchaos::Packet packet;packet.id=i+1;packet.source=1;packet.destination=2;packet.sequence=static_cast<std::uint32_t>(i);packet.payload=payload;(void)n.send(std::move(packet),interval*static_cast<std::int64_t>(i));}
 auto deliveries=n.receive_ready(netchaos::SimTime::max());const auto& s=n.stats();const double loss=s.submitted?100.0*static_cast<double>(s.dropped)/static_cast<double>(s.submitted):0.0;
 std::vector<std::int64_t> times;for(const auto& d:deliveries)times.push_back((d.delivered_at-d.sent_at).count());std::sort(times.begin(),times.end());
 auto pct=[&](double q){if(times.empty())return 0.0;auto ix=static_cast<std::size_t>(std::ceil(q*static_cast<double>(times.size())))-1U;return static_cast<double>(times[std::min(ix,times.size()-1U)])/1e6;};
 double avg=0;for(auto t:times)avg+=static_cast<double>(t);if(!times.empty())avg/=static_cast<double>(times.size())*1e6;
 std::cout<<"NetChaosLab simulation summary\n  seed: "<<o.seed<<"\n  submitted: "<<s.submitted<<"\n  delivered: "<<s.delivered<<"\n  dropped: "<<s.dropped<<" ("<<loss<<"%)\n  duplicated: "<<s.duplicated<<" scheduled copies\n  corrupted: "<<s.corrupted<<"\n  bytes sent: "<<s.bytes_submitted<<"\n  bytes received: "<<s.bytes_delivered<<"\n  peak pending: "<<s.peak_pending<<"\n  latency avg: "<<avg<<" ms\n  latency p50: "<<pct(.5)<<" ms\n  latency p95: "<<pct(.95)<<" ms\n  latency p99: "<<pct(.99)<<" ms\n";
 if(o.trace_path){netchaos::write_jsonl(trace,*o.trace_path);std::cout<<"  trace: "<<o.trace_path->string()<<'\n';}
 }catch(const std::exception& e){std::cerr<<"error: "<<e.what()<<'\n';return 1;}return 0;
}
