# Continuous integration

The `CI` workflow avoids starting a new hosted run for each commit pushed to a feature branch.

## Trigger and platform policy

| Event | Platforms |
| --- | --- |
| Pull request targeting `main` | Ubuntu plus Ubuntu ASan/UBSan |
| Manual `workflow_dispatch` | Ubuntu, Windows, and macOS plus Ubuntu ASan/UBSan |
| Push to any branch | No automatic CI run |
| Documentation-only pull request | No CI run |

Feature-branch pushes and merge commits do not start CI by themselves. Open or update a pull request targeting `main` to run the Ubuntu check. After a merge, use **Actions → CI → Run workflow** and select `main` when a full three-platform validation is required.

A concurrency group cancels an older in-progress run when a newer run for the same pull request or branch arrives. This avoids spending runner time on an obsolete commit.

## What each job does

1. Checks out the exact commit.
2. Configures a Release build with CMake.
3. Builds all configured targets.
4. Runs CTest with failure output enabled, including real CLI subprocess checks for summary JSON, scenario overrides, zero-delivery null metrics, and output/input collision protection. When examples are enabled, a separate CTest launches the endpoint example and validates its two-route JSON report.

The platform matrix and sanitizer job each have a 20-minute job timeout. The sanitizer job configures a Debug build with `NETCHAOS_ENABLE_SANITIZERS=ON`, runs the complete CTest suite, and enables leak detection plus halt-on-error UBSan diagnostics.

## Distinguishing runner startup failures from code failures

A failed job is not automatically evidence of a compiler or test failure. Inspect its job metadata:

- If the job has no runner assigned (for example, `runner_id: 0`) and has an empty `steps` array, checkout/configure/build/test did not execute. Treat that as a runner-startup or job-provisioning failure, not a source-code diagnostic.
- If a runner was assigned and one of the named steps failed, inspect that step's log before changing source code.
- Do not report a build or test as passing unless the corresponding steps completed successfully.

To run the same checks locally:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```
