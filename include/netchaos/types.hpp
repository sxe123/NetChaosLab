#pragma once
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
namespace netchaos {
using SimTime = std::chrono::nanoseconds;
using EndpointId = std::uint32_t;
struct Packet { std::uint64_t id{}; EndpointId source{}; EndpointId destination{}; std::uint32_t sequence{}; std::vector<std::byte> payload; };
struct FaultProfile {
 double loss_rate{0.0}, duplicate_rate{0.0}, corruption_rate{0.0}, reorder_rate{0.0};
 SimTime base_latency{std::chrono::milliseconds(40)}, jitter{std::chrono::milliseconds(0)}, reorder_delay{std::chrono::milliseconds(80)};
 std::uint64_t bandwidth_bytes_per_second{0};
 std::size_t max_packet_bytes{64U*1024U};
 // Maximum queued packet copies per directed link. Zero means unlimited.
 std::size_t max_pending_packets{0};
 // Maximum payload bytes queued per directed link. Zero means unlimited.
 std::size_t max_pending_bytes{0};
 // Two-state Gilbert-Elliott burst-loss model. A zero enter rate disables
 // state transitions and preserves the legacy independent loss stream.
 double loss_burst_enter_rate{0.0};
 double loss_burst_exit_rate{0.1};
 double loss_burst_rate{1.0};
};
struct NetworkStats {
 std::uint64_t submitted{}, rejected{}, dropped{}, duplicated{}, corrupted{}, delivered{}, bytes_submitted{}, bytes_delivered{};
 std::size_t peak_pending{};
 std::size_t peak_pending_bytes{};
 std::uint64_t burst_dropped{};
 // Queue-overflow attempts, including duplicate copies; duplicate_queue_dropped is a subset.
 std::uint64_t queue_dropped{}, duplicate_queue_dropped{};
};
enum class TraceKind { submitted, dropped, queued, duplicated, corrupted, delivered, rejected };
struct TraceEvent { TraceKind kind{}; SimTime time{}; std::uint64_t packet_id{}; EndpointId source{}, destination{}; std::uint32_t sequence{}; std::size_t payload_size{}; std::string detail; };
}
