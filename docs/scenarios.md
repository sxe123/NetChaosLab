# Reproducible scenarios

Save the full CLI command and seed with every bug report.

## Baseline LAN-like link
```bash
netchaos-cli --packets 10000 --seed 100 --latency-ms 2 --jitter-ms 1
```

## Unstable Wi-Fi
```bash
netchaos-cli --packets 30000 --seed 2026 --latency-ms 35 --jitter-ms 25 --loss 0.015 --duplicate 0.001 --reorder 0.03 --reorder-delay-ms 90
```

## Constrained uplink
```bash
netchaos-cli --packets 20000 --payload-bytes 1200 --seed 777 --latency-ms 80 --jitter-ms 15 --bandwidth-kib 256
```

## Corruption handling
```bash
netchaos-cli --packets 5000 --seed 9191 --corruption 0.01 --trace corruption-run.jsonl
```

These are example inputs, not claims about measured real-world networks.


## JSON scenario files

The CLI accepts a reusable numeric profile through `--scenario FILE`. The repository includes `scenarios/unstable-wifi.json`. All keys are optional; omitted values retain the CLI defaults.

```json
{
  "packets": 30000,
  "payload_bytes": 1200,
  "seed": 2026,
  "loss": 0.015,
  "duplicate": 0.001,
  "corruption": 0.0,
  "reorder": 0.03,
  "loss_burst_enter": 0.08,
  "loss_burst_exit": 0.25,
  "loss_burst_rate": 0.9,
  "latency_ms": 35,
  "jitter_ms": 25,
  "reorder_delay_ms": 90,
  "bandwidth_kib": 256,
  "max_packet_bytes": 65536,
  "max_pending_packets": 4096,
  "max_pending_bytes": 1048576
}
```

Supported fields: `packets`, `payload_bytes`, `seed`, `loss`, `duplicate`, `corruption`, `reorder`, `loss_burst_enter`, `loss_burst_exit`, `loss_burst_rate`, `max_pending_packets`, `max_pending_bytes`, `latency_ms`, `jitter_ms`, `reorder_delay_ms`, `bandwidth_kib`, and `max_packet_bytes`.

Values must be JSON numbers. Integer fields reject fractions and negative values. Probabilities must be finite and within `[0, 1]`. `max_pending_packets` sets the maximum number of queued originals and duplicate copies on a route, while `max_pending_bytes` limits the sum of their payload lengths; zero disables the corresponding limit. When it is full, newly arriving originals are dropped (drop-tail), while an original that was queued successfully is preserved even if its duplicate copy cannot fit. `queue_dropped` counts all queue-overflow attempts, and `duplicate_queue_dropped` identifies the duplicate-copy subset; duplicate-copy overflow does not inflate the original-packet loss rate. When `loss_burst_enter` is zero, burst-loss mode is disabled and the legacy independent `loss` model is unchanged. Otherwise, each accepted packet can transition from the good state to the bad state with `loss_burst_enter`; the bad state returns to good with `loss_burst_exit`. Packets use `loss` in the good state and `loss_burst_rate` in the bad state. Duplicate and unknown keys, malformed JSON, packet sizes above the configured maximum, and files larger than 1 MiB are rejected. `max_pending_packets` limits pending packet copies; `max_pending_bytes` limits their combined payload size. Both default to zero (unlimited), and `peak_pending_bytes` reports the highest buffered payload total observed. CLI options are applied after the scenario file and therefore override matching scenario values.


## Scenario schema

The machine-readable format contract is published at [scenario-v1.schema.json](schemas/scenario-v1.schema.json). The schema documents the numeric types, ranges, optional properties, and defaults. The C++ parser additionally enforces platform-specific `size_t` limits for `payload_bytes`, `max_packet_bytes`, and `max_pending_packets`, the effective `payload_bytes <= max_packet_bytes` rule, and the 1 MiB input bound.
