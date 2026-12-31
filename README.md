# RBiOS native migration

> **Recovery status:** On the supplied configuration, Release follows the original AVS, launcher and game-init path, starts the [primary EA3 event task](docs/EA3_EVENT_LOOP.md) and executes the [game main prelude](docs/ORIGINAL_GAME_MAIN.md). EA3 returns while service discovery fails offline. With a working Apple display, startup constructs [33 game-data objects](docs/ORIGINAL_GAME_DATA.md), runs all 33 initializers, [registers the file cache and mounts the game drive](docs/ORIGINAL_GAME_STORAGE.md). The [game network initializer](docs/ORIGINAL_GAME_NETWORK.md) reports no cabinet interface. The outer owner exists, so the caller runs [BM2D cold start](docs/ORIGINAL_BM2D.md), [loads the resident graphics](docs/ORIGINAL_RESIDENT.md), then initializes [system audio](docs/ORIGINAL_SYSTEM_SOUND.md) and the [word filter](docs/ORIGINAL_WORD_FILTER.md). After the [font atlas](docs/ORIGINAL_FONTS.md), the [process dispatcher](docs/ORIGINAL_PROCESSES.md) admits CBootScene. CApp returns from initialization, presents [the startup checks](docs/ORIGINAL_BOOT_FRAMES.md) and runs the [device worker](docs/ORIGINAL_DEVICE_BOOT.md). With [native iPad input](docs/IPAD_LIFECYCLE.md) attached, the offline MBR Security Plug supplies both logical slots. A successful device check lets the dispatcher admit application scene 2. A run without an input provider stops at USB I/O. The update watcher requires an existing `dev/vfs/drive_e/up` directory. Use a separate cabinet copy: [cabinet startup](docs/ORIGINAL_CABINET.md) can replace `dev/nvram/eacoin.xml` after backup. The [TEST parent and main page](docs/ORIGINAL_TEST_FLOW.md) now share the production dispatcher and are exercised as an isolated lifecycle. The [I/O menu, input, lamp and output pages](docs/ORIGINAL_TEST_IO.md) and [screen and color checks](docs/ORIGINAL_TEST_DISPLAY.md) also run as nested pages in that fixture. Both error screens keep the original handler active. Mounted tests exercise TEST and multi-stage guest sessions independently. The device handoff alone does not verify production TEST or gameplay. The component harness is available only in Debug. See the [startup sequence](docs/ORIGINAL_STARTUP_ENTRY.md).

Native C++ restoration of REFLEC BEAT MBR:J:A:A:2019121100, with an iPad application targeting iPadOS 14.0 and later. The primary device is an M1 iPad Pro running iPadOS 14.6.

**This is a partial recovery.** The harness connects offline selection, stage execution, the CPU opponent and session results. User-provided iPad screenshots show a completed harness stage; device timing and performance remain unmeasured. AVS bootstrap components and TEST decisions are being restored with original-instruction comparisons. Complete startup, original page scenes and the online client remain unfinished. Build and test evidence is recorded separately in [validation](docs/VALIDATION.md).

## Cabinet controls

Swipe inward from the right edge once the game display appears. The [input panel](docs/ORIGINAL_CABINET_INPUT.md) sends switch and direction events, coin pulses and session-only test card requests. It does not grant credits, sign in or bypass the original USB error.

## Documentation

Start with the [documentation index](docs/README.md), [current status](docs/STATUS.md), [build instructions](docs/BUILD.md) and [validation record](docs/VALIDATION.md). Original addresses, evidence and limits are recorded in the [migration map](docs/MIGRATION.md).

## Implemented code

- Original chart preprocessing, destination assignment, routes, note state transitions, touch association, CPU decisions, judgment, scoring and stage initialization.
- A 60 Hz C++ stage with original pool ordering and lifecycle callbacks. The Apple adapter uses the audio sample clock and timestamped touch snapshots.
- Runtime readers for original PLY, IFS/AVSLZ, textures, AFP/BSI/GE2D, SD9 and single-entry 2dx audio. Supported animation uses original images, matrices, labels and movie clocks.
- Original stage-frame panels, difficulty/round labels, player/orb graphics and bottom-panel clipping, with independent child animation clocks. Account text and portrait bindings remain unfinished; see [STAGE_FRAME](docs/STAGE_FRAME.md).
- Fixed 768 x 1360 rendering with centered safe-area fitting and a configurable 50%-100% display size. Touch coordinates use the inverse display transform.
- Pause, cancellation and background handling, a CPU opponent, and results held only in the current session.
- Offline protocol tests, injectable transports and dormant server configuration. No server is contacted automatically.

Scores, profiles and play history are not persisted. There is no deferred upload queue. Display preferences, the resource-directory bookmark and future server configuration are application settings only.

## Build

On a Mac with Xcode 16.4 installed:

~~~sh
DEVELOPER_DIR=/Applications/Xcode_16.4.app/Contents/Developer bash tools/build_ios.sh
~~~

The script archives an unsigned arm64 application, checks its minimum OS metadata and packages .build/RBiOS-unsigned.ipa and an identical .tipa for TrollStore sharing only if validation succeeds. GitHub Actions uses macos-15; see [BUILD](docs/BUILD.md) for configuration and diagnostics. A local commit does not run Actions; the workflow starts after a GitHub push.

Portable tests require no game files, Apple SDK or server:

~~~sh
cmake -S . -B .build/host -DCMAKE_BUILD_TYPE=Debug
cmake --build .build/host --parallel 3
ctest --test-dir .build/host --output-on-failure
python3 -B -m unittest discover -s tests -p 'test_*.py'
python3 -B tools/check_repository_text.py
~~~

Run `.build/host/rbinspect --secplug` to inspect the offline MBR slots and profile codes without loading game files.

The prepared Windows toolchain can run python -B tools/build_host.py. Optional analysis dependencies are listed in [requirements-analysis.txt](tools/requirements-analysis.txt); keep installations and caches inside .tools and .cache.

## Original resources

This repository does not include the original DLL, game files or decompilation output. Keep `data/`, `modules/reflecbeat.dll`, the `prop/` configuration and defaults, and the `dev/` cabinet directories together, then select their parent directory in the app. A missing `dev/nvram/clock.xml` is initialized only at its original cabinet location. Missing cabinet defaults can be installed; the original game marker checks can replace outdated EA3/eacoin configuration after a separate backup. Use a separate cabinet configuration copy for testing. Files retain their original names, formats and bytes. Images and audio are decoded only in memory; no converted PNG, WAV or replacement resource bundle is generated.

The DLL is read as version-bound data and is not executed on iPad. This application contains no x86 execution layer or JIT. See [RESOURCES](docs/RESOURCES.md) for the accepted layout and exact source hash.

Local default hit effects now use the original SD9 bank. Capable displays are requested at up to 120 Hz, with interpolated note rendering over the original 60 Hz simulation. See [sound recovery](docs/STAGE_SOUND.md) and [display timing](docs/RENDER_TIMING.md) for implemented behavior, remaining gaps and device checks.

The menu flow now includes original title, selection and result artwork, recovered difficulty switching and voices, session results and replay. Controls remain native and the original AFP page samples are static; full original menus are not yet recovered. Hold/Switch notes now share the original continuous SD9 loop. See [menu coverage](docs/MENU_PRESENTATION.md) and [loop lifecycle](docs/STAGE_CONTINUOUS_SOUND.md).
