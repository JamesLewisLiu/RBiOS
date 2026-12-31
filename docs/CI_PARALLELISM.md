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

The mounted resident fixture checks both requests for port 5700, then
binds real TCP and UDP loopback sockets on OS-assigned ports. This keeps
the expected failure at the empty interface query even when another
worker owns port 5700. An exclusive local UDP binding reproduced the old
failure before the change. The original network tests, launcher and
production code retain their fixed port behavior.

## Apple job

The first overlap trial built the simulator manifest separately, then ran
XCTest during the archive. The two Apple steps took 630 seconds on run
238. Earlier runs 231 through 237 took 303 to 500 seconds combined.
Starting CoreSimulator before archiving took 754 and 498 seconds
combined in runs 239 and 240. The hosts differed and these results do
not establish a reliable Apple job speedup. The archived device build
and the simulator tests therefore run in sequence on one macOS runner.
They still run in parallel with the separate portable job. See the
[build diagnostics](BUILD.md) for the logs and XCTest result bundle.

The same twelve mounted routes on the Windows host took 257.32 seconds
with one process and 144.06 seconds with two. The two runs produced
byte-identical validation output. These elapsed times include external
asset loading. They exclude the hosted queue and Xcode.
