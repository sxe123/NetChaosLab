# Continuous integration

The `CI` workflow validates pull requests and the main branch without running three hosted jobs for every small feature-branch update.

## Trigger and platform policy

| Event | Platforms |
| --- | --- |
| Pull request targeting `main` | Ubuntu |
| Push to `main` | Ubuntu, Windows, and macOS |
| Manual `workflow_dispatch` | Ubuntu, Windows, and macOS |
| Documentation-only change | No CI run |

Feature-branch pushes do not start CI by themselves. Open or update a pull request targeting `main` to run the Ubuntu check. The merge commit on `main` runs the full platform matrix. A manual run from the Actions tab also runs the full matrix.

A concurrency group cancels an older in-progress run when a newer run for the same pull request or branch arrives. This avoids spending runner time on an obsolete commit.

## What each job does

1. Checks out the exact commit.
2. Configures a Release build with CMake.
3. Builds all configured targets.
4. Runs CTest with failure output enabled.

The workflow has a 20-minute job timeout.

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
