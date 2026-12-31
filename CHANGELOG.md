# Changelog

## Unreleased
- Add a two-state Gilbert-Elliott burst-loss model with deterministic good/bad transitions.
- Ignore the generated endpoint report and benchmark CSV/environment artifacts in the repository root.
- Extend the optional benchmark with a 64-route EndpointNetwork topology to measure multi-link delivery merging.
- Merge per-route delivery queues with a deterministic k-way heap instead of globally sorting every ready packet.
- Move packet payloads into the delivery scheduler on the common non-duplicate path; copy only when a duplicate is actually selected.
- Execute the endpoint example from CTest and validate its generated route-summary JSON, schema version, and deterministic route order.
- Reject endpoint reports containing deliveries for unknown routes and preserve existing files when invalid reports are written.
- Extend the endpoint example to emit aggregate and per-route JSON diagnostics.
- Add locale regression tests and conditional null/value constraints to endpoint summary JSON Schema latency fields.
- Wire the endpoint network summary API, tests, public umbrella include, and route-summary JSON Schema into the default build.
- Clarify that EndpointLinkSnapshot is a detached value copy rather than live route state.
- Expose deterministic detached per-route snapshots from EndpointNetwork for per-player diagnostics.
- Add multi-endpoint fuzz coverage for route-local RNG isolation, merged delivery ordering, and aggregate accounting under different cross-route interleavings.
- Document simulator state/accounting fuzz coverage alongside trace and scenario parser campaigns.
- Add cross-platform CLI integration tests for JSON summary output, scenario overrides, loss-only null latency fields, and safe output-path handling.
- Fuzz the VirtualNetwork send/delivery lifecycle with accounting, trace-count, delivery-order, byte-total, and queue-drain invariants.
- Move packet events out of the delivery heap instead of copying payload buffers on every receive.
- Reject UDP I/O on moved-from socket objects before touching the invalid native handle.
- Make UDP loopback sockets movable with single-owner native-handle transfer semantics.
- Run AddressSanitizer and UndefinedBehaviorSanitizer tests on pull requests and manual validation runs; build the library as position-independent code for shared-library consumers.
- Remove redundant packet-payload copies when emitting queued/duplicate trace metadata.
- Validate summary objects before opening output files so invalid reports cannot truncate existing data.
- Parse CLI probabilities with locale-independent decimal rules and reject non-finite or out-of-range values before simulation.
- Reject CLI output paths that alias each other or overwrite the input scenario, including normalized relative paths and symlinks.
- Publish the numeric scenario-file JSON Schema and propagate sanitizer runtimes to all consumers in fuzz builds.
- Add a localhost-only UDP loopback socket adapter for real datagram and packet-codec integration tests.
- Reject invalid UTF-8 in JSONL trace strings and validate delivered-byte totals in machine-readable summaries.
- Add an optional dependency-free benchmark executable with warm-up, repeated median measurements, and environment metadata.
- Add optional Clang/libFuzzer targets and seed corpora for the bounded JSONL trace and scenario parsers; validate scenario UTF-8 and bound file reads.
- Publish a JSON Schema contract for summary reports and add seeded long-run accounting/reproducibility stress tests.
- Add a versioned JSON simulation report API and CLI output with packet counters, fault-profile metadata, and latency percentiles.
- Reduce CI noise: run Ubuntu on pull requests and the full OS matrix only by manual dispatch; disable automatic push runs, ignore documentation-only PRs, and cancel superseded runs.
- Add strict, bounded JSONL trace reading and deterministic event-stream replay through the C++ API and CLI.
- Add trace replay summaries, canonical output copies, and verbose JSONL playback.
- Add `EndpointNetwork` for independent per-endpoint, per-direction fault profiles and deterministic route-local random streams.
- Aggregate delivery, pending, trace, and packet statistics across directed links.
- Add dependency-free JSON scenario files and CLI loading with override support.
- Add strict scenario parser and file-reader regression coverage.
- Track hard-limit packet rejections separately from simulated packet loss in `NetworkStats` and CLI output.
- Saturate virtual-time scheduling arithmetic and guard extreme jitter/reordering conversions against signed integer overflow.
- Expand regression coverage for rejected packets and maximum virtual-time inputs.

## 0.1.0 - Initial development release
- Deterministic virtual-link simulator.
- Seeded packet loss, duplication, corruption, reordering delay, latency, jitter, and bandwidth shaping.
- JSONL event traces and command-line simulation runner.
- CMake build and baseline tests.
