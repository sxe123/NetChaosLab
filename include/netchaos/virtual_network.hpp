#pragma once
#include "netchaos/seeded_rng.hpp"
#include "netchaos/types.hpp"
#include <functional>
#include <vector>
namespace netchaos {
struct Delivery { Packet packet; SimTime sent_at{}; SimTime delivered_at{}; };
class VirtualNetwork {
public:
 using TraceSink=std::function<void(const TraceEvent&)>;
 explicit VirtualNetwork(FaultProfile profile={},std::uint64_t seed=1);
 [[nodiscard]] bool send(Packet packet,SimTime now);
 [[nodiscard]] std::vector<Delivery> receive_ready(SimTime now);
 void set_trace_sink(TraceSink sink);
 void reset(FaultProfile profile,std::uint64_t seed);
 [[nodiscard]] const FaultProfile& profile() const noexcept { return profile_; }
 [[nodiscard]] const NetworkStats& stats() const noexcept { return stats_; }
 [[nodiscard]] std::size_t pending() const noexcept { return events_.size(); }
 [[nodiscard]] std::size_t pending_bytes() const noexcept { return pending_bytes_; }
private:
 struct Event { SimTime due{}; std::uint64_t order{}; Packet packet; SimTime sent_at{}; };
 struct LaterEvent { bool operator()(const Event& a,const Event& b) const noexcept { if(a.due!=b.due)return a.due>b.due; return a.order>b.order; } };
 [[nodiscard]] bool chance(double probability) noexcept;
 [[nodiscard]] bool can_queue(std::size_t payload_bytes) const noexcept;
 [[nodiscard]] SimTime random_jitter() noexcept;
 [[nodiscard]] SimTime serialization_time(std::size_t bytes) const noexcept;
 void emit(TraceKind kind,SimTime time,const Packet& packet,std::string detail={});
 [[nodiscard]] bool queue_packet(Packet packet, SimTime now, SimTime extra_delay,
                                     SimTime sampled_jitter, bool duplicate_copy);
 FaultProfile profile_; SeededRng rng_; NetworkStats stats_; TraceSink trace_sink_;
 std::vector<Event> events_;
 std::uint64_t next_event_order_{0}; SimTime next_transmit_time_{0};
 bool loss_burst_active_{false};
 std::size_t pending_bytes_{0};
};
}
