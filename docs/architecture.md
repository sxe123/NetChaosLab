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
A run is deterministic when version/compiler behavior, FaultProfile, RNG seed, call order/timestamps, and packet contents/metadata are identical. The simulator does not read the system clock, sleep, create worker threads, or use global random state. Equal-time events use a monotonically increasing order counter.

## Fault model
Each accepted packet is evaluated for loss. Surviving packets may be corrupted, delayed for reordering, and duplicated. The bandwidth shaper is global. Reordering adds a seeded extra delay; it does not guarantee that a specific pair reverses order.

## Time and threading
All times use nanoseconds. Applications own the virtual clock. Latency is one-way; jitter is symmetric and sampled uniformly. Scheduling and serialization additions use saturating arithmetic at the `SimTime` limits so extreme test inputs do not overflow signed timestamps. VirtualNetwork is not thread-safe. The trace callback executes synchronously and should not block, throw, or re-enter the same instance.

## Counters
`submitted` counts every call to `send()`. A packet rejected by a hard limit increments `rejected` and returns `false`; a packet accepted and then dropped by the simulated link increments `dropped` and returns `true`. CLI loss percentage is calculated from accepted packets (`submitted - rejected`), so configuration-limit rejections are not reported as network loss.

## Boundaries
This is an in-process test simulator, not a socket proxy or production transport. It does not model congestion control, NAT, TCP retransmission, routing, encryption, or application recovery.
