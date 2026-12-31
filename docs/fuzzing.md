# Parser fuzzing

NetChaosLab includes optional libFuzzer targets for the strict JSONL trace reader and numeric scenario parser. They are disabled by default and add no dependency to normal builds.

## Requirements

- Upstream LLVM Clang (not AppleClang or clang-cl) with libFuzzer support.
- AddressSanitizer and UndefinedBehaviorSanitizer support in that toolchain.

## Build

```bash
cmake -S . -B build-fuzz \
  -DCMAKE_CXX_COMPILER=clang++ \
  -DNETCHAOS_BUILD_TESTS=OFF \
  -DNETCHAOS_BUILD_CLI=OFF \
  -DNETCHAOS_BUILD_EXAMPLES=OFF \
  -DNETCHAOS_BUILD_FUZZERS=ON
cmake --build build-fuzz --target netchaos-fuzz-trace netchaos-fuzz-scenario netchaos-fuzz-simulation netchaos-fuzz-endpoint_network
```

## Run with the checked-in seed corpus

```bash
./build-fuzz/netchaos-fuzz-trace fuzz/corpus/trace \
  -max_len=1048576 \
  -max_total_time=300 \
  -print_final_stats=1
```

The harness feeds arbitrary bytes to `read_jsonl(std::istream&)`. The reader itself enforces its 64 MiB file, 1 MiB line, and 1,000,000 event limits. The harness skips inputs above the file limit to avoid wasting cycles on inputs the reader must reject.

A reproducible crash can be minimized by libFuzzer and replayed by passing the generated artifact path to the same executable. Keep minimized regression inputs in the corpus and add a focused unit test when a finding exposes a specific parser invariant.

Fuzzing is not a proof of parser correctness. Record the compiler version, command line, duration, corpus revision, and sanitizer output when reporting a campaign.


## Scenario parser

The scenario harness feeds arbitrary bytes to `parse_scenario_json()`; input is limited to 1 MiB before parsing. The scenario file reader applies the same limit while reading from disk, including when the filesystem size query is unavailable.

```bash
./build-fuzz/netchaos-fuzz-scenario fuzz/corpus/scenario \
  -max_len=1048576 \
  -max_total_time=300 \
  -print_final_stats=1
```


## Simulation core

The simulation harness constructs bounded fault profiles and packet streams from arbitrary bytes, runs the full send/deliver lifecycle, then checks accounting identities, trace-event counts, monotonic delivery order, byte totals, and queue drain.

```bash
./build-fuzz/netchaos-fuzz-simulation fuzz/corpus/simulation \
  -max_len=1048576 \
  -max_total_time=300 \
  -print_final_stats=1
```

Keep crashes and minimized inputs from each campaign as regression corpus entries. The harness intentionally limits each input to at most 64 packets with payloads no larger than 299 bytes, so fuzz throughput is spent on simulator state transitions rather than large allocations.


## Multi-endpoint route isolation

The endpoint-network harness generates 16 independent directed routes and a bounded packet set. It runs the same per-route packet streams twice: once with the generated route interleaving, and once grouped in reverse route-key order. It checks that route-local RNG streams, route counters, merged delivery order, aggregate counters, and trace event totals are unchanged by traffic on other routes.

```bash
./build-fuzz/netchaos-fuzz-endpoint_network fuzz/corpus/endpoint-network \
  -max_len=1048576 \
  -max_total_time=300 \
  -print_final_stats=1
```
