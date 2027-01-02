# Current status

[Cabinet test sessions](EA3_CABINET_SESSION.md) now have a separate per-launch authorization form and an opt-in sender for pcbtracker.alive and message.get. Ordinary Service URL use remains discovery only. Local event-loop checks reach the facility gate. Live registration and the remaining service methods are unverified.

[Primary XRPC dispatch](EA3_EVENT_LOOP.md#primary-xrpc-queue-and-replies) now queues service discovery on its dedicated worker. Reply validation rejects faulted HTTP 200 envelopes. The message reader publishes complete responses to the inactive bank and retains the prior bank on a read failure.

[Game XRPC](ORIGINAL_GAME_XRPC.md) now starts the standalone worker, creates seven game modules and registers 34 methods locally. The mounted boot test reaches the network error, enters TEST, previews lamp commands and returns through GAME MODE to the waiting notice. No live game operation is enabled by local registration.

[Cabinet startup](ORIGINAL_DEVICE_BOOT.md#remaining-boot-checks) now loads the small jackets and portrait atlas, scans chart totals and runs the game service initializer. Mounted offline and in-memory discovery runs reach the network error panel, then TEST through an input edge. [Lamp check](ORIGINAL_TEST_LAMP.md#ipad-panel-preview) now drives a read-only iPad preview. A connected session still requires a live registration path.

[Game service polling](ORIGINAL_GAME_NETWORK.md#game-service-publication) now projects the game record into scene selection before dispatch. The scene 20 log reports state changes and EA3 retries. Authenticated requests remain outstanding.

[Service discovery](EA3_CONFIGURED_DISCOVERY.md) now reuses an observed direct IPv4 peer for matching service origins. The [tracker response](EA3_TRACKER_EVENTS.md) reads all four callback attributes from XML and binary properties in offline tests. No live cabinet registration has been verified.

[EA3 tracker diagnostics](EA3_TRACKER_EVENTS.md) distinguish an omitted tracker, an unresolved address and a resolved endpoint without a registration sender. NETWORK CHECK refreshes the published list, reevaluates the tracker and reports the result in the log and Service URL panel. Offline instruction tests now cover initial and renewal callbacks, retry and timeout clocks, rescheduling and cancellation. Default discovery still sends no cabinet data.

[BOOKKEEPING](ORIGINAL_TEST_BOOKKEEPING.md) now runs under main TEST, including the five data views, submenu, confirmations, clock warning and return. Production counter access is read-only.

[NETWORK CHECK and SHOP NAME SETTING](ORIGINAL_TEST_NETWORK.md) now run inside NETWORK OPTIONS. Configured iPads can supply the game with a local IPv4 snapshot. Diagnostics separately identify discovery, interface selection and unavailable tracker submission. The authenticated cabinet session remains unimplemented.

[The build 254 iPad crash](IPAD_STARTUP_CRASH_254.md) occurred in first-use CFNetwork configuration on a small AVS worker stack. Darwin workers now reserve more native stack space and the startup log reports major phases before handoff.

[GAME OPTIONS](ORIGINAL_TEST_GAME.md) now supports round counts, maximum continuations, shop closing, region-dependent language selection, factory defaults, save, discard and return to TEST. The main TEST menu keeps unsupported entries on screen.

[Configured service discovery and TEST recovery](EA3_CONFIGURED_DISCOVERY.md) connect the saved Service URL to the EA3 worker. NETWORK OPTIONS, CLOCK and SYSTEM INFORMATION now have dispatcher owners. Remaining unbound main TEST choices show an unavailable message without terminating the game.

[Top bar controls](ORIGINAL_CABINET_INPUT.md#top-bar-controls) provide independent TEST and SERVICE switches on the native input lease. Without a configured URL the launcher remains offline.

[SOUND OPTIONS](ORIGINAL_TEST_SOUND.md) now runs as scene 63 with level previews, timed sound checks, confirmation, cabinet persistence and return to the main TEST selection. Real iPad output and online cabinet reporting remain unverified.

[TEST surface navigation](ORIGINAL_CABINET_INPUT.md#surface-navigation-in-test) now consumes calibrated contacts on enabled main and I/O buttons. The mounted service-notice fixture reaches TOUCH PANEL CHECK, returns through GAME MODE and admits scene 4. This fixture does not verify the full production path from device startup to TEST.

[iPad lifecycle](IPAD_LIFECYCLE.md) coordinates the game display, cabinet controls and live audio session. The iPad launcher supplies an offline MBR Security Plug on the native input path. The USB I/O error remains the no-input path. Mounted TEST and guest routes are separate from production entry.

[Early retirement](GAME_PRESENTATION.md#early-stage-retirement) keeps note actors moving without further scoring, plays the failed-stage cue and advances the shutter before results. The mounted suite now exercises thirteen guest routes.

[Stage clock correction](STAGE_CLOCK.md) consumes the rendered stream position after display submission. Mounted routes include clock drift, one touch across an extra update, and health warning recovery.

[Life warning](GAME_PRESENTATION.md#life-warning) and simultaneous award and particle sequencing are covered by eleven mounted guest routes and isolated original comparisons. See [parallel validation](CI_PARALLELISM.md) for host and CI changes.

[Full Combo and Excellent](GAME_PRESENTATION.md#full-combo-and-excellent) run through the stage result transition. Two mounted guest routes achieved a 214 combo using cabinet contacts and completed the three-stage flow.

[Hold exit particles](GAME_PRESENTATION.md#hold-exit-particles) now share the native stage random stream. A mounted cabinet-input route completed three long notes and returned through the three-stage guest flow.

[Wall actors and opponent visibility](GAME_PRESENTATION.md#wall-actors-and-display-options) now follow the supplied movement and display state. The two exported wall timelines have empty display lists. The mounted tests check actor placement, timing and release.

[Judgment text and hit effects](GAME_PRESENTATION.md#judgment-text-and-hit-effects) now use the original grade lanes, impact actors, damage clips and Big Bang labels. The mounted guest fixtures cover simultaneous restarts and independent animation clocks.

[Stage audio](STAGE_SOUND.md) now dispatches profile-selected rival events from the prepared chart. The complete catalog matched the supplied sound tables in both directions. Device playback remains unmeasured.

[Local Just Reflec](STAGE_SESSION.md#local-just-reflec) now uses calibrated touch history and accounts for offline launch bonuses. The [launch movies, particle trails and meter](GAME_PRESENTATION.md#just-reflec-presentation) follow original draw and playback data. The mounted guest route is a host fixture. The simulated device handoff is not a device gameplay test.

Updated 2026-12-21. Implementation, host validation, Apple builds and device play are separate claims. The complete migration is not finished. The native menu/harness flow does not meet the corrected original-execution requirement and is not the production runtime.

| Area | Implemented or verified | Remaining work |
| --- | --- | --- |
| Default boot | Offline AVS finish, matching MBR init and [EA3 boot return](EA3_EVENT_LOOP.md) with service code 2002, then [game main and Apple display setup](ORIGINAL_GAME_MAIN.md) and [game data](ORIGINAL_GAME_DATA.md) (33 initialized), [file cache and drive](ORIGINAL_GAME_STORAGE.md), [offline game network](ORIGINAL_GAME_NETWORK.md), [BM2D cold start](ORIGINAL_BM2D.md), [six resident graphics packages](ORIGINAL_RESIDENT.md), [system sound and AVAudioEngine](ORIGINAL_SYSTEM_SOUND.md), [word filter](ORIGINAL_WORD_FILTER.md), [font atlas](ORIGINAL_FONTS.md), [CBootScene admission](ORIGINAL_PROCESSES.md), [startup frames](ORIGINAL_BOOT_FRAMES.md), [device worker](ORIGINAL_DEVICE_BOOT.md) | The extended self-check now reaches original network errors and TEST on the mounted native input path. Original error wait `100EAC8B` remains for unavailable input or plug providers. Live cabinet registration, active hardware, device gameplay and later XRPC methods remain open |
| [Cabinet input](ORIGINAL_CABINET_INPUT.md) | Right-edge controls, switch and touch repeat, original TEST mask priority, error-row policy, session-only insert/eject requests | No reader acknowledgment, credit grant, alternate scene entry or device acceptance |
| [TEST parent and page](ORIGINAL_TEST_FLOW.md) | Native mail, session reset, EA3 wait, first backup and nested [I/O](ORIGINAL_TEST_IO.md), [lamp commands](ORIGINAL_TEST_LAMP.md) and [display checks](ORIGINAL_TEST_DISPLAY.md) with return to selection tested in isolation | Active transfers, remaining operator subpages, device acceptance and physical checks remain open |
| Scope | Historical plans preserved; score/profile persistence removed | Future account data will come from a server |
| Restored core | Chart preparation, destinations, routes, states, pool ordering, touch, CPU, judgment, scoring and stage initialization | Full original page state machines, account eligibility and some presentation side effects |
| Complete-song audit | 2,309 catalog charts x both sides x auto/no-contact: 9,236 runs passed | No full original-game trace or device replay comparison |
| Hold/Switch presentation | Original geometry, textures, hidden movie bindings and updates; 62,563,101 audited ticks | Collection effects and device presentation |
| Original resources | Direct PLY/IFS/texture/SD9/2dx reading and memory decoding; all 86 large character cards verified complete | Scene text layout and device font parity, full AFP VM, dynamic page bindings, general masks and nonrectangular geometry |
| Score display | Original score/combo glyphs, score labels, normal-layout anchors and per-tick score counter; 120 drawing and 2,400 counter cases match original instructions | Animated layout and device validation of the new score labels |
| Stage frame | Original top/bottom panels, round/difficulty labels, player/orb graphics, rectangular mask and independent child clocks; 908 reference samples passed | Account text/portrait bindings, score widgets and device verification of the newly restored frame |
| AFP clocks and pools | Switch/Bigbang/background sampling, 37 descriptors, hidden playback, reuse and within-note cleanup order | Full exhaustion behavior and independent cross-note same-tick cleanup comparison |
| Menu and stage flow | Import -> original title art -> song list/search -> recovered difficulty rules -> C++ play/CPU -> result/replay page | Full original page controllers, dynamic art/font bindings and device validation of the new flow |
| Display and input | Fixed 768 x 1360, 50%-100% scaling, inverse mapping, timestamps and pause/background cancellation; simulator corner/line/nested-mask checks passed | Physical multi-touch measurements and original scene pixel parity |
| Audio | Music sample clock plus original default local hit/switch/bigbang one-shots, four-lane suppression, continuous Hold/Switch loop, original difficulty voices and predecoded SD9 buffers | Rival stream, remaining menu audio and device synchronization |
| Scores and profiles | Memory only; no database, history or upload queue | Persistence intentionally excluded |
| Networking | Original fields, selected callbacks, protocol/transport isolation, mocks and configuration | Full EA3 envelope, discovery/card/profile/score flow and URLSession bridge |
| Embedded server | Not part of the accepted client-only plan | No embedded server planned |
| Windows build | Zig C++17 and 90 test programs passed, including native AVS services and configuration backup/replacement | Not ARM64/iOS compilation evidence |
| macos-15 Actions | [I/O check build](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50741219303) at 7353243 passed the arm64 archive, minimum-OS validation and 60 simulator tests; see Actions for subsequent revisions | Simulator tests do not establish iPadOS 14.6 hardware behavior |
| M1 / iPadOS 14.6 | User reports installation and provides stage-completion screenshots with corrected field framing | New frame graphics, performance, synchronization and instrumented touch testing |
| Live server | No probe, login or upload | Offline tests do not establish live compatibility |

The DLL supplies a version check and original catalog constants. It is not loaded as executable code. The numeric core is restored from original instructions and decompilation. The menu flow combines original title/selection/result artwork and recovered difficulty rules with native controls. Static AFP page samples do not constitute recovered original scene controllers, dynamic bindings or complete menu animation.

Resources remain unchanged. Decoded pixels, PCM and AFP state live in memory. Settings cover display size, resource access and future server configuration only.

The frame implementation passed [Actions run 42052166298](https://github.com/JamesLewisLiu/RBiOS/actions/runs/42052166298). Its unsigned IPA was inspected as arm64 device code with minimum OS 14.0. The new frame still requires a device check. Character preview cut edges are present in the original source image; see [CHARACTER_RESOURCES](CHARACTER_RESOURCES.md).

See [VALIDATION](VALIDATION.md), [STAGE_SESSION](STAGE_SESSION.md), [STAGE_LONG_PRESENTATION](STAGE_LONG_PRESENTATION.md) and [GAME_PRESENTATION](GAME_PRESENTATION.md) for evidence and boundaries.

The user reported the score/combo build passed their device check on 2026-11-10. This is user-reported acceptance, not instrumented timing or pixel parity. Packaging now produces matching IPA/TIPA files for TrollStore sharing. The supplied future server is recorded in [PROTOCOL](PROTOCOL.md); live integration remains pending.

The sound/rendering increment restores the original local sound selector (16,800 original-instruction comparisons), asks capable displays for up to 120 Hz, and interpolates stable note positions while retaining 60 Hz simulation. Supported stage textures and effects are prepared before play; intermediate input segments no longer construct redundant render snapshots. These changes target source-level first-use and allocation overhead, not a measured guarantee of frame rate. Interpolation adds up to 16.7 ms of visual delay. New device audio, frame-time and alignment checks remain pending. See [STAGE_SOUND](STAGE_SOUND.md) and [RENDER_TIMING](RENDER_TIMING.md).

The user reported the sound/ProMotion build is playable with occasional acceptable stutter on 2026-11-11. This is not a measured 120 fps claim. The menu increment retains that stage timing, releases inactive menu artwork, and renders static menu pages only when changed. Original resources are never converted. The supplied server remains unused; account unlock restrictions are not assumed to be recovered.

## Original-execution correction

The previous Apple menu/game flow remains a regression harness only. The default entry runs the supported offline AVS startup path; Release no longer opens the harness. See [startup entry](ORIGINAL_STARTUP_ENTRY.md). Frozen original art plus newly authored page decisions are excluded from the accepted migration. No replacement bootstrap or successful-service placeholders are introduced. The original startup and TEST behavior must own game creation and mode selection before integration is considered faithful.

New bounded recovery: original TEST record tables/navigation/exit flags, game-entry identity mutations and AVS2 product-mode configuration normalization. These are tested components, not a working AVS boot. See [FIDELITY_AUDIT](FIDELITY_AUDIT.md), [ORIGINAL_BOOT_CHAIN](ORIGINAL_BOOT_CHAIN.md), [ORIGINAL_TEST_MENU](ORIGINAL_TEST_MENU.md) and [AVS_BOOT_CONFIG](AVS_BOOT_CONFIG.md). No live services or NVRAM writers were executed.

The next recovered components are the original 48-field AVS configuration importer, filesystem registration/mount dispatcher and TEST initial wait-state decision. Config import uses decoded properties. Subsequent increments below add bounded XML import and original path lookup; full property allocation/mutation remains outstanding. Six filesystem factories and three mount requests retain their original order, but require actual backend implementations. TEST waits only for original status 1; other statuses, including errors, queue the menu exactly as in the DLL. No readiness is fabricated. See [AVS_CONFIG_IMPORT](AVS_CONFIG_IMPORT.md), [filesystem boot](avs-filesystem-boot.md) and [ORIGINAL_TEST_READINESS](ORIGINAL_TEST_READINESS.md).

## Native service implementation increment

The configuration importer now uses recovered property search. New service components implement AVS path normalization/hashes, descriptor allocation/reuse and all four cleanup groups, actual host file reads/seek/stat/close, and XML type/count metadata conversion. CabinetConfigStore provides raw-byte backups and replacement under prop/dev as a platform boundary, exercised only in generated fixture directories. No original config file was modified.

These services are not yet a complete AVS bootstrap. Missing dependencies include full XML content parsing/serialization and property allocation/mutation, the mount registry and other filesystem implementations, thread/heap/time services and their lifecycle, EA3 initialization, original game owners and full scene dispatch. Actual Windows synchronization primitives are adapted to native synchronization; the original mutex-object resource pool remains separate.

The accepted plan now permits service discovery against the supplied server after protocol recovery. Login/registration/score writes still await a selected test identity. The earlier offline-only records describe previous runs; no live networking has been performed by this increment. See [accepted plan](NATIVE_PORT_PLAN.md).

## Original startup preparation, 2026-11-12

The default entry reads the selected original DLL/configuration, builds the AVS configuration image, allocates launcher heap buffers and the descriptor pool, and reports the incomplete 0x10029410 thread bootstrap. It does not enter EA3, TEST or a game scene. Logging/filtering and other AVS services also remain incomplete. This is an explicitly stopped recovery build, not a playable original runtime. The component harness requires the --component-harness argument in Debug builds.

Bounded services now include XML event-to-property decoding, recursive mutex resource ownership, calling-thread TLS/priority, concrete read-only mount lookup and the original default-fs option parser. Tests cover real native reads and synchronization; none supplies successful missing boot services. Full worker/bootstrap initialization, property serialization, remaining filesystem backends, EA3 and original scene owners remain outstanding. Original resources/configs were not changed and no server was contacted.

## Native worker lifecycle, 2026-11-12

Bootstrap configuration now retains original stack/count adjustments, arena accounting and CPU-affinity selection. Native worker code creates real threads, waits for explicit selected-slot assignment, invokes the original four completion callbacks in order, tracks expiry and joins on shutdown. Native failures do not report successful task completion. Task admission, idle/retired list ownership, recycling, unified TLS exports and condition/event/semaphore/alarm services remain unfinished, so the default startup stop is unchanged. See [worker evidence and limits](AVS_NATIVE_WORKERS.md).

## Task admission, resource pools and alarms, 2026-11-12

The latest service increment adds real finite resource pools and connects them to native task controls and optionally mutex resources. Worker checkout now restores idle selection, retired-slot recycling, affinity release and larger-stack restart. Task creation preserves original validation, descriptor ordering and allocation-failure side effects; deferred descriptor bindings are neutralized only during native owner teardown.

The alarm service restores repeating/set-if-stopped behavior, deferred retirement, callback order, wrapped clock input and a blocking native dispatcher. It does not allocate a replacement for the original reserved alarm task. Full boot ownership, exported TLS/completion-handler integration and remaining condition/event/semaphore operations are still incomplete. The default Apple entry remains stopped before AVS completion and does not enter original TEST or gameplay. No original files or server state were changed.

## Connected thread startup prefix, 2026-11-12

The increments above are historical snapshots. The current default entry connects the original descriptor/thread initialization order, passive synchronization pools, configured mutex delay, shared TLS, live completion registry and private reserved alarm worker. A dedicated native owner keeps main TLS and teardown on one thread. Default initialization now reaches the explicit filesystem bootstrap boundary at 0x10022CD0; failures stop at their actual earlier stage. This is still not a complete AVS/EA3 startup or playable original runtime. Full synchronization exports, logging/property services, filesystem backends and original scene ownership remain outstanding. See [native runtime](AVS_NATIVE_RUNTIME.md). No original file writes or game-server traffic occurred.

## Native AVS service startup, 2026-12-19

The owner now executes through the time service and stops before registration at `10013E00`. All 58 Windows C++ test programs and nine Python tests passed. The extended boot oracle passed 35 instruction comparisons, including the supplied resource counts. The independent pool and mount lookup regressions passed 18,894 commands and 500 cases. See [boot services](AVS_BOOT_SERVICES.md) for inputs, substitutions and limits. No EA3, original game scene, live server or device result is implied.

## Native filesystem and cabinet clock, 2026-12-19

With the selected root, boot now reaches the network boundary `10014140` after six registrations, three default `fs` mounts and an actual read of the supplied clock. The portable check used matching cabinet settings, no write destination and no live network. The previous [Actions run for d2e624f](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50500080902) passed; that archive stops before registration.

All 59 Windows C++ programs and nine Python tests passed. Original instruction checks passed for 35 startup cases, 36 [mounted clock round trips](AVS_NATIVE_FILESYSTEM.md), 281 configuration images, 960 mount dispatches, 500 path mappings and 1,259 option parses. Re-running the two-sided chart harness completed 9,236 sessions with output matching both prior per-side logs line for line. All 4,834 files in the game asset snapshot matched. These are not whole-client traces or physical-device acceptance.

## Local network startup, 2026-12-19

The native owner initialized the address cache and five local protocols using the actual verified configuration image and the original cabinet clock. It stopped at `100142D0` before SNTP. No DNS, remote endpoint, login, game executable or live cabinet write was used. [Actions for 8c6a00c](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50503475751) passed; its package predates network registration.

The [network bootstrap oracle](AVS_NETWORK_BOOT.md) passed 161 cases, including all combinations of the four protocol flags. Native tests also check duplicate owners, partial rollback, slot boundaries, descriptor and condition-state exhaustion. Registration is not verification of any network exchange.

## Offline SNTP, 2026-12-20

The selected configuration now starts a real waiting task and binds clock selectors 1 and 3. The read-only cabinet run considered three candidates (one configured and two fallback names), with no DNS lookup or external adjustment. It reached the optional netsci registration boundary `10014310`. Missing and invalid time backups fall back to local clocks. See [offline SNTP](AVS_SNTP.md).

All 61 Windows C++ test programs and nine Python tests passed. Original-instruction checks passed for 210 SNTP settings cases, 1,028 clock pairs, 281 configuration images, 35 startup cases, 36 mounted clock round trips and 161 network cases. The [previous Apple build](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50506386498) passed but predates SNTP. No full client, device or server result is claimed.

## Offline AVS core finish, 2026-12-20

For the selected cabinet configuration, the native owner now reports the [core finish marker](AVS_BOOT_FINISH.md) and the next unsupported launcher transport stage. This is not EA3 or a playable Release. The previous [SNTP Apple build](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50511734268) passed, before this logger integration.

All 62 Windows C++ test programs and nine Python tests passed. The 36 mounted clock cases now also compare the optional device failure, logger heap delta, group 1 and the core finish store. The 35 prefix, 281 configuration, 161 network, 210 SNTP configuration and 1,028 time-pair checks passed. Each has the platform and fixture limits in its own evidence guide.

## Post-AVS launcher and original game init, 2026-12-20

The [launcher](ORIGINAL_LAUNCHER.md) moved the supplied offline path through the matching game entry checks to EA3 service configuration. The original cabinet files already had the required game markers and APS value. No existing file was changed in the read-only run. Real TLS traffic, EA3 boot and game main remain unverified. The previous [AVS finish build](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50515121439) predates these adapters.

Windows passed 63 C++ programs and nine Python tests. Original comparisons passed for 82 XML documents (64 decoded trees), 803 XML metadata cases, 512 entry-identity cases, 18 complete entry control-flow fixtures, 35 AVS prefix cases, 36 mounted finish cases and 161 protocol registration cases. Both chart logs matched the 9,236 original harness baselines. The 4,834-file asset snapshot matched. Fixture scopes and limitations are documented separately.
