# Contributing

Thanks for helping improve NetChaosLab. Small, focused changes with tests are easiest to review.

## Bug reports
Include version/commit, operating system, compiler and version, CMake generator, exact command/configuration, seed, and expected versus actual behavior. Attach a minimized JSONL trace when useful. Remove private player identifiers and proprietary payloads.

## Pull requests
1. Open an issue for large changes.
2. Keep the core dependency-free and C++20-compatible.
3. Add tests for new behavior and regression cases.
4. Run `cmake --build build` and `ctest --test-dir build --output-on-failure`.
5. Update docs for user-visible behavior.
6. Do not add performance claims without reproducible benchmarks and environment details.

## Security
Do not publish exploitable issues in public tickets. Follow SECURITY.md.
