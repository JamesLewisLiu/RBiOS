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

## Guest checks

The mounted read-only guest routes run two processes at a time by default.
Pass `--jobs 1` for sequential diagnosis or select up to four workers.
Only read-only input paths are shared. Output and reference checks are
processed in route order. Each process has a separate clock and memory.

## Apple job

The first overlap trial built the simulator manifest separately, then ran
XCTest during the archive. The two Apple steps took 630 seconds on run
238. Earlier runs 231 through 237 took 303 to 500 seconds combined.
The hosts differed, so the trial does not establish a general slowdown.
The current workflow starts CoreSimulator before device archiving and
lets it finish booting while Xcode compiles. Xcode executes the test
suite with the same iPad destination after the archive. Both the device
checks and the full XCTest suite must succeed. Compare the sum of those
two steps and record queue time separately.

See [build diagnostics](BUILD.md). The simulator boot and Xcode test
logs accompany the archive, SDK metadata and XCTest result bundle.
