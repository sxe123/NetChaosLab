# Architecture

NetChaosLab makes packet-delivery failures reproducible. It prioritizes deterministic tests, easy embedding, transparent behavior, and a small dependency surface over maximum simulation fidelity.

## Data flow
```text
Game/test adapter -> Packet -> VirtualNetwork::send
  -> hard-limit validation
  -> seeded loss/corruption/duplication/reordering decisions
  -> bandwidth serialization scheduler
  -> priority queue ordered by (arrival time, event order)
  -> receive_ready(virtual_time) -> Delivery + NetworkStats + TraceSink
```

## Determinism contract
A run is deterministic when version/compiler behavior, FaultProfile, RNG seed, call order/timestamps, and packet contents/metadata are identical. The simulator does not read the system clock, sleep, create worker threads, or use global random state. Within each `VirtualNetwork`, equal-time events use a monotonically increasing order counter; `EndpointNetwork` preserves route order (source, destination) and then each link's internal event order for equal timestamps.

## Fault model
Each accepted packet is evaluated for loss. Surviving packets may be corrupted, delayed for reordering, and duplicated. The bandwidth shaper is global. Reordering adds a seeded extra delay; it does not guarantee that a specific pair reverses order.

## Time and threading
All times use nanoseconds. Applications own the virtual clock. Latency is one-way; jitter is symmetric and sampled uniformly. Scheduling and serialization additions use saturating arithmetic at the `SimTime` limits so extreme test inputs do not overflow signed timestamps. VirtualNetwork is not thread-safe. The trace callback executes synchronously and should not block, throw, or re-enter the same instance.

## Counters
`submitted` counts every call to `send()`. A packet rejected by a hard limit increments `rejected` and returns `false`; a packet accepted and then dropped by the simulated link increments `dropped` and returns `true`. CLI loss percentage is calculated from accepted packets (`submitted - rejected`), so configuration-limit rejections are not reported as network loss.

## Boundaries
This is an in-process test simulator, not a socket proxy or production transport. It does not model congestion control, NAT, TCP retransmission, routing, encryption, or application recovery.


## Multi-endpoint model

`EndpointNetwork` composes independent directed links identified by the `(source, destination)` endpoint pair. For example, the profile for client A to the game server is separate from the profile for the game server to client A; each direction has its own latency, jitter, loss, duplication, corruption, reordering, serialization clock, pending queue, and deterministic random stream.

Links without an explicit profile use the network's default profile. Route seeds are derived from the network seed and the endpoint pair, so traffic on one route does not consume another route's random sequence. `receive_ready()` merges ready deliveries from all links and sorts by virtual delivery time, preserving deterministic order for equal timestamps.

Link profiles must be configured before the first packet is sent on that route. To change a topology/profile after traffic begins, call `reset()`, which clears all queued packets and counters. The aggregate `stats()` reports sums across routes and a network-wide peak pending count. Bandwidth limits apply independently to each directed route, not as one shared uplink. Like `VirtualNetwork`, `EndpointNetwork` is not thread-safe; the embedding application owns synchronization and the virtual clock.
