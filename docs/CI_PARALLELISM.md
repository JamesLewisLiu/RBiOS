# CI parallelism

The [workflow](../.github/workflows/build.yml) has two independent checks.
Both request hosted `macos-15` by default. With one available slot, one job
waits. With two, they can start together. Compare queue delay and job duration
separately in Actions. The workflow alone cannot establish a runner quota.

## Why portable-core stays on macOS

On Linux, [AvsDefaultFile::stat](../core/src/AvsDefaultFile.cpp) returns false.
[AvsImageFilesystem::mount](../core/src/AvsImageFilesystem.cpp) requires that
metadata, and [OriginalResidentTests](../tests/OriginalResidentTests.cpp)
requires a successful mount. Linux also omits the positive file metadata
assertions and uses different worker scheduling and text conversion code.
Keep the complete CTest and Python suites on macOS.

CTest now runs up to three independent tests at once. The CMake and
host manifests each cover the same 93 tests, including OriginalTestDisplay.
The Python suite checks the two registrations against the test sources.

## Local host

Run `python -B tools/build_host.py` to build the complete portable suite.
The driver reads compiler dependency files and hashes shared inputs once
per invocation. Separate program objects allow incremental test builds.
The worker cap accounts for available CPU and memory. Compilation and
linking finish before any tests start. Test output retains manifest order
and a nonzero exit fails the command. Concurrent builds must have distinct
output directories if they target the same executable.

On the Windows workspace the same 93 compiled tests took 31.41 seconds
in one worker and 22.80 seconds in four. The first full invocation after
the cache format change took 426.69 seconds. The immediately repeated
full invocation took 23.57 seconds. These measurements have different
cache states and do not estimate the speedup for a clean build.

## Apple job

Xcode 16.4 builds the Debug simulator tests in fresh Derived Data. The job
then runs the resulting `.xctestrun` on the selected iPad while
[build_ios.sh](../tools/build_ios.sh) regenerates the project, archives the
Release app in separate Derived Data and validates the packages. Only test
execution overlaps the archive. Both commands must pass.

Compare the sum of both new steps with the previous archive and simulator
steps. The combined step logs each command's elapsed time. The shorter
duration bounds the potential saving before resource contention. Inspect
`xcode-simulator.log`, `AdapterBuild.xcresult` and `AdapterTests.xcresult`
alongside the [device diagnostics](BUILD.md).
