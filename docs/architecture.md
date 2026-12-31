# Architecture

NetChaosLab makes packet-delivery failures reproducible. It prioritizes deterministic tests, easy embedding, transparent behavior, and a small dependency surface over maximum simulation fidelity.

## Data flow
```text
Game/test adapter -> Packet -> VirtualNetwork::send
  -> hard-limit validation
  -> seeded loss/corruption/duplication/reordering decisions
  -> packet-count and payload-byte drop-tail admission
  -> bandwidth serialization scheduler
  -> binary min-heap ordered by (arrival time, event order)
  -> receive_ready(virtual_time) -> Delivery + NetworkStats + TraceSink
```

## Determinism contract
A run is deterministic when version/compiler behavior, FaultProfile, RNG seed, call order/timestamps, and packet contents/metadata are identical. The simulator does not read the system clock, sleep, create worker threads, or use global random state. Within each `VirtualNetwork`, equal-time events use a monotonically increasing order counter; `EndpointNetwork` preserves route order (source, destination) and then each link's internal event order for equal timestamps.

## Fault model
Each accepted packet is evaluated for loss. Surviving packets may be corrupted, delayed for reordering, and duplicated. A scheduled original or duplicate copy must satisfy both configured queue budgets before it consumes bandwidth serialization time. `VirtualNetwork` applies one bandwidth shaper to its single directed link. `EndpointNetwork` creates an independent shaper and seeded random stream for each directed endpoint pair. Reordering adds a seeded extra delay; it does not guarantee that a specific pair reverses order.

## Finite queue model

`max_pending_packets=0` and `max_pending_bytes=0` disable their respective limits. Positive values cap the number of scheduled packet copies and the total payload bytes held by pending events. Both are enforced independently per `VirtualNetwork` route. The byte budget measures payload bytes, not allocator overhead or event metadata.

Drop-tail admission is checked before serialization scheduling. An original or duplicate copy that cannot fit is rejected without moving the link's transmission clock or removing previously queued events. An original queue rejection increments `dropped`; a duplicate-copy rejection increments `duplicate_queue_dropped` but does not inflate original-packet loss rate. `queue_dropped` counts both kinds of rejection.

`pending_bytes()` reports current buffered payload bytes. `NetworkStats::peak_pending_bytes` records the highest payload-byte total observed during the run, while `peak_pending` retains the maximum pending-event count. `EndpointNetwork::pending_bytes()` returns the aggregate current payload total across routes; its peak metric is the maximum aggregate value observed after sends.

## Time and threading
All times use nanoseconds. Applications own the virtual clock. Latency is one-way; jitter is symmetric and sampled uniformly. Scheduling and serialization additions use saturating arithmetic at the `SimTime` limits so extreme test inputs do not overflow signed timestamps. `VirtualNetwork` and `EndpointNetwork` are not thread-safe. The trace callback executes synchronously and should not block, throw, or re-enter the same instance.

## Trace record order
Trace sinks receive events synchronously at the point each event is emitted. JSONL preserves this callback order; it does not sort records by `time_ns`. For example, a delivery callback may be recorded after later send callbacks even when its virtual delivery timestamp is smaller. This ordering is intentional and is part of the deterministic trace contract. `TraceReplay` consumes records in stored order and does not sleep or reorder by timestamp.

The JSONL reader validates the complete record schema and numeric ranges. File input is bounded to 64 MiB, each record to 1 MiB, and one million events per trace. The replay API is an event-history player, not a packet-level simulator: trace records do not include payload contents.

## Correlated loss model

By default, `loss_rate` is an independent per-packet Bernoulli loss probability. The optional Gilbert-Elliott mode introduces two states per directed link:

- **Good state:** packets use `loss_rate`; the link enters the bad state with probability `loss_burst_enter_rate` before each accepted packet.
- **Bad state:** packets use `loss_burst_rate`; the link returns to good with probability `loss_burst_exit_rate` before each accepted packet.

Transition probabilities are sampled once per accepted packet, before that packet's loss decision. A hard-rejected oversized packet does not advance the state machine. Each `VirtualNetwork` owns its own state, so EndpointNetwork routes do not share burst state. `reset()` clears the state and re-seeds the link.

The default enter probability is zero. In that configuration the state machine takes no extra random draws, preserving the prior independent-loss RNG stream exactly.

## Counters
`submitted` counts every call to `send()`. A packet rejected by a hard limit increments `rejected` and returns `false`; a packet accepted and then dropped by the simulated link increments `dropped` and returns `true`. CLI loss percentage is calculated from accepted packets (`submitted - rejected`), so configuration-limit rejections are not reported as network loss.

## Boundaries
This is an in-process test simulator, not a socket proxy or production transport. It does not model congestion control, NAT, TCP retransmission, routing, encryption, or application recovery.

## Multi-endpoint model
`EndpointNetwork` composes independent directed links identified by the `(source, destination)` endpoint pair. The `link_snapshots()` API returns detached per-route profile/counter snapshots plus current pending packet count and payload bytes in deterministic endpoint order for diagnostics and dashboards. `make_endpoint_network_summary()` builds an aggregate report plus route-local packet/latency metrics from a fully drained network. For example, the profile for client A to the game server is separate from the profile for the game server to client A; each direction has its own latency, jitter, loss, duplication, corruption, reordering, serialization clock, pending queue, and deterministic random stream.

Links without an explicit profile use the network's default profile. Route seeds are derived from the network seed and the endpoint pair, so traffic on one route does not consume another route's random sequence. `receive_ready()` performs a k-way heap merge over each link's already sorted delivery sequence. This preserves virtual delivery-time order and uses endpoint-key order plus each route's internal event order to break equal-time ties without sorting the full combined packet set.

Link profiles must be configured before the first packet is sent on that route. To change a topology/profile after traffic begins, call `reset()`, which clears all queued packets and counters. The aggregate `stats()` reports sums across routes and a network-wide peak pending count. Bandwidth limits apply independently to each directed route, not as one shared uplink. Like `VirtualNetwork`, `EndpointNetwork` is not thread-safe; the embedding application owns synchronization and the virtual clock.
