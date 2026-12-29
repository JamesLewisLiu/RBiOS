# Validation record

Updated 2026-11-10. Host: Windows; Apple builds run on macos-15. Original-resource analysis tools, caches and results stay under the original analysis directory. Isolated original-function fixtures, native integration audits, Apple builds and device play are distinct evidence.

## Host and original-instruction checks

| Check | Passed result | Scope / limit |
| --- | --- | --- |
| Zig 0.13 C++17 | 25 test programs | Component assertions plus lifecycle scenarios; FMA contraction disabled |
| Python Mach-O checks | 9 tests | Synthetic arm64, legacy/universal, truncation and wrong-platform cases; not Apple compilation |
| English repository text | No literal Han characters | Authored text only; original resource bytes and runtime metadata preserved |
| Documentation and project structure | Local file links, Xcode project, plist, XML and JSON checked | Structural checks are separate from Apple compilation |
| Baseline chart/timing | Seeds 36, hold 15, Switch 32, classification 560, timing 424 | Bounded isolated original instructions; fixed DLL hash |
| MusicSheet original loader/prepare | 12 cases,169,932 fields | Three real charts x both sides x load/prepare; default option, explicit allocation fixture |
| Full chart preparation | 2,315 charts,1,818,146 objects | Includes files not enabled in the selectable catalog |
| Motion | 1,090 cases | Float-bit geometry/timelines; supplied routes and explicit callback boundary |
| Route | 8,600 cases | Original scalar D3DX, seeds, chart config and redirection; other SIMD dispatch unverified |
| NoteFrame | 4,500 complete 448-byte states | Original state functions; external hooks retain declared fixtures |
| Touch queries | 3,690 cases | Real default-field geometry; UIKit/hardware delivery excluded |
| TouchInput | 6,032 frames, 7,232 masks and 3,456 hold queries | Near-line filtering, supplementary hold and Switch coverage, association, recycling, exhaustion and ID wrap |
| SwitchSession | 218 charts × 2 sides, 52,664 boundary and 39,432 sustain events | Scripted manual inputs on complete charts. Separate original comparison of all 39,062 durations, 555 judgments and 524 movie states |
| CPU | 3,478 cases | Original random/distribution/shuffle/gates; explicit seed/difficulty |
| Score | 2,007 cases | Numeric life/gauge/combo/rates/results; no result scene |
| JudgeDispatch | 10,000 cases including 2,000 replay | Explicit touch-query fixtures; query internals compared separately |
| Gameplay | 1,500 cases | Original state/filter/score/bonus; AFP actor virtuals stubbed |
| Stage initialization | 600 complete 172-byte cases | Original 101554C0 and explicit offline configuration |
| Stage sort/angle | 1,000 full identity orders and 1,000 angles | Original CRT tie behavior and float bit patterns |
| Short-hold boundary | Durations 1..11 ticks | Original scheduler/miss/dispatcher proves absent missed-head events; no fabricated replacement |
| Complete-song numeric/lifecycle | 9,236 runs | 2,309 charts x both sides x auto/no-contact with CPU0; all objects created/drained; auto totals match |
| Long graphics | 420 original draw cases | Ordinary 180/Switch 240;1-16 segments; original parameter capture |
| Full long-note connection | 62,563,101 frames,162,026,891 draws | Create/release each 7,252,200; both 4,618-row numeric logs unchanged |
| AFP archive/UV | 881 packages,8,478 images,37,414 checks | Original movie/BSI/GE2D bindings and visible UVs |
| AFP independent reading | 74 comparisons | Original bitmap/movie/BSI bytes |
| AFP independent timeline | 2,040 fixed frames and 798 label samples | Includes 1,440 background frames; fixed reference commit; not full VM |
| AFP pool/clock | 1,031 host,862 descriptor/instruction,6 hidden-clock checks | 37 original descriptors and persistent reuse clocks |
| AFP within-note cleanup | 68 checks,56 actual releases | Original component/actor/pool reset; cross-note order excluded |
| Stage graphics | 56 checks | Original line/Top geometry and actual referenced images |
| Presentation pipeline before frame integration | 2,309 charts,522,082 display samples,22,085,142 draws | Every-tick movie control, stride 30 drawing,131 original bitmaps; explicit missing effect queues |
| Stage-frame independent comparison | 908 samples,9,080 draws,6,356 masked draws,56 timer textures | Four difficulties, two child cycles and large elapsed times; upstream decoder reference, not original game render trace |
| Frame-integrated chart sampling | Four charts,738 samples,36,542 draws,139 bitmaps | All four difficulties; full catalog drawing audit not repeated |
| Targeted every-tick draw with frame | 6k60_lastboss_w.ply:7,498 frames,635,983 draws,195 bitmaps | 70 Switch,34 Bigbang,58 hold objects; not GPU pixel verification |

New route/frame/sheet/input/order suites explicitly set x87 CW=0x027f. Older suites retain their documented fixture environment. The live original process control word has not been observed.

## Resource and protocol checks

| Check | Result | Boundary |
| --- | --- | --- |
| Full resource reading/decoding | 0 errors:2,315 charts,1,818,146 objects,882 IFS,8,478 textures,1,621 audio,945 catalog entries | Prior full decode audit; unchanged decoders |
| Texture reference | 6 samples | ifstools/Pillow BGRA including compressed/raw branches |
| Audio reference | 6 samples | FFmpeg PCM16, including real5z06_erinvenus.2dx; fact padding trimmed |
| KBinXML reference | 52 synthetic trees | kbinxml2.2 CP932/UTF-8, names and typed values; not EA3 envelope |
| Original network fields | 8 read cases,1 score-read structure,1,152 callback states | Explicit AVS allocation/string fixtures; not live protocol |
| Resource snapshot | 4,834 files match | File set, sizes and SHA-256 since implementation-time snapshot |
| Character bitmap completeness | All 86 original packages contain one 768 x 1360 bitmap | First character's edge alpha and visible BGRA hash checked; cut edges are in original artwork |
| Apple frame build at 9cbc657 | Unsigned arm64 archive, minimum OS 14,21 simulator tests | [Actions 42052166298](https://github.com/JamesLewisLiu/RBiOS/actions/runs/42052166298); GPU corners/judgment lines at 50/75/100%, adapter/audio/input tests |
| Nested-mask GPU regression | Passed at 50/75/100%, no test skips | Synthetic marker intersection through the production renderer, not original scene pixel parity |
| Device observation | User installation and stage-completion screenshots | Corrected playfield framing; new stage frame, timing and performance still need device validation |
| Actual server | Not contacted | No probe, login or upload |

The full decode audit processed 3,530,137,320 stereo audio frames and 1,128,995,636 texture bytes, one file at a time. These totals are coverage counters, not peak memory/performance measurements.

The frame-build IPA SHA-256 is `bd9c5808eeaadf2af2825ee816b72f79683bb9adca857cc9eb4264e0d9794adc`. Its Info.plist and arm64 Mach-O both specify minimum OS 14.0. The post-implementation resource snapshot check again matched all 4,834 original files.

## Reproduction

Portable checks:

~~~powershell
python -B tools/build_host.py
python -B -m unittest discover -s tests -p 'test_*.py'
python -B tools/check_repository_text.py
~~~

Original analysis checks require the matching game files and optional dependencies inside .tools:

~~~powershell
python -B tools/verify_original.py
python -B tools/verify_motion.py
python -B tools/verify_touch.py
python -B tools/verify_cpu.py
python -B tools/verify_protocol.py
python -B tools/verify_score.py
python -B tools/verify_dispatch.py
python -B tools/verify_gameplay.py
python -B tools/verify_sheet.py
python -B tools/verify_route.py
python -B tools/verify_frame.py
python -B tools/verify_touch_input.py
python -B tools/verify_stage_score.py
python -B tools/verify_stage_order.py
python -B tools/verify_short_hold.py
python -B tools/verify_long_graphic.py
python -B tools/verify_long_graphic_assets.py
python -B tools/verify_afp.py
python -B tools/verify_afp_pool.py
python -B tools/verify_afp_release_order.py
python -B tools/verify_afp_layer_state.py
python -B tools/verify_stage_frame.py --help
python -B tools/verify_character_resources.py --help
python -B tools/audit_presentation.py ..
python -B tools/verify_readers.py
python -B tools/verify_property.py
.build/rbinspect.exe ..
python -B tools/hash_original.py --verify
~~~

Detailed JSON/logs remain in ignored .build. The committable summary is [local-results.json](validation/local-results.json), without decoded media.

Existing function suites preserve their fixture limits. New full-chart/scheduling/presentation checks are native deterministic audits, not execution of the entire original game. Host integration cannot establish Apple audio synchronization, original per-song replay scores, GPU pixels, device performance or real-server compatibility. Simulator rendering checks and user screenshots provide separate, narrower evidence; they do not establish original-engine pixel parity.

## Score presentation restoration, 2026-11-10

Original score/combo draw instructions passed 96 cases / 1,272 draws. The displayed-score update passed 2,400 original-instruction comparisons. Integrated chart rendering passed four difficulties with 738 samples / 45,289 draws / 192 original bitmaps. The Official IDA MCP Server freshly decompiled the related routines; see [STAGE_SCORE_GRAPHIC](STAGE_SCORE_GRAPHIC.md) and [SCORE_DISPLAY](SCORE_DISPLAY.md). These are bounded instruction and resource checks; the new presentation still requires device testing.

## Normal score labels and digit boundary audit

The original four score-label textures and AFP positions pass independent resource comparison. Integrated tests require both labels in every sampled frame: four difficulties, 738 samples, 46,765 draws and 194 bitmaps passed. The expanded original score/combo instruction comparison passes 120 cases / 1,704 draws, including large-value truncation. It confirms the existing four-digit cap and corrects the earlier documentation. See [STAGE_LABEL_GRAPHIC](STAGE_LABEL_GRAPHIC.md).

## Local effects and display cadence, 2026-11-10

All 26 native test programs and nine Python tests pass locally. The sound selector passes 16,800 comparisons against the original instruction chain and seven SD9 identity checks. All seven effects decode through the native Wave reader to 1,440,928 bytes of non-silent, stereo PCM in memory. The batched StageSession test confirms one local sound, no synthesized rival sound and 1,151 per-tick drains.

Four original chart difficulties pass with 738 sampled frames, 46,765 draws and 194 used bitmaps. Before each run, all 671 textures from the five supported stage packages decode successfully (47,597,024 BGRA bytes). No source assets are converted or replaced. Apple build/simulator results are tracked separately through Actions; actual device audible output, frame times and latency are unverified for this increment.

## Menu flow and continuous held-note sound, 2026-11-11

The recovered difficulty controller passes 24,576 original-instruction comparisons. The continuous-sound controller passes 153 native assertions and all four original default-bank lifecycle combinations. Eight synthetic Hold/Switch sessions compare every batched/per-tick state; additional manual contact, cancellation, rival-silence and overlapping-note checks pass. The original loop decodes to 51,772 PCM bytes in memory. The four original difficulty voices match the source table and SD9 identities and decode to 2,544,264 PCM bytes in memory. All 30 native test programs and nine Python tests pass locally.

Three original menu pages pass with 195 draws (156 textured, 39 solid), including direct checks of the original title white rectangle. The unchanged stage audit passes four difficulties, 738 sampled frames, 46,765 draws and 194 used textures after preparing all 671 stage textures. These checks establish supported asset parsing and bounded logic; full original page scripts, native page interaction on the device, loop audibility and original-engine pixel parity remain separate.

Simulator coverage adds difficulty availability/debounce/confirmation, native control wiring, result counter mapping and untextured solid-rectangle GPU rendering at every display scale. See the associated Actions run for Apple results; locally generated host results alone do not establish Apple correctness.

## Original execution recovery foundation, 2026-11-11

The replacement page flow is no longer accepted as original-runtime migration. A preserved local branch, `codex/component-harness-c9cf3ae`, identifies the earlier playable harness. Its continued compilation is not evidence of AVS boot.

New bounded original-code comparisons pass: 6,120 TEST navigation/exit-flag cases and both complete menu tables; 512 game-entry identity cases; 256 AVS product-mode cases comparing all 2,528 configuration bytes and correction logs. No scene success, AVS service success, server traffic or NVRAM writes are synthesized. The modules are not wired into a pretend successful bootstrap. Full service initialization, actual TEST subscene dispatch and original gameplay ownership remain outstanding.

## AVS import/mount and TEST wait recovery, 2026-11-11

All 36 portable C++ test programs and nine Python tests passed locally. Final binaries passed 281 original AVS configuration comparisons, 960 filesystem-dispatch comparisons and 7,698 TEST wait-state comparisons. The configuration oracle compares all 2,528 bytes, including actual original XML values prepared as an offline typed fixture. The defaults-only case executes original instructions without replacements; override cases replace only property path lookup. Filesystem comparisons capture actual original dispatch instructions with backend calls intercepted. TEST comparisons replace only the two external EA3 operations.

A native data-contract check composes typed property import, product-mode normalization and mount request capture in both product modes. This does not execute descriptor/thread/heap initialization between those phases. The app still uses the existing component harness; full AVS/EA3 services, original scene ownership and TEST rendering are not newly enabled. No resource conversion, NVRAM write or game-server traffic occurred. Apple compilation and simulator checks are reported by the corresponding Actions run, separately from local evidence.

## Native AVS service recovery, 2026-11-11

Original comparisons passed: 3,401 file-path normalization/hash cases without hooks; 533 property-parser cases and 20 complete property-search lookups; 18,244 descriptor lifecycle commands including 768 bulk cleanup calls; 400 original vector-read comparisons against generated real host files; 803 XML metadata comparisons without hooks. The boot importer still passes all 281 image comparisons after integration with recovered property search. Each component guide identifies its substituted environment and unsupported domains.

Cabinet configuration tests write only generated fixtures beside the host executable. They verify first-version backup retention, byte-preserving replacement, missing directories, disallowed paths and failure before replacement when backup storage is unavailable. These are native storage-policy tests, not original XML serialization evidence. No original resources or configuration were changed. Complete boot, device startup and live server compatibility remain pending.

Final Windows service build passed all 42 C++ test programs and nine Python tests. Apple/ARM64 build results belong to the corresponding Actions revision and remain separate from these local checks.

## Original startup prefix and concrete service dependencies, 2026-11-12

All 47 Windows C++ test programs pass. Original-instruction comparisons pass for 56 complete XML documents (42 trees and 14 rejected inputs), 2,004 mutex ownership commands, five main-thread priority inputs, 500 mount/path mappings and 1,259 mount option strings. The XML oracle executes original property_create and insert_read, substituting only its input reader; original configuration and CP932 bytes are included. Other component guides record OS callback substitutions and unsupported boundaries.

Apple tests cover the new startup adapter and root selection. At bb19e63, [Actions 43087472168](https://github.com/JamesLewisLiu/RBiOS/actions/runs/43087472168) passed 47 portable C++ tests, nine Python tests, the arm64 archive/minimum-OS check and all 48 simulator tests. Matching IPA/TIPA packages were produced. The default runtime deliberately stops at the incomplete thread bootstrap. Neither this prefix nor independent service checks establish AVS initialization, original TEST, device play or live network compatibility.

## Native worker recovery, 2026-11-12

All 49 Windows C++ test programs pass after integrating bootstrap policy and native workers. Original comparisons pass for 1,024 bootstrap configurations, 36 affinity sequences, 17 pool constructions and 74 task transitions. OS operations are captured in the original oracle; the native comparison uses real worker threads. Assignment targets an explicitly selected slot, so the oracle does not claim complete original task admission or retired-list recycling.

Native failure tests cover callbacks, task exceptions, tasks returning or throwing while holding recursive locks, preservation of another thread's ownership, self-wait/self-join rejection and stop while work is executing. These are native exception-containment checks, not substitutes for missing original task behavior. Default startup remains stopped before full AVS boot. Apple verification for this increment belongs to its subsequent Actions revision.

## Finite tasks, resource pools and alarms, 2026-11-12

All 52 Windows C++ test programs pass after integrating the latest services. Resource pools pass 18,894 original allocator/free/query commands. Worker admission passes 48 configurations and 4,800 checkout/recycling operations, plus two original export-091 descriptor-exhaustion cases. Alarm record and dispatch state passes 254 comparisons, including 64-bit periods and repeated raw-clock wrap. Each oracle documents its OS/caller fixtures; none is a complete original-process execution.

Native regressions also cover externally pooled mutexes, deferred descriptor owner teardown, stale-token rejection after payload reuse, admission during shutdown and bounded alarm semaphore wake counts. These failure-containment checks are separate from original-instruction comparisons. The alarm oracle's synchronization hooks do not validate the native semaphore limit or scheduling.

The previous worker revision 9056cb0 passed [Actions 43106827921](https://github.com/JamesLewisLiu/RBiOS/actions/runs/43106827921): 49 portable tests, nine Python tests, an arm64 archive with minimum OS 14.0, and all 48 simulator tests. Its matching IPA/TIPA artifact is retained by Actions. The current service revision has its own Actions record; Windows results alone do not establish Apple correctness. No device gameplay, full AVS boot or live server compatibility is claimed.

## Native AVS service startup, 2026-12-19

The owner now executes through the time service and stops before registration at `10013E00`. All 58 Windows C++ test programs and nine Python tests passed. The extended boot oracle passed 35 instruction comparisons, including the supplied resource counts. The independent pool and mount lookup regressions passed 18,894 commands and 500 cases. See [boot services](AVS_BOOT_SERVICES.md) for inputs, substitutions and limits. No EA3, original game scene, live server or device result is implied.

## Native filesystem and cabinet clock, 2026-12-19

With the selected root, boot now reaches the network boundary `10014140` after six registrations, three default `fs` mounts and an actual read of the supplied clock. The portable check used matching cabinet settings, no write destination and no live network. The previous [Actions run for d2e624f](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50500080902) passed; that archive stops before registration.

All 59 Windows C++ programs and nine Python tests passed. Original instruction checks passed for 35 startup cases, 36 [mounted clock round trips](AVS_NATIVE_FILESYSTEM.md), 281 configuration images, 960 mount dispatches, 500 path mappings and 1,259 option parses. Re-running the two-sided chart harness completed 9,236 sessions with output matching both prior per-side logs line for line. All 4,834 files in the game asset snapshot matched. These are not whole-client traces or physical-device acceptance.

## Local network startup, 2026-12-19

The native owner initialized the address cache and five local protocols using the actual verified configuration image and the original cabinet clock. It stopped at `100142D0` before SNTP. No DNS, remote endpoint, login, game executable or live cabinet write was used. [Actions for 8c6a00c](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50503475751) passed; its package predates network registration.

The [network bootstrap oracle](AVS_NETWORK_BOOT.md) passed 161 cases, including all combinations of the four protocol flags. Native tests also check duplicate owners, partial rollback, slot boundaries, descriptor and condition-state exhaustion. Registration is not verification of any network exchange.

All 60 Windows C++ tests and nine Python tests passed for this increment. Reruns passed the 281 configuration, 35 startup, 36 mounted cabinet and 161 local network cases. Both complete 4,618-session chart logs matched the prior baselines. The 4,834-file asset snapshot matched. The host XML fixture check does not replace Apple parser or device validation.

## Offline SNTP, 2026-12-20

The selected configuration now starts a real waiting task and binds clock selectors 1 and 3. The read-only cabinet run considered three candidates (one configured and two fallback names), with no DNS lookup or external adjustment. It reached the optional netsci registration boundary `10014310`. Missing and invalid time backups fall back to local clocks. See [offline SNTP](AVS_SNTP.md).

All 61 Windows C++ test programs and nine Python tests passed. Original-instruction checks passed for 210 SNTP settings cases, 1,028 clock pairs, 281 configuration images, 35 startup cases, 36 mounted clock round trips and 161 network cases. The [previous Apple build](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50506386498) passed but predates SNTP. No full client, device or server result is claimed. Both 4,618-session stage logs matched the previous per-side baselines and all 4,834 original asset snapshot entries matched.

## Offline AVS core finish, 2026-12-20

For the selected cabinet configuration, the native owner now reports the [core finish marker](AVS_BOOT_FINISH.md) and the next unsupported launcher transport stage. This is not EA3 or a playable Release. The previous [SNTP Apple build](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50511734268) passed, before this logger integration.

All 62 Windows C++ test programs and nine Python tests passed. The 36 mounted clock cases now also compare the optional device failure, logger heap delta, group 1 and the core finish store. The 35 prefix, 281 configuration, 161 network, 210 SNTP configuration and 1,028 time-pair checks passed. Each has the platform and fixture limits in its own evidence guide. Both per-side logs matched all 9,236 previous stage sessions. All 4,834 original asset snapshot entries matched. The logger, SNTP, native filesystem and runtime suites each survived 12 repeated runs.

## Post-AVS launcher and original game init, 2026-12-20

The [launcher](ORIGINAL_LAUNCHER.md) moved the supplied offline path through the matching game entry checks to EA3 service configuration. The original cabinet files already had the required game markers and APS value. No existing file was changed in the read-only run. Real TLS traffic, EA3 boot and game main remain unverified. The previous [AVS finish build](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50515121439) predates these adapters.

Windows passed 63 C++ programs and nine Python tests. Original comparisons passed for 82 XML documents (64 decoded trees), 803 XML metadata cases, 512 entry-identity cases, 18 complete entry control-flow fixtures, 35 AVS prefix cases, 36 mounted finish cases and 161 protocol registration cases. Both chart logs matched the 9,236 original harness baselines. The 4,834-file asset snapshot matched. Fixture scopes and limitations are documented separately.

## EA3 configuration and XRPC call boundary, 2026-12-20

The [EA3 bootstrap](EA3_BOOTSTRAP.md) runs after matching game initialization. The mounted host test reached `libavs-win32-ea3.dll:10010FE0`, with 24 cabinet files unchanged and no server contacted. An aggregate comparison caught an account precedence difference: configured-only is valid even when the AVS environment lacks the account field. Both the native path and its regression now cover this case. The previous [Apple build at f697e16](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50534033854) passed 50 simulator tests before this EA3 integration.

Windows passed 64 C++ programs and nine Python tests. The paired AVS/EA3 instruction harness passed 99 boot-prefix cases and 3,449 separate map, validation, URL and finalizer cases. Rechecked 18 game-entry decisions, 281 AVS configuration images, 35 aggregate boot cases, 36 mounted finish cases, 161 network registrations, 210 SNTP configurations and 1,028 clock pairs. The two per-side logs matched all 9,236 baseline sessions, and the 4,834-file asset snapshot matched. These are offline fixtures and regression checks, not completed EA3 boot, full-scene parity, device play or online verification.

## EA3 local XRPC registration, 2026-12-20

The [XRPC registry](EA3_XRPC.md) now prepares seven modules, eleven methods and three finalizers before stopping at `libavs-win32-ea3.dll:100120F0`. The [preceding build](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50538561327) at `738e9a3` passed 50 simulator tests with two offline starts through XRPC entry. Its downloaded IPA and TIPA matched byte for byte, targeted arm64 with minimum iPadOS 14.0, and did not include original game assets. That run predates registration.

The additional 80 paired AVS/EA3 registration cases passed alongside all 3,548 earlier instruction comparisons. Rechecked all 64 portable programs, nine Python tests and the AVS boot, configuration, clock, network and game-entry comparisons listed above. The selected root reached the service-list boundary without changing any of the 24 cabinet files. All 4,834 asset snapshot entries matched. Both per-side logs matched all 9,236 baseline stage runs. No request was transmitted and no actual service method was invoked.

## Service-list worker, event and double buffers, 2026-12-20

The [service-list owner](EA3_SERVICE_LIST.md) reached keepalive at `libavs-win32-ea3.dll:10013680` with one configured entry and no external name resolution. The 24 mounted cabinet files were unchanged. The preceding [c675592 build](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50539990526) passed 50 simulator tests through initial XRPC registration only.

Windows passed 65 C++ test programs, nine Python tests, 3,628 prior EA3 comparisons, and 982 additional event, string, address, service-list, message and integrated route cases. Repeated the AVS configuration (281), boot (35), mounted finish (36), network (161), SNTP (210 configurations and 1,028 clock pairs) and game-entry (18) checks. The service-list, launcher and runtime programs each passed 12 successive runs. Both stage logs matched all 9,236 regression cases; 4,834 original asset hashes matched. No server, game main or physical iPad test took place.

## Keepalive, idle session, facility and client inputs, 2026-12-20

The [session owner](EA3_SESSION.md) reached `ea3_new` at `libavs-win32-ea3.dll:1000BE98`. It restored the supplied keepalive backup and started the empty-session task. All 24 mounted cabinet files were unchanged. The prior [0a58ae8 Apple build](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50543498719) passed 50 simulator tests through keepalive entry. Its downloaded unsigned packages were identical ARM64 builds targeting iPadOS 14.0.

Windows passed 66 C++ programs, nine Python tests, 88 keepalive, 260 group and 32 client-input comparisons plus 161 XML documents (98 decoded). All 4,610 earlier EA3 prefix and service comparisons passed. Rechecked 18 game-entry, 281 AVS configuration, 35 boot, 36 mounted finish, 161 network registration, 210 SNTP configuration and 1,028 clock cases. The session, service-list, launcher and runtime programs passed 12 consecutive runs each. Both stage logs matched all 9,236 regression cases and the 4,834-file original asset snapshot matched. No service connection, player session or physical device test was performed.

## Primary EA3 owner, 2026-12-20

The [primary client](EA3_PRIMARY.md) reached the POS entry `libavs-win32-ea3.dll:10025330` on the mounted configuration, with two 102,400-byte XRPC buffers, six initial machine records and nine registered modules. No external call was made and all 24 cabinet files were unchanged. The preceding [Apple run at c0d79d2](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50546125496) passed 50 simulator tests through client allocation entry only.

Windows passed 67 C++ test programs and nine Python tests. New comparisons covered 144 lifetimes, 1,024 packed words, 2,100 conditional dispatches and 16 module selections. All 4,990 preceding EA3 comparisons and the XML, game-entry, AVS boot, network registration and clock suites passed again. The primary, session, service-list, runtime and launcher suites each passed twelve successive runs. The full 9,236 stage harness runs matched baseline and all 4,834 asset hashes matched. The transition comparisons do not run service methods or establish actual game or device behavior.

## Cabinet POS configuration, 2026-12-20

The [POS owner](EA3_POS.md) reached bookkeeping entry at `libavs-win32-ea3.dll:100199C0`. The read-only check preserved all 24 selected cabinet files. The original and native paths agreed on the 13,168-byte packed subtree allocation, 35 rules and 34 distinct event names. The preceding [05da616 Apple build](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50549233219) passed 50 simulator tests through POS entry. Its downloaded packages matched and targeted ARM64 and iPadOS 14.0.

Windows passed 68 C++ programs and nine Python tests. The new harness matched 81 property statistics, 178 synthetic scenarios and the selected cabinet configuration, including 88 matched rejections. All 8,274 earlier EA3 comparisons and the XML, game-entry, AVS boot, network and clock suites passed again. The POS, primary, session, service-list, runtime and launcher programs each passed twelve successive runs. Both stage logs matched 9,236 baseline runs and all 4,834 original files matched the asset snapshot. Bookkeeping, game main and physical iPad verification remain open.

## Cabinet bookkeeping dispatcher, 2026-12-20

The native [bookkeeping owner](EA3_BOOKKEEPING.md) loaded all three original banks and reached share initialization at `libavs-win32-ea3.dll:10028B40`. The read-only adapter reported an unavailable write rather than changing a file. All 24 mounted cabinet files were unchanged. The prior [POS build at 4e24e26](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50553051131) passed the ARM64 archive and 50 simulator tests before this integration.

Windows passed 69 C++ programs and nine Python tests. The new paired harness covered 24 worker cases, 144 scheduled passes and 1,204 command cases. The 295 observed vector writes went to isolated memory. A separate temporary-directory test checked the first backup across a restart. The preceding EA3, XML, AVS, game-entry, network and clock checks passed again. Seven startup suites each passed twelve repeated runs. The 9,236 stage harness results matched the baseline and 4,834 file hashes matched. No live server or physical iPad test took place.

## Shared cache startup, 2026-12-20

The [shared cache](EA3_SHARE.md) loaded the mounted 1,128-byte property workspace, set up 10 entries, four command slots, a 100 ms alarm and a priority-2 command task. The directory opened with no files. The next required operation on this configuration is the cache listener at `libavs-win32-ea3.dll:10035A30`. No listener, discovery or download was started. The preceding [bookkeeping build at c29a3d2](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50556572233) passed 50 simulator tests. Its downloaded unsigned packages were byte-identical ARM64 builds targeting iPadOS 14.0.

Windows passed 70 C++ programs and nine Python tests. The new harness matched 232 startup cases including 45 rejections, and 164 synthetic cache file cases including 82 rejected files. The AVS, EA3, game-entry, network and clock comparisons passed again. Eight startup programs each passed 12 successive runs. The 24 selected cabinet files were unchanged. Both stage logs matched all 9,236 baseline results and 4,834 original files matched their hashes. These results do not establish full EA3 boot, game main, TEST, server interoperability or physical device behavior.

## Offline cabinet cache peers, 2026-12-20

The [cache peer owner](EA3_CACHE_PEERS.md) bound only to loopback, declined unregistered peers and took the original unavailable-interface branch. Both the mounted path and the explicit listener-disabled fixture reached `libavs-win32-ea3.dll:10019500`. The earlier [cache command build at f4fbca3](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50559754106) passed 50 simulator tests. Its downloaded ARM64 packages were byte-identical and targeted iPadOS 14.0.

Windows passed 71 C++ programs, nine Python tests and all 15 external comparison suites. The new paired coverage comprised 80 listener, 12 discovery and 301 tag/filter cases. Nine startup tests passed 12 runs each. The selected 24 cabinet files remained unchanged, 4,834 file hashes matched and the two stage logs matched 9,236 baseline runs. No LAN peer data, live game service or physical device test was involved.

## EA3 package service startup, 2026-12-20

The mounted [package tasks](EA3_PACKAGES.md) started without a remote endpoint. The share stack fixed nine callbacks and the EA3 owner reached eacoin initialization at `libavs-win32-ea3.dll:10006930`. The preceding [cache peer build at 9aba2fa](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50562151294) passed 50 simulator tests. The downloaded ARM64 packages were byte-identical with minimum iPadOS 14.0.

Windows passed 72 C++ test programs, nine Python tests and 16 external suites. New comparisons comprised 720 full timer sequences, 72 package startup cases and 70 isolated decoded-list cases. Ten startup tests passed 12 runs each. The 24 selected cabinet files remained unchanged. Both stage logs matched 9,236 baseline runs and 4,834 asset hashes matched. No package transfer, external service, game main or physical iPad test was performed.

## EA3 eacoin cabinet startup, 2026-12-20

The mounted [eacoin owner](EA3_EACOIN.md) loaded two rules, allocated two slot records including zero and registered two additional event names. The offline worker waits without submitting a command. The next dependency is `libavs-win32-ea3.dll:1001FD80`. The preceding [package service build at 6972fab](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50563983152) passed 50 simulator tests. Its downloaded ARM64 packages were byte-identical with minimum iPadOS 14.0.

Windows passed 73 C++ programs, nine Python tests and 17 external suites. The eacoin comparison covered 171 synthetic cases and one mounted configuration, including 54 matched rejections. Eleven startup programs each passed 12 runs. The 24 selected cabinet files remained unchanged. Both stage logs matched 9,236 baseline runs and 4,834 original hashes matched. No live login, transaction, external service or device test was performed.

## EA3 diagnostics and status startup, 2026-12-20

The [diagnostics and status workers](EA3_DIAGNOSTICS.md) started on the selected offline configuration. The status owner reported selector zero pending; the outer caller reached secondary client setup at `libavs-win32-ea3.dll:10015D40`. The preceding [eacoin build at cc68665](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50565933971) passed 50 simulator tests. Its downloaded ARM64 packages were byte-identical with minimum iPadOS 14.0.

Windows passed 74 C++ test programs, nine Python tests and 18 external suites. New comparisons covered 12 diagnostic owner cases, 1,572 status decisions and 744 initial worker publications. Twelve startup programs each passed 12 launches. The 24 mounted cabinet files remained unchanged, both stage logs matched all 9,236 baseline runs and 4,834 original file hashes matched. No remote probe, game login, live service or physical device test was performed.

## EA3 secondary client storage, 2026-12-20

The [secondary workspace owner](EA3_SECONDARY.md) retained the primary client on the zero-count mounted path. The next startup call is `libavs-win32-ea3.dll:1000C0E4`. The preceding [status build at 8855d93](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50568420169) passed 50 simulator tests, with byte-identical ARM64 packages targeting iPadOS 14.0.

Windows passed 75 C++ programs, nine Python tests and 19 external suites. The new comparison matched 192 original lifetimes including 48 zero-count cases and up to 24 simultaneous secondary workspaces. Thirteen startup programs each passed 12 runs. The 24 selected cabinet files were unchanged, both stage logs matched the 9,236-run baseline and 4,834 original file hashes matched. No external transaction, player attachment, gameplay or device test was performed.

## Primary event task and offline EA3 return, 2026-12-20

On the selected directory the [primary event loop](EA3_EVENT_LOOP.md) dispatched bits 28, 12 and 30. The original service hostname was not resolved in the offline profile. The native lookup yielded `-7` and the independent status task published phase 1 / code `2002`. Two watchers were registered, the 18-entry finalizer was fixed and EA3 boot returned to the launcher. The next call is `reflecbeat.dll:10168AA0`. A synthetic numeric endpoint instead stops at the request encoder, without a fake network response. The preceding [secondary client build at 26a9240](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50570237667) passed 50 simulator tests. Its ARM64 archives targeted iPadOS 14.0 and matched byte for byte.

Windows passed 76 C++ test programs, nine Python tests and 20 external suites. New comparisons covered eight initial event sequences, 16,384 group decisions, 80 timer sequences and 204 service overrides. Fourteen startup programs passed 12 runs each. The 24 selected cabinet files remained unchanged, both stage logs matched the 9,236-run baseline and 4,834 original file hashes matched. This establishes an offline boot return, not successful online service, execution of game main, TEST or device validation.

## Game main and display setup, 2026-12-20

The [game main prelude](ORIGINAL_GAME_MAIN.md) runs after the offline EA3 return. The mounted host constructed CApp, seeded both streams and waited three seconds. It reported region 0, EA3 service code 2002 and no platform at `10168F20`. With a successful display the native owner now stops before `100907A0`. The preceding [EA3 return build at d5f6c56](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50573280898) passed 50 simulator tests. It predates this Metal work.

Windows passed 77 C++ programs, nine Python tests and 21 external suites. The new 720 original-instruction comparisons covered 360 matched failures and 360 simulated device successes through the game boot call. All 15 startup programs ran 12 times each. The 24 selected cabinet files remained unchanged. The two stage harness logs matched the 9,236-run baseline and 4,834 original file hashes matched. This is not a physical device, scene or live server check.

## Game data construction and initial dispatch, 2026-12-20

[Game data](ORIGINAL_GAME_DATA.md) now constructs all 33 owners and runs the first ten virtual initializers in order. Eight paired runs covered four regions and two clock series. The 16 normalized memory snapshots matched the original instructions at construction and before the cabinet settings callback. The latter snapshot comprised 80 allocations, 7,689,512 payload bytes and 66 links. All 3,780 record slots matched, including 273 in initial state 2. The two mounted launches separated the missing window adapter (`10168F20`) from the test recording display with real tables (`10095240`). Neither is a hardware graphics test.

Windows passed 78 C++ programs, nine Python tests and 22 external suites. Sixteen startup programs passed 12 runs each. The 24 selected cabinet files were unchanged, both stage harness logs matched the 9,236-run baseline and all 4,834 original file hashes matched. The preceding [game main build at 06d321c](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50576854938) passed 50 simulator tests, with two Metal launches at 100% and 50% scale. Its 621,479-byte ARM64 packages matched and targeted iPadOS 14.0. That build predates game data. No physical device or online session is claimed.

## Cabinet settings, reload and play log, 2026-12-20

The [cabinet callbacks](ORIGINAL_CABINET.md) run as game-data slots 10 and 11. On the mounted directory the test-only display recorder reached `1008F520` after 12 initializers. Four binary settings loaded. The disabled write was reported, EA3 reopened the existing options, and the play log stayed in memory. Two generated writable launches changed a binary tax setting, checked option replacement and retained the first backup. No TEST menu, user history write, live transaction or physical device check was performed.

Windows passed 79 C++ programs, nine Python tests and 23 external suites. The new 3,790 original comparisons covered 2,048 input masks, 252 calendar cases, 1,400 price cases, 72 binary-field variants, 12 synthetic logs, five property failures and one mounted configuration. Seventeen startup programs passed 12 launches each. The 24 selected cabinet files stayed unchanged, both stage logs matched all 9,236 baseline runs and all 4,834 original file hashes matched. The preceding [game data build at 4e95c98](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50579138395) passed 50 Apple simulator tests, with matching ARM64 packages targeting iPadOS 14.0. It predates the cabinet callback.

## Complete cold game-data dispatch and game drive, 2026-12-20

The [late game data and file-cache caller](ORIGINAL_GAME_STORAGE.md) now run after the cabinet callbacks. Twelve paired runs compared 36 normalized snapshots, including 33 initializers, four auxiliary owners, all 75,718 final links and 7,689,676 bytes of payload. Six sorts and 5,670 draws per run produced 768 hit chart rows with the supplied table. Four runs forced ties. Twenty isolated storage cases covered ignored registration failures and the nonpositive mount return path (1103). The second mounted launch used the display recorder, registered `ramfs` and mounted `/e_drive`. It stopped at `1007DC80`, before game network setup. No completed BM2D, scene or device run is claimed.

Windows passed 79 C++ programs, nine Python tests and 23 external suites. Seventeen startup programs each passed 12 runs. The 24 selected cabinet files stayed unchanged, the stage logs matched the 9,236-run baseline and all 4,834 original file hashes matched. The preceding [cabinet build at 8a0d7c2](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50582504475) passed 50 simulator tests. Its ARM64 packages matched and targeted iPadOS 14.0. It predates the ranking and mount work.

[Actions 50584826845](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50584826845) built the ARM64 archive but failed the simulator launcher assertion: three mounts were present, not four. The fixture omitted the optional `/dev/raw` device at offset 1217. The corrected Apple and portable display fixtures include the raw device and the scoped game-drive directory, and both require four mounted devices. The production mount logic is unchanged. The corrected portable suite passed before resubmission.

## Game network system on the offline path, 2026-12-20

The [game network initializer](ORIGINAL_GAME_NETWORK.md) retains the original distinction between the inner return and outer allocation. The recording-display launch with the mounted module found no cabinet interface, released both loopback sockets, registered twelve stream and eight datagram bindings, and reached the BM2D allocator at `10024490`. No packet, positive service response or login was used. The [previous drive build at bcefda6](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50585758617) passed all 50 Apple simulator tests. Its two 652,564-byte ARM64 packages matched and targeted iPadOS 14.0. It predates this network increment.

Windows passed 80 C++ programs, nine Python tests and 24 external suites. Paired tests checked 472 game-network lifetimes and 400 AVS projections. The 336 successful initializer returns and 28 populated endpoint pairs used synthetic interface and facility fields, not a live server. All 18 startup programs passed twelve runs each. The two mounted launches left the 24 selected configuration files unchanged. The stage logs matched all 9,236 baseline runs and the 4,834 original file hashes matched. BM2D, scenes and physical-device acceptance are pending.

## BM2D and animation bootstrap, 2026-12-20

The [BM2D cold start](ORIGINAL_BM2D.md) initializes both animation heaps, stream and render records, default package, device effects and the first manager reset. With original module data and the recording display the launcher reached `1005FB50`. The paired checks ran the four source images with each value of the color write-mask flag. Both compared 7,274,758 normalized bytes. The original D3D9 calls were fixtures, not physical rendering tests. The previous [network build at 978675d](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50589667689) passed 50 simulator tests; its ARM64 packages matched and targeted iPadOS 14.0. That revision did not contain the new BM2D pipelines.

Windows passed 81 C++ programs, nine Python tests and 25 external suites. Nineteen startup programs each passed twelve runs, with the two real loopback tests scheduled separately. All 24 selected cabinet files remained unchanged, 9,236 harness runs matched their baselines and the 4,834 original file hashes matched. Complete movies, scenes, an online session and M1 hardware performance remain unverified.

## Resident graphics and imagefs, 2026-12-20

The [resident dispatcher](ORIGINAL_RESIDENT.md) reached the sound owner at `1006BFE0` using the six original archives and a recording display. All 482 member payloads matched the raw archive reader. Six sheets contained 241 images. The loader bound 15 streams with 1,882 indexed root frames and 191 geometry records. The instruction checks covered seven group scans with failures, 24 BM2D resource paths, eight image-name cases, five seeks, one stat record and the AFPU and AFP handle sequences. These checks do not establish movie-global execution or rendering parity.

Windows passed 82 C++ programs, nine Python tests and 26 external suites. Twenty-one startup programs each passed twelve runs. The read-only startup checks left 24 cabinet files unchanged. Both stage logs matched the 9,236-run baseline, and all 4,834 original file hashes matched. The prior [BM2D build at 27c6bc1](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50594199717) passed 51 simulator tests and package checks; it predates resident loading. No physical-device, title, TEST or online acceptance is claimed.

## System sound and music, 2026-12-20

The [native sound owner](ORIGINAL_SYSTEM_SOUND.md) reached `10169980` with the recording display and audio sink. The original comparison covered the 10,815,280-byte owner and 2,808 control bytes. All 234 cold effects loaded, including 47 PCM and 187 MS ADPCM files, for 676 voice pairs and 24,876,029 frames. The source instructions agreed on 1,352 volume calls, 468 channel masks, 60 pan/gain cases and 234 play calls. The WinMM hardware mixer remains unavailable.

The 244 referenced SD9 files, including alternate sounds, matched independent FFmpeg PCM digests over 146,129,588 bytes. Every supplied 2DX file passed a separate centered render and comparison: 1,375 files, 3,493,242,592 stereo frames and 13,972,970,368 PCM bytes, with no extracted audio saved. This proves neither physical output timing nor complete scene-driven playback.

A Windows stress run exposed a configuration replacement failure in a generated bookkeeping directory. The [bounded rename fix](CABINET_CONFIG_STORE.md) passed 500 isolated repetitions and a persistent-lock rejection test. [Build 361633e](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50606178895) passed 52 simulator tests and matching ARM64 package checks before audio integration. After the fix, all 83 host programs and nine Python tests passed, 22 startup programs passed 12 repetitions each, and bookkeeping and the read-only launcher were rechecked. All 28 external suites passed. The 9,236 stage logs matched, as did the 4,834-file original asset snapshot. No live server or M1 measurement is included.

## Word filter, 2026-12-20

The [word filter](ORIGINAL_WORD_FILTER.md) reads the original file after sound setup, preserves 860 ordered rules and appends 29 two-byte removal strings. Ten loads and 3,954 candidate comparisons agreed with the isolated original instructions, including 2,139 matches and 1,815 nonmatches. The recording-display launcher reached font startup (`100769B0`). The entry lists and candidate strings are not included in the report.

All 84 host programs, nine Python tests and 29 external suites passed. Twenty-three startup programs each passed twelve runs, and both 4,618-run stage logs matched byte for byte. All 4,834 original asset hashes matched and the 24 monitored cabinet files remained unchanged. The [previous sound build](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50607044852) passed 53 simulator tests, including offline stereo rendering and mute, before word-filter integration. Physical-device and original scene verification are pending.

## Private fonts and BM2D atlas, 2026-12-20

The [font startup](ORIGINAL_FONTS.md) advanced the read-only recording-display run to `1016A46F`. Private Windows GDI handles loaded four supplied files with ten faces. The original instruction trace produced the same ordered keys: 85,111 requests, 57,588 hits and 27,523 distinct glyphs. The bounded coverage probe matched the 54 glyph records, 36 sorted rectangles, 4,480 style bytes and all 67,108,864 atlas bytes. Three hundred additional rectangle placement cases agreed. This probe does not assert full Apple raster equivalence.

All 85 host programs, nine Python tests and 30 external suites passed. Twenty-four startup programs passed twelve repetitions each. The 9,236 stage logs, 4,834 original asset hashes and 24 read-only cabinet files remained unchanged. [Build fddc27a](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50609507348) passed 54 simulator tests before this font step. Interactive game scenes, physical-device and network acceptance remain open.

## Error status, CBootScene admission and loop entry, 2026-12-20

The [process dispatcher](ORIGINAL_PROCESSES.md) validates 74 registrations from the original module and admits the boot scene into layer 4, slot zero. The paired checks compared 13 error-status images and all 39 allocated records, then checked 360 registration-table variants and 5,050 performance-counter samples. The read-only recording-display run completed the CApp initialization path with physical I/O unavailable. It reached `10169D53` after the first clock sample, before processing events or drawing a frame.

All 86 host test programs, nine Python tests and 31 external suites passed. Twenty-five startup programs passed twelve repetitions each. The 9,236 stage logs, 4,834-file asset snapshot and 24 selected cabinet files matched. The [preceding font build](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50613114843) passed 55 simulator tests, including the generated private collection and Metal glyph readback. It predates process admission. No physical display, title, TEST or live session acceptance is claimed.

## First CBootScene frames, 2026-12-20

The read-only recording-display run [entered the boot scene](ORIGINAL_BOOT_FRAMES.md) and presented five frames before the sixth update reached `1005CD40`. The original process instructions agreed on 47 normalized snapshots and batches, including 150 print calls and ten hidden primitive submissions. With identical private GDI metrics, all 26,880 bytes of the 960 vertices matched the original lookup and geometry path. Six separate offline network passes matched, including one invalid-socket heartbeat rejection. No packet was sent. A missing update directory, window close, first-frame presentation failure and cancellation at each new boundary were tested using generated inputs.

All 86 C++ host programs, nine Python tests and 31 external reports passed. Twenty-five startup programs passed twelve consecutive runs. Both 4,618-row stage logs matched the saved baselines. All 4,834 original asset hashes matched and the 24 monitored cabinet files were unchanged. [Build 0ab7643](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50616551276) passed 55 simulator tests before this frame work. The device worker, original error handling, interactive menus, device tests and live service remain open.

## Original device worker and USB error wait, 2026-12-20

The [device worker](ORIGINAL_DEVICE_BOOT.md) now runs on the actual AVS pool. The read-only mounted recording-display run showed status 3 and detail 3 for the first check. The task completed, was joined and released, and the original callback kept rendering in `100EAC8B`. Missing factory media, an absent marker and two readable markers matched the isolated worker. Both device discovery attempts failed at the unavailable SetupAPI fixture. The native single-worker fixture also exercised pool exhaustion and cancellation. A fixture race between task completion and worker idle publication was corrected by awaiting both events; 32 consecutive focused runs then passed.

The paired checks covered an additional 69 batches, 278 normalized records, two cabinet languages, eight AFPU image fields and 1,146 glyph vertices (32,088 bytes at common GDI metrics). The Windows build passed 87 C++ test programs, nine Python tests and 32 external reports. Twenty-six startup programs passed twelve consecutive runs each. Both stage logs matched all 9,236 prior sessions. The 4,834 asset hashes and 24 monitored cabinet files were unchanged. The [preceding frame build](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50622912512) passed 55 simulator tests before device-task integration. This is an original failure scene, not a successful cabinet, TEST or title sequence.

## Cabinet input, 2026-12-20

The [control port](ORIGINAL_CABINET_INPUT.md) was compared against five original button definitions, 245 hit points, 260 repeat counters, 3,724 port and merge samples, 1,686 contact frames and 1,056 error-row decisions. The independent TEST oracles passed 6,120 menu updates and 7,698 readiness cases. The live owner sampled TEST, SERVICE and an up press on the read-only recording-display path. Releasing them left the first error row active as required. No device success, credit, card response or navigation shortcut was injected.

The Windows run passed 88 C++ programs, nine Python tests and 35 external reports. Twenty-seven startup programs passed twelve repetitions each. The two stage logs matched all 9,236 previous sessions, all 4,834 game asset hashes matched and the 24 monitored cabinet files were unchanged. [Build dffed56](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50628818463) passed 55 simulator tests including the device error and Metal panel readback before integration of the cabinet controls. Hardware, TEST scene entry and live service validation are pending.

## Main TEST owner and EA3 abort, 2026-12-20

The [process 38 controller](ORIGINAL_TEST_MAIN.md) matched 24 isolated original lifetimes, 2,304 update and draw batches, 72 resume calls, 835 requests for a child and 61 requests to exit, including 35 event-mode exits. The EA3 comparison matched 256 local abort/reset cases and 2,688 slot images. Two native test runs with the read-only mounted tables and graphics submitted eight frames, 24 button sprites and 13,248 glyph vertices. The loaded four-byte book setting serialized to the original binary document. Generated roots verified first-backup retention across two replacements. The production USB error does not invoke the factory or write the TEST setting.

All 89 Windows C++ programs, nine Python tests and 36 external reports passed. Twenty-eight programs passed twelve repetitions each. All 9,236 stage results, the 4,834-file asset snapshot and 24 monitored cabinet files matched. [Build eec4373](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50633076535) passed 58 simulator tests before this change. The main page comparison does not establish actual process 3 dispatch, completed subscenes, iPad hardware validation or server acceptance.

## Process mail and TEST parent, 2026-12-21

The [dispatcher and TEST lifecycle](ORIGINAL_TEST_FLOW.md) matched 2,560 records across 32 isolated lifetimes, 256 router batches, 80 controlled parent decisions and 816 transition cases. The native read-only mount produced six clear-only frames and six page frames with 18 sprites and 9,936 glyph vertices. All 24 monitored configuration files remained unchanged. The game-data comparison checked 24 additional pre-play resets with 25 callbacks and 47 clock reads each.

All 90 Windows C++ programs, nine Python tests and 37 external reports passed. Twenty-nine programs each completed twelve consecutive runs (348 launches). Both stage logs matched the previous 9,236 runs; the 4,834-file asset snapshot also matched. The [preceding Apple build](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50641226544) passed 59 simulator tests before this increment. Exercising process 3 in isolation does not prove admission from boot, operational TEST subpages or device play.

## Nested TEST display checks, 2026-12-21

[SCREEN CHECK and COLOR CHECK](ORIGINAL_TEST_DISPLAY.md) entered through the parent and main page in an isolated dispatcher. Sixty nested lifetimes across four regions and fifteen touch slots added 240 original subpage draws. The flow comparison now checks 7,600 records, including the two complete mailboxes and the submitted 20-byte rectangle and line vertices. The separate read-only native run produced 40 frames, 82 sprites and 46,320 glyph vertices, with all 24 settings files unchanged.

The 90 portable test programs, nine Python tests, 37 external reports, 9,236 baseline stage records and 4,834 original-file hashes passed. The 29 selected programs completed 348 additional launches. [Build 130546d](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50662538711) passed 60 simulator tests before these subpages were added. The new Metal test uses generated inputs. No hardware, live service, complete TEST or playability claim follows from these comparisons.

## TEST I/O menu and unavailable driver, 2026-12-21

The [I/O checks](ORIGINAL_TEST_IO.md) add 48 lifetimes with 1,392 draws, 128 of them with the extra indicators visible. The complete TEST flow comparison covers 16,096 records. Two read-only mounted lifetimes visited INPUT, OUTPUT, SCREEN and COLOR through the dispatcher, submitted 74 frames with 172 sprites and 75,648 glyph vertices, and left all 24 monitored files unchanged. No switch result was used to report physical hardware success.

All 90 Windows test programs, nine Python tests, 37 external reports, 9,236 baseline stage records and 4,834 original-file hashes passed. [Build d644ccf](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50724932853) passed 60 simulator tests before this change. The fixtures exercise either an isolated TEST parent or the Release boot path to USB error 1. Neither demonstrates a physical cabinet-to-game round trip.

## TEST lamp requests, 2026-12-21

The [lamp owner](ORIGINAL_TEST_LAMP.md) matched four additional regional lifetimes, 8,116 lamp draws and 5,648 requested group outputs. The aggregate flow comparator checked 56,944 records. The comparison caught a difference in the first pole mask on entry to scrolling mode. The corrected implementation emits the original two successive bit-zero requests. No physical port was driven.

Two read-only mounted lifetimes produced 98 frames, 244 sprite submissions and 99,600 glyph vertices. All 24 monitored configuration files remained unchanged. Ninety C++ programs, nine Python tests and 37 external reports passed. Both 4,618-line stage logs matched, and all 4,834 asset hashes were unchanged. [Build 7353243](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50741219303) passed 60 simulator tests before the lamp owner was added. Physical lamp behavior and the normal TEST admission path are not established by this comparison.
