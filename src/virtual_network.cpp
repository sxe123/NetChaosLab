#include "netchaos/virtual_network.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace netchaos {
namespace {

void validate_profile(const FaultProfile& p) {
    const auto valid = [](double value) {
        return std::isfinite(value) && value >= 0.0 && value <= 1.0;
    };

    if (!valid(p.loss_rate) || !valid(p.duplicate_rate) ||
        !valid(p.corruption_rate) || !valid(p.reorder_rate) ||
        !valid(p.loss_burst_enter_rate) || !valid(p.loss_burst_exit_rate) ||
        !valid(p.loss_burst_rate)) {
        throw std::invalid_argument("fault probabilities must be finite values in [0, 1]");
    }
    if (p.base_latency < SimTime::zero() || p.jitter < SimTime::zero() ||
        p.reorder_delay < SimTime::zero()) {
        throw std::invalid_argument("latency and jitter durations cannot be negative");
    }
    if (p.max_packet_bytes == 0) {
        throw std::invalid_argument("max_packet_bytes must be greater than zero");
    }
}

// Keep the virtual clock defined even when a stress test approaches the
// maximum representable nanosecond timestamp.
SimTime add_saturated(SimTime left, SimTime right) noexcept {
    using Rep = SimTime::rep;
    const Rep a = left.count();
    const Rep b = right.count();
    const Rep max_value = std::numeric_limits<Rep>::max();
    const Rep min_value = std::numeric_limits<Rep>::min();

    if (b > 0 && a > max_value - b) {
        return SimTime::max();
    }
    if (b < 0 && a < min_value - b) {
        return SimTime::min();
    }
    return SimTime{a + b};
}

} // namespace

VirtualNetwork::VirtualNetwork(FaultProfile p, std::uint64_t seed)
    : profile_(p), rng_(seed) {
    validate_profile(profile_);
}

bool VirtualNetwork::chance(double probability) noexcept {
    return probability > 0.0 && rng_.unit_interval() < probability;
}

SimTime VirtualNetwork::random_jitter() noexcept {
    if (profile_.jitter == SimTime::zero()) {
        return SimTime::zero();
    }

    const auto range = profile_.jitter.count();
    const auto factor = static_cast<long double>(rng_.unit_interval()) * 2.0L - 1.0L;
    const auto sample = factor * static_cast<long double>(range);
    const auto limit = static_cast<long double>(range);

    // Clamp before conversion: on platforms where long double has double
    // precision, INT64_MAX may round up to 2^63.
    if (sample >= limit) return SimTime{range};
    if (sample <= -limit) return SimTime{-range};
    return SimTime{static_cast<std::int64_t>(sample)};
}

SimTime VirtualNetwork::serialization_time(std::size_t bytes) const noexcept {
    if (profile_.bandwidth_bytes_per_second == 0) {
        return SimTime::zero();
    }

    const long double nanoseconds =
        (static_cast<long double>(bytes) * 1'000'000'000.0L) /
        static_cast<long double>(profile_.bandwidth_bytes_per_second);
    const auto max_value =
        static_cast<long double>(std::numeric_limits<std::int64_t>::max());

    // Use a comparison before casting. This also protects MSVC, where
    // long double has the same precision as double and INT64_MAX rounds up.
    if (nanoseconds >= max_value) {
        return SimTime::max();
    }
    return SimTime{static_cast<std::int64_t>(nanoseconds)};
}

void VirtualNetwork::emit(TraceKind kind, SimTime time, const Packet& packet,
                          std::string detail) {
    if (trace_sink_) {
        trace_sink_(TraceEvent{kind, time, packet.id, packet.source, packet.destination,
                               packet.sequence, packet.payload.size(), std::move(detail)});
    }
}

bool VirtualNetwork::can_queue(std::size_t payload_bytes) const noexcept {
    if (profile_.max_pending_packets != 0U &&
        events_.size() >= profile_.max_pending_packets) {
        return false;
    }
    if (profile_.max_pending_bytes != 0U &&
        (pending_bytes_ > profile_.max_pending_bytes ||
         payload_bytes > profile_.max_pending_bytes - pending_bytes_)) {
        return false;
    }
    return payload_bytes <=
           std::numeric_limits<std::size_t>::max() - pending_bytes_;
}

bool VirtualNetwork::queue_packet(Packet packet, SimTime now,
                                  SimTime extra_delay, SimTime sampled_jitter,
                                  bool duplicate_copy) {
    const std::size_t payload_bytes = packet.payload.size();
    if (!can_queue(payload_bytes)) {
        ++stats_.queue_dropped;
        if (duplicate_copy) {
            ++stats_.duplicate_queue_dropped;
        } else {
            ++stats_.dropped;
        }
        emit(TraceKind::dropped, now, packet,
             duplicate_copy
                 ? "duplicate copy dropped: queue capacity reached"
                 : "packet dropped: queue capacity reached");
        return false;
    }

    const SimTime start = std::max(now, next_transmit_time_);
    const SimTime tx = serialization_time(packet.payload.size());

    next_transmit_time_ = add_saturated(start, tx);

    SimTime delay = add_saturated(profile_.base_latency, sampled_jitter);
    delay = add_saturated(delay, extra_delay);
    if (delay < SimTime::zero()) {
        delay = SimTime::zero();
    }

    const SimTime due = add_saturated(add_saturated(start, tx), delay);
    const TraceKind trace_kind =
        duplicate_copy ? TraceKind::duplicated : TraceKind::queued;
    const std::uint64_t packet_id = packet.id;
    const EndpointId source = packet.source;
    const EndpointId destination = packet.destination;
    const std::uint32_t sequence = packet.sequence;
    const std::size_t payload_size = packet.payload.size();

    events_.push_back(Event{due, next_event_order_++, std::move(packet), now});
    std::push_heap(events_.begin(), events_.end(), LaterEvent{});
    pending_bytes_ += payload_bytes;
    if (duplicate_copy) {
        ++stats_.duplicated;
    }
    stats_.peak_pending = std::max(stats_.peak_pending, events_.size());
    stats_.peak_pending_bytes = std::max(stats_.peak_pending_bytes, pending_bytes_);

    if (trace_sink_) {
        trace_sink_(TraceEvent{
            trace_kind, now, packet_id, source, destination, sequence,
            payload_size,
            duplicate_copy ? "duplicate scheduled" : "scheduled for delivery"});
    }
    return true;
}

bool VirtualNetwork::send(Packet packet, SimTime now) {
    ++stats_.submitted;
    stats_.bytes_submitted += static_cast<std::uint64_t>(packet.payload.size());
    emit(TraceKind::submitted, now, packet);

    if (packet.payload.size() > profile_.max_packet_bytes) {
        ++stats_.rejected;
        emit(TraceKind::rejected, now, packet, "packet exceeds max_packet_bytes");
        return false;
    }

    // Gilbert-Elliott transition: the good state enters a burst with
    // loss_burst_enter_rate; the bad state returns to good with
    // loss_burst_exit_rate. A disabled enter rate performs no extra RNG draw.
    if (loss_burst_active_) {
        if (chance(profile_.loss_burst_exit_rate)) {
            loss_burst_active_ = false;
        }
    } else if (profile_.loss_burst_enter_rate > 0.0 &&
               chance(profile_.loss_burst_enter_rate)) {
        loss_burst_active_ = true;
    }

    const double packet_loss_rate =
        loss_burst_active_ ? profile_.loss_burst_rate : profile_.loss_rate;
    if (chance(packet_loss_rate)) {
        ++stats_.dropped;
        if (loss_burst_active_) {
            ++stats_.burst_dropped;
        }
        emit(TraceKind::dropped, now, packet,
             loss_burst_active_ ? "Gilbert-Elliott burst loss"
                                : "simulated packet loss");
        return true;
    }

    if (chance(profile_.corruption_rate) && !packet.payload.empty()) {
        const auto index =
            static_cast<std::size_t>(rng_.next_u32()) % packet.payload.size();
        const auto mask =
            static_cast<unsigned char>(1U << (rng_.next_u32() % 8U));
        packet.payload[index] ^= static_cast<std::byte>(mask);
        ++stats_.corrupted;
        emit(TraceKind::corrupted, now, packet, "payload bit flipped");
    }

    SimTime reorder{0};
    if (chance(profile_.reorder_rate) && profile_.reorder_delay > SimTime::zero()) {
        const auto max_delay = profile_.reorder_delay.count();
        // Multiplying by max_delay (rather than max_delay + 1) avoids
        // converting an out-of-range floating-point value to int64_t.
        const long double sample =
            static_cast<long double>(max_delay) *
            static_cast<long double>(rng_.unit_interval());
        const auto sampled = sample >= static_cast<long double>(max_delay)
                                 ? max_delay
                                 : static_cast<std::int64_t>(sample);
        reorder = SimTime{sampled};
    }

    // Preserve the original RNG draw order: the first queued packet's
    // jitter is sampled before the duplication decision. Only allocate a
    // second payload copy when a duplicate is actually scheduled.
    const SimTime original_jitter = random_jitter();
    const bool duplicate = chance(profile_.duplicate_rate);
    const bool original_fits = can_queue(packet.payload.size());
    Packet duplicate_packet;
    if (duplicate && original_fits) {
        duplicate_packet = packet;
    }

    if (!queue_packet(std::move(packet), now, reorder,
                      original_jitter, false)) {
        return true;
    }
    if (duplicate && original_fits) {
        (void)queue_packet(std::move(duplicate_packet), now, reorder,
                           random_jitter(), true);
    }
    return true;
}

std::vector<Delivery> VirtualNetwork::receive_ready(SimTime now) {
    std::vector<Delivery> output;
    while (!events_.empty() && events_.front().due <= now) {
        std::pop_heap(events_.begin(), events_.end(), LaterEvent{});
        Event event = std::move(events_.back());
        events_.pop_back();

        const std::size_t delivered_payload_bytes = event.packet.payload.size();
        pending_bytes_ -= delivered_payload_bytes;

        ++stats_.delivered;
        stats_.bytes_delivered +=
            static_cast<std::uint64_t>(event.packet.payload.size());
        emit(TraceKind::delivered, event.due, event.packet);
        output.push_back(
            Delivery{std::move(event.packet), event.sent_at, event.due});
    }
    return output;
}

void VirtualNetwork::set_trace_sink(TraceSink sink) {
    trace_sink_ = std::move(sink);
}

void VirtualNetwork::reset(FaultProfile profile, std::uint64_t seed) {
    validate_profile(profile);
    profile_ = profile;
    rng_ = SeededRng(seed);
    stats_ = {};
    events_.clear();
    next_event_order_ = 0;
    next_transmit_time_ = SimTime::zero();
    loss_burst_active_ = false;
    pending_bytes_ = 0U;
}

} // namespace netchaos
