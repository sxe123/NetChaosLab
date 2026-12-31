# Benchmarking

The optional benchmark executable measures the wall-clock cost of the in-process simulator. The simulator itself continues to use only virtual time; the benchmark harness uses `steady_clock` solely to measure execution duration.

## Build

```bash
cmake -S . -B build-release \
  -DCMAKE_BUILD_TYPE=Release \
  -DNETCHAOS_BUILD_BENCHMARKS=ON
cmake --build build-release --config Release --target netchaos-benchmark
```

## Run

```bash
./build-release/netchaos-benchmark \
  --packets 250000 \
  --payload-bytes 128 \
  --seed 20261231 \
  --repetitions 5 > benchmark.csv 2> benchmark-environment.txt
```

The program performs one untimed warm-up for each case, then repeats the exact same deterministic seed and reports the minimum and median measured duration. Each run is limited to 128 MiB of offered packet payload to avoid accidental out-of-memory benchmark configurations. CSV columns include submitted packets per second, offered MiB/s, delivered packet count, delivered bytes, queue-overflow attempts, duplicate-copy queue-overflow attempts, and peak queued payload bytes. Cases cover an impairment-free baseline, an unstable-Wi-Fi profile, a 64 KiB/s bandwidth-limited link, a 1,024-packet drop-tail queue and a payload-byte-limited queue under sustained load, and an 8×8 topology with 64 independent directed endpoint routes. The endpoint case measures aggregate send/delivery cost, including the k-way merge.

The environment header records compiler, platform, C++ language level, hardware concurrency, and whether `NDEBUG` is defined. It does not infer CPU model, clock speed, memory configuration, or thermal state; record those separately when publishing comparisons.

## Methodology

- Build with optimizations enabled and use the same compiler/version and CMake flags for comparisons.
- Close unrelated CPU-heavy applications and avoid comparing virtualized runners with physical hosts.
- Run multiple independent invocations and retain the raw CSV/environment files.
- Compare results only when packet count, payload size, seed policy, profile, and build configuration are identical.
- Treat the numbers as simulator-throughput measurements, not estimates of real network bandwidth or game-server capacity.

Benchmarks are intentionally not part of CI pass/fail gates because hosted-runner performance varies.
