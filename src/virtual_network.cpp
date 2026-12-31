#include "netchaos/virtual_network.hpp"
#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
namespace netchaos { namespace {
void validate_profile(const FaultProfile& p) {
 const auto valid=[](double v){return std::isfinite(v)&&v>=0.0&&v<=1.0;};
 if(!valid(p.loss_rate)||!valid(p.duplicate_rate)||!valid(p.corruption_rate)||!valid(p.reorder_rate)) throw std::invalid_argument("fault probabilities must be finite values in [0, 1]");
 if(p.base_latency<SimTime::zero()||p.jitter<SimTime::zero()||p.reorder_delay<SimTime::zero()) throw std::invalid_argument("latency and jitter durations cannot be negative");
 if(p.max_packet_bytes==0) throw std::invalid_argument("max_packet_bytes must be greater than zero");
}
}
VirtualNetwork::VirtualNetwork(FaultProfile p,std::uint64_t seed):profile_(p),rng_(seed){validate_profile(profile_);}
bool VirtualNetwork::chance(double p) noexcept{return p>0.0&&rng_.unit_interval()<p;}
SimTime VirtualNetwork::random_jitter() noexcept {
 if(profile_.jitter==SimTime::zero())return SimTime::zero();
 const auto n=profile_.jitter.count(); const auto f=rng_.unit_interval()*2.0-1.0;
 return SimTime{static_cast<std::int64_t>(f*static_cast<double>(n))};
}
SimTime VirtualNetwork::serialization_time(std::size_t bytes) const noexcept {
 if(profile_.bandwidth_bytes_per_second==0)return SimTime::zero();
 const long double n=(static_cast<long double>(bytes)*1'000'000'000.0L)/static_cast<long double>(profile_.bandwidth_bytes_per_second);
 return SimTime{static_cast<std::int64_t>(std::min(n,static_cast<long double>(std::numeric_limits<std::int64_t>::max())))};
}
void VirtualNetwork::emit(TraceKind k,SimTime t,const Packet& p,std::string d){if(trace_sink_)trace_sink_(TraceEvent{k,t,p.id,p.source,p.destination,p.sequence,p.payload.size(),std::move(d)});}
void VirtualNetwork::queue_packet(Packet p,SimTime now,SimTime extra,bool copy){
 const SimTime start=std::max(now,next_transmit_time_),tx=serialization_time(p.payload.size()); next_transmit_time_=start+tx;
 SimTime delay=profile_.base_latency+random_jitter()+extra;if(delay<SimTime::zero())delay=SimTime::zero();
 const SimTime due=start+tx+delay;const Packet snapshot=p;events_.push(Event{due,next_event_order_++,std::move(p),now});
 stats_.peak_pending=std::max(stats_.peak_pending,events_.size());emit(copy?TraceKind::duplicated:TraceKind::queued,now,snapshot,copy?"duplicate scheduled":"scheduled for delivery");
}
bool VirtualNetwork::send(Packet p,SimTime now){
 ++stats_.submitted;stats_.bytes_submitted+=static_cast<std::uint64_t>(p.payload.size());emit(TraceKind::submitted,now,p);
 if(p.payload.size()>profile_.max_packet_bytes){emit(TraceKind::rejected,now,p,"packet exceeds max_packet_bytes");return false;}
 if(chance(profile_.loss_rate)){++stats_.dropped;emit(TraceKind::dropped,now,p,"simulated packet loss");return true;}
 if(chance(profile_.corruption_rate)&&!p.payload.empty()){const auto i=static_cast<std::size_t>(rng_.next_u32())%p.payload.size();const auto m=static_cast<unsigned char>(1U<<(rng_.next_u32()%8U));p.payload[i]^=static_cast<std::byte>(m);++stats_.corrupted;emit(TraceKind::corrupted,now,p,"payload bit flipped");}
 SimTime reorder{0};if(chance(profile_.reorder_rate)&&profile_.reorder_delay>SimTime::zero()){const auto max=profile_.reorder_delay.count();const auto sampled=static_cast<std::int64_t>(rng_.unit_interval()*(static_cast<double>(max)+1.0));reorder=SimTime{std::min(sampled,max)};}
 queue_packet(p,now,reorder,false);if(chance(profile_.duplicate_rate)){++stats_.duplicated;queue_packet(std::move(p),now,reorder,true);}return true;
}
std::vector<Delivery> VirtualNetwork::receive_ready(SimTime now){
 std::vector<Delivery> out;while(!events_.empty()&&events_.top().due<=now){Event e=events_.top();events_.pop();++stats_.delivered;stats_.bytes_delivered+=static_cast<std::uint64_t>(e.packet.payload.size());emit(TraceKind::delivered,e.due,e.packet);out.push_back(Delivery{std::move(e.packet),e.sent_at,e.due});}return out;
}
void VirtualNetwork::set_trace_sink(TraceSink s){trace_sink_=std::move(s);}
void VirtualNetwork::reset(FaultProfile p,std::uint64_t seed){validate_profile(p);profile_=p;rng_=SeededRng(seed);stats_={};events_={};next_event_order_=0;next_transmit_time_=SimTime::zero();}
}
