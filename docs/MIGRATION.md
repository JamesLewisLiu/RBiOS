# Original execution and migration map

The analyzed game is modules/reflecbeat.dll, PE32/x86 at base 0x10000000:

~~~text
MBR:J:A:A:2019121100
SHA-256 ed0ce52a403b57be4c33ee1d87f8dca6c4c4dc71d8d2ad0107216bc8866c0fa8
~~~

The existing modules - Copy/reflecbeat.dll.c is Hex-Rays 8.3 output, not compilable original C++. During recovery the local REA connection lacked a suitable native decompilation provider. Evidence therefore uses existing decompilation, original PE bytes, Capstone and bounded Unicorn execution. No REA evidence IDs, provider configuration changes or full-process traces are fabricated.

## Windows startup

~~~text
spice.exe -modules modules -smartea
~~~

This selects the module directory and Spice Smart EA behavior. The game also depends on AVS/EA3, AFP, Direct3D9, DirectSound/ACM and device APIs; it is not a standalone library with only two independent entry functions.

Exports are dll_entry_init at 0x10168840 and dll_entry_main at 0x10168AA0. Imports include libavs-win32.dll, libavs-win32-ea3.dll, libafp-win32.dll, libafputils-win32.dll, D3D9, DSOUND, MSACM32, ACIO and Windows system libraries.

A supplied historical log dated 2026-09-01 records AVS/EA3 2.15.8.0, prop/avs-config.xml, loading the game at 0x10000000, init and EA3 boot. It is previous Windows evidence, not a game launch during this migration or iPad DLL execution. No original server was contacted and no other Spice source directory was modified.

The selected approach restores native C++ and replaces platform dependencies. x86 pointers and ABI layouts are never used directly as ARM64 objects.

## Address map

| Original address / source | Native implementation | Evidence and scope |
| --- | --- | --- |
| 0x1014B870, decompilation about 276840 | Chart::parse | Original variable records; 2,315 charts parsed |
| 0x1014A230, 49E90/4B270/49BB0/4AD20/49670 | MusicSheet | Preparation, links, counts, destinations, directions and ordering;12 complete-field comparisons plus all charts; default option only |
| 0x10149AA0/497D0/49390 | Chart::additionalTicks | 15 hold/32 Switch counting comparisons; counts are not final score |
| 0x10065D20 | OriginalRandom | Original shared seed/stream; process entropy source separate |
| 0x1016ACA0; tables 102385B0/102385F0 | timingWindows | Original bytes and mode fallback |
| 0x1016AC10 | classifyTiming | 560 boundaries/modes/flags |
| 0x10158640/58700/587C0 | NoteTiming | Hold tick, Switch boundary and expiry;424 cases including 32-bit wrap |
| 0x101B4198,945 records x556 bytes | readCatalog | Original mapping and CP932 bytes; fixed-hash bridge |
| 0x10187C30, about 319712 | xrpcModules | Original services/cardmng/local2/lobby2 registration; not complete business networking |
| 0x100A3E40/3EA0/42D0,1015A240 | Motion | Segment velocity, integration and field geometry;1,090 comparisons |
| 0x10061520/61590/61CB0,10158BA0/59610/59820 | Touch | Original 15-slot queries and judgment geometry;3,690 comparisons |
| 0x1015D800..1015DE30 | CPU | Distributions, shuffle, offsets and gates;3,478 comparisons |
| 0x1016AC80..1016B940 | JudgeDispatch | Original input/CPU/auto/replay numeric branches;10,000 comparisons |
| 0x10159E10/1015F8C0/1015F6E0 | Gameplay | State submission, reason filtering and final bonus;1,500 comparisons |
| 0x10154660..10155260,10164160..101647C0 | Score | Combo, gauge, life, rates and results;2,007 comparisons |
| 0x100A3540/3380/3EF0,1015AAD0/A970/B060 | Route | Configuration, construction and JR redirection;8,600 comparisons using original D3DX scalar code |
| 0x1015A5E0 and related phases,1015AC00 | NoteFrame | 4,500 complete 448-byte states; external hooks remain explicit fixtures |
| 0x10061A60/619D0/61E50/60FD0/61810/61770 | [TouchInput](TOUCH_INPUT.md#near-line-filtering) | Near-line masks, hold matching and recycling across 6,032 frames and 7,232 masks |
| 0x1015EF50/10061C10/10061520/10158BA0/10159D10 | [Supplemental hold coverage](TOUCH_INPUT.md#supplemental-hold-coverage) | Latch phase +184, retain current calibrated points independently of contact slots and compare 3,456 hold and Switch queries |
| 0x101554C0/1007FFD0 | StageScoreInitialization | Original defaults and full 172-byte initializer;600 comparisons |
| 0x10157900,100302D0/30240,1015A100 | StageOrder | 1,000 complete sort identities and 1,000 angle bit patterns |
| 0x1015FC60/60620/E8C0/EE00/577D0 | StageSession | 60Hz order, creation, linked launch, judgment and release;9,236 host songs |
| 0x101497D0/159610/16AF00/159E10/156870/1568E0 | [Manual Switch sequences](STAGE_SESSION.md#manual-switch-sequences) | Full-chart input on both sides, segment durations, repeated body and tail seeks, end fade and slot release |
| 0x101576F0/10157BB0/1015D0F0 | [Simultaneous markers and links](GAME_PRESENTATION.md#simultaneous-markers-and-note-links) | Five bounded groups, normal and classic styles, original texture order and blend |
| 0x1014C440/10129060 | [Mounted WHITE HARD stage](ORIGINAL_TEST_FLOW.md#mounted-white-hard-stage) | Stage title clipping and scroll, guest difficulty transitions and Switch play through results |
| 0x10155F10/55A00,10156690/56D40/57250,1015C2D0/C400 | Note/Long graphics | Original assets and geometry;420 long-draw comparisons plus full lifecycle audit |
| 0x1036BFD8,10066C30,10007050/7120/71F0 | OriginalAfpMoviePool | 37 original descriptors, hidden clocks and reuse;862 descriptor/pool and 6 clock checks |
| 0x101591D0/1015BDE0/10156690/10155890 | AFP cleanup | Original component/array release order;68 checks and 56 releases |
| 0x1009CEE0/C430/F1B0 and related functions | Protocol | Original read fields, card mapping and callback states; EA3 envelope/business parsing unfinished |

Each component guide supplies additional fields, source positions, fixture boundaries and reproduction commands. ChartObject models wire fields, not an x86 overlay. Timing arithmetic explicitly preserves original 32-bit wrap where required.

See [local Just Reflec](STAGE_SESSION.md#local-just-reflec) for the touch and
scoring path at 1015A9F0, 10178850, 100A2CC0, 100A3340 and 10164DC0.

See [Just Reflec presentation](GAME_PRESENTATION.md#just-reflec-presentation)
for 10153BA0, 1015CB90, 1015CCD0, 1015CC90 and the 10164FC0 display pass.
The gauge seek in 10073E30 is bounded by libafp-win32.dll at 100B22B0.
1015CAB0, 1015C920, 10065880 and 1015C790 drive the
[particle lifecycle](GAME_PRESENTATION.md#particle-emission-and-release).

[Rival sound](STAGE_SOUND.md) covers 1014B270, 10149570 and 10149230,
then 1015E7C0 and the four shared lanes at 10163CE0.

[Judgment feedback](GAME_PRESENTATION.md#judgment-text-and-hit-effects)
covers 1015ED80, 1015ECD0, 101539E0, 10153A50, 10150670 and 10153630.
The effects run in the original stage panel queue.

[Wall actors](GAME_PRESENTATION.md#wall-actors-and-display-options)
cover 100A3C90, 10159CA0, 10153980, 101480E0 and 101480A0.
Linked routing follows 10158A20 and 1015A7C0.

[Hold exit particles](GAME_PRESENTATION.md#hold-exit-particles)
cover 10159B30, 101589B0, 10157A60, 1015BB70, 1015BA70 and 1015B9D0.

[Full Combo and Excellent](GAME_PRESENTATION.md#full-combo-and-excellent)
cover 1015F6E0, 101647C0, 1014EA80 and 1014F140. Stage completion
uses the 1015E750 launch count and 1015EA10 gates.

[Life warning](GAME_PRESENTATION.md#life-warning) covers frame callbacks
1014C2A0, 1014C120 and 1014CCE0 and gauge reads at 10154B90 and 10154A60.
10153D20 also determines the order of award voice selection and trail emission.

[Stage clock correction](STAGE_CLOCK.md) covers 10051960, 10148C10,
10160510, 1015EFD0, 1015F040, 1015FC60 and the 10169898 sample.

[Early retirement](GAME_PRESENTATION.md#early-stage-retirement) covers
1015FB80, 101536F0, 101532D0, 101504D0 and 10150490.

## Format and platform evidence

KBinXML/IFS/AVSLZ reading is checked against kbinxml/ifstools. Original PCM/MS ADPCM is compared with FFmpeg, trimming only padding outside fact frame count. Archive-wide audits and isolated function comparisons are different forms of evidence.

ViewportTransform, UIKit, Metal, SpriteKit, AVAudioEngine and NetworkTransport are native platform adaptations without invented original function addresses. Known method names include services.rb4get and player.rb6_player_read/write/read_score/start/end; names alone do not recover request schemas.

## Critical unfinished behavior

- Remaining collection effects, complete menu audio and AFP side effects.
- Complete original title, selection and result scene controllers, font layout, dynamic bindings, full VM, masks and nonrectangular geometry; static menu artwork and difficulty switching are now migrated.
- Original full pool exhaustion behavior and independent same-tick cross-note cleanup ordering.
- EA3 envelope/negotiation, discovery/card handling, account lifecycle, complete read/write and score submission.
- Apple compilation, ARM64 floating-point behavior, real touch/audio synchronization, pixels and performance.

Score/profile/history persistence is intentionally excluded; cabinet configuration backup/write permission is a separate platform boundary. UIKit entry or mocked responses are never used to claim completion of missing original behavior.

The 2026-11-11 menu increment maps `0x1011A170`/`0x1011A380`/`0x100ADBD0` to [MenuSelection](MENU_SELECTION.md), `0x100C5EF0` and original AFP placements to [MenuPresentation](MENU_PRESENTATION.md), and the remaining held-note collection/lifecycle portions of `0x10160620`/`0x10163CE0` to [StageContinuousSound](STAGE_CONTINUOUS_SOUND.md). All fresh decompilation used the Official IDA MCP Server. Offline chart availability is an adapter policy, not recovered server entitlement behavior.

## AVS configuration, filesystem dispatch and TEST readiness

| Original module and address | Native component | Recovery boundary |
| --- | --- | --- |
| AVS 0x10076C20 table; 0x10013A70 / 0x10006C8C / 0x10006E20 / 0x10007160 | AvsConfigImport | 48 records, defaults and supported typed property import; text XML parsing remains outside this component |
| AVS 0x10013E00 / 0x10013FA0 / 0x10014010 | AvsMount | Registration/mount dispatch and failure branches; actual filesystem services require an explicit backend |
| Game 0x100D5710 / 0x100A1610 | OriginalTestReadiness | EA3 call order, status classification and queue decision; EA3 operations and scene ownership remain unported |

The data-contract test passes a decoded property tree through import, product-mode correction and filesystem request capture. This connects component representations only; it does not execute the omitted AVS boot stages. Original addresses identify x86 evidence, never ARM64 pointers. See the linked component guides in the [documentation index](README.md).

## Native startup dependencies, 2026-11-12

| Original module and address | Native component | Recovery boundary |
| --- | --- | --- |
| AVS 0x1000B180 / 0x10035FD0 / 0x10035F90 | AvsXmlProperty | Original configuration types, arrays and encoded values; platform XML tokenization, unsupported types rejected |
| AVS 0x10022AB0 / 0x10022B30 / 0x10039930 | AvsMutexes | Real recursive synchronization, resource pool and type-3 descriptor ownership; original scheduling fairness not established |
| AVS 0x1001AA40 / 0x100414C0 / 0x10039650 | AvsThreadContext | Native calling-thread TLS and type-2 task ownership; full worker bootstrap remains separate |
| AVS 0x1002CD00 / 0x1002C820 / 0x1002C920 | AvsMountRegistry | Concrete read-only fs mounts and file lifetime; other backends and full addfs callbacks remain unfinished |
| AVS 0x10029080 / 0x10043160 | AvsDefaultMountOptions | Original option grammar, callbacks and ignored unknown keys |

RBOriginalStartup owns AvsNativeRuntime, which constructs the recovered descriptor/thread services on a dedicated native thread. The earlier filesystem boundary at 0x10022CD0 has been passed on the selected offline configuration. See the startup entry for the current boundary. The previous component harness remains explicit Debug tooling. See [startup entry](ORIGINAL_STARTUP_ENTRY.md) and the component evidence guides.

The next thread increment maps AVS 0x10039530/0x1001ABC0 and 0x1005C1D0/0x1005C1A0 to [bootstrap policy](AVS_THREAD_BOOTSTRAP.md), and 0x10041E40/0x10041660/0x10041130/0x10041750 to [native worker lifecycle](AVS_NATIVE_WORKERS.md). Task admission, recycling and the remaining aggregate services remain unported; creating initial workers is not equivalent to completing AVS boot.

## Resource, task and alarm services

| Original AVS addresses | Native component | Recovery boundary |
| --- | --- | --- |
| 0x1000F900 / 0x1000F830 / 0x1000F6F0 / 0x1000F340 | AvsResourcePool | Real aligned finite slots, type-1 descriptors, ordering, counters and cursor queries; native-width metadata |
| 0x1001A7D0 / 0x10041B00 / 0x10041D80 / 0x10041A90 / 0x10041AC0 | AvsTasks / AvsNativeWorkerPool | Actual task admission, idle reuse, retirement and recycling; source allocation-failure side effects retained |
| 0x100405E0 / 0x10040490 / 0x10040A60 / 0x100409C0 / 0x10040960 / 0x10040870 | AvsAlarms | Real finite records, wrapped clock, schedule/callback order and blocking dispatcher; reserved task and boot ownership remain external |

The enclosing original boot still requires correct task-pool-before-worker construction, reserved alarm task binding, unified exported task/TLS access, completion-handler registration and remaining service lifetimes. These components do not silently complete the aggregate or enter a game scene.

- [AVS boot services](AVS_BOOT_SERVICES.md): filesystem pools, private network records, both heaps, reserved streams, environment and clock.
- [Native AVS filesystem](AVS_NATIVE_FILESYSTEM.md): factory registration, scoped default mounts, clock load and missing-file creation.
- [Local AVS network startup](AVS_NETWORK_BOOT.md): condition-state ownership, address cache, protocol slots and SNTP boundary.
- [Offline AVS SNTP](AVS_SNTP.md): typed configuration, datagram and worker ownership, backup restoration and clocks.
- [AVS boot finish](AVS_BOOT_FINISH.md): optional cabinet interface, default logger, group switch and launcher boundary.
- [Post-AVS launcher](ORIGINAL_LAUNCHER.md): TLS provider, cabinet defaults, EA3/app properties and MBR game entry.
- [EA3 startup](EA3_BOOTSTRAP.md): AVS finalizers, configuration, debug filters, environment and service arguments through XRPC call entry.
- [EA3 local XRPC](EA3_XRPC.md): local registry, startup method definitions, per-method filters and service-list arguments.
- [EA3 service list](EA3_SERVICE_LIST.md): AVS events, string arenas, offline refresh task, notifications, message buffers and dispatch routing.
- [EA3 session setup](EA3_SESSION.md): keepalive backup, idle session task, service metadata, facility and client inputs.
- [EA3 primary client](EA3_PRIMARY.md): working buffers, idle XRPC task, six state-machine tables, packed dispatch and optional service registration.
- [EA3 POS configuration](EA3_POS.md): packed subtree sizing, mounted option references, event names and slot validation.
- [EA3 bookkeeping](EA3_BOOKKEEPING.md): packed cabinet records, time buckets, command and worker lifecycles, read-only policy and isolated write checks.
- [EA3 shared cache](EA3_SHARE.md): mounted configuration and overlay, cache file checks, two finite arrays, alarm and idle command worker.
- [EA3 cache peers](EA3_CACHE_PEERS.md): loopback listener, retry and accept behavior, filter records, node pool and unavailable-interface cleanup.
- [EA3 package services](EA3_PACKAGES.md): balancers, registry, two workers, list cursors, page swap and share finalization.
- [EA3 eacoin](EA3_EACOIN.md): cabinet options, virtual slot records, event rules, tracker flag and idle task.
- [EA3 diagnostics and status](EA3_DIAGNOSTICS.md): local handle ownership, unavailable-service wait, machine notices, boot error groups and retry lifecycle.
- [EA3 secondary clients](EA3_SECONDARY.md): primary reference, client capacity, POS records and shared package pages.
- [Primary EA3 event processing](EA3_EVENT_LOOP.md): offline XRPC failure, ordered dispatch, notifiers, fixed finalizer and return to the launcher.
- [Game main and display initialization](ORIGINAL_GAME_MAIN.md): CApp, region, random seeds, startup wait, presentation, target ownership and the first game-data call.
- [Game data](ORIGINAL_GAME_DATA.md): native ownership of 33 records, ten first-pass callbacks, module tables and the cabinet settings boundary.
- [Cabinet initialization](ORIGINAL_CABINET.md): nine NVRAM reads, bookkeeping commands, eacoin XML and reload, and memory-only play log.
- [Rankings and game storage](ORIGINAL_GAME_STORAGE.md): remaining virtual callbacks, RNG ordering, four auxiliary owners, ramfs registration and the game drive.
- [Game network initialization](ORIGINAL_GAME_NETWORK.md): local socket and receive-list lifetime, AVS interface selectors, dispatch keys and the caller condition before BM2D.
- [BM2D cold start](ORIGINAL_BM2D.md): animation heaps and stream slots, first package, seven Metal effects and the original pool resets.
- [Resident graphics](ORIGINAL_RESIDENT.md): imagefs, two AVS task scans, six AFPU packages, Metal sheets, geometry and 15 AFP streams.
- [System sound](ORIGINAL_SYSTEM_SOUND.md): 234 SD9 slots, the AVS music task, 2DX playback, AVAudioEngine and full-bank sample checks.
- [Word filter](ORIGINAL_WORD_FILTER.md): the seven original vectors, CRC, CP932 normalization and name predicates.
- [Font initialization](ORIGINAL_FONTS.md): private font collections, localized face selection, glyph cache, GDI comparison, CoreText and Metal atlas.
- [Process startup](ORIGINAL_PROCESSES.md): error labels, 74 registrations, process slots and mail, CBootScene construction and CApp loop entry.
- [First CBootScene frames](ORIGINAL_BOOT_FRAMES.md): offline heartbeat, AVS package watcher, hidden layers, label batches, sound control and Metal presentation up to the device task.
- [Device boot and original USB error](ORIGINAL_DEVICE_BOOT.md): optional factory media, AVS task, P4IO unavailability, error callback, resident sprite and continued Metal rendering.
- [Cabinet input](ORIGINAL_CABINET_INPUT.md): display-scoped control port, original switch and touch timing, TEST priority, right-edge UIKit panel, error gating, session-only card requests and teardown.
- [Main TEST owner](ORIGINAL_TEST_MAIN.md): process 38, verified regional tables and labels, service bindings, EA3 abort/reset, child requests, multiple temporary sprites and the original book setting.
- [Process mail and TEST parent](ORIGINAL_TEST_FLOW.md): `1006A340` mailbox delivery, admission and retirement, the three slot passes, `100EBD60` pre-play reset, process 3 and its process 38 round trip. No boot override or completed operator subpage.
- [TEST display checks](ORIGINAL_TEST_DISPLAY.md): processes 44 and 45, resident screen sprite, level-17 rectangles and lines, bounded panel press capture, SERVICE priority, original menu resume and Metal readback fixture.
- [TEST I/O](ORIGINAL_TEST_IO.md): process 39, nested input and output checks (40 and 43), watch lifecycle, repeat and chord routing, absent-driver handling and menu resume. Physical outputs remain unavailable.
- [TEST lamp commands](ORIGINAL_TEST_LAMP.md): process 41, previous-frame key handling, all 18 modes, RGB indicator draws, two full timer cycles and normal all-off requests. The physical port remains unavailable.
- [Scene 27 playback and exit](ORIGINAL_TEST_FLOW.md#scene-27-playback-and-exit) covers the live prepared session, mounted AFP and audio, automatic-to-manual handover, and offline return dispatch.
- [Mode overlay and entry](ORIGINAL_TEST_FLOW.md#mode-overlay-and-entry-after-the-tutorial) covers the initial hidden overlay, guest character reconciliation and timed entry callbacks.
- [Mode unlocks and offline choice](ORIGINAL_TEST_FLOW.md#mode-unlock-collection-and-offline-selection) covers request filtering, item and chart mutations, the guest selection callbacks and return arguments for scenes 7 through 10.
- [Mode reward playback](ORIGINAL_TEST_FLOW.md#mode-reward-playback) covers scene 23's nonempty list, AFP bindings, equip input, cover reveal, expiry and return to the selection callbacks.
- [Mode information pages](ORIGINAL_TEST_FLOW.md#mode-information-pages) covers scene 23's information thumbnails, guest seen bits, AFP page change, close and timeout.
- [Battle flow and music selection loading](ORIGINAL_TEST_FLOW.md#battle-flow-and-music-selection-loading) covers flows 7 and 8, the first scene 25 request, component construction, resource loading, chart eligibility and initial movie bindings.
- [Music panel pool and initial folder](ORIGINAL_TEST_FLOW.md#music-panel-pool-and-initial-folder) covers the 60 shared views, score and availability masks, 43 categories, initial sort, grid and selection index.
- [Music information, detail score and friends](ORIGINAL_TEST_FLOW.md#music-information-detail-score-and-friends) covers the BPM and difficulty layers, seven initial hit regions, score components, friend list and recommendation inputs.
- [Selection window setup](ORIGINAL_TEST_FLOW.md#recommendation-sorting-and-shop-window-setup) covers the two recommendation lists, sort and genre bindings, shop difficulty layout, rival wait movies and scrollbar.
- [Music memory windows and initial song choice](ORIGINAL_TEST_FLOW.md#music-memory-windows-and-initial-song-choice) covers both memory branches, the option controls, offline selection session and chart fallback.
- [Saved folder and selection entry](ORIGINAL_TEST_FLOW.md#saved-folder-and-selection-entry) covers the eight sort callbacks, folder restoration, selected jacket, tempo and difficulty bindings, input gate and first entry dispatch through the scrollbar update.
- [Music session polling and initial match list](ORIGINAL_TEST_FLOW.md#music-session-polling-and-initial-match-list) covers service refusal, retry timing, cancellation, missing local peers and the initial matching-window publication.
- [Music entry update and draw](ORIGINAL_TEST_FLOW.md#music-entry-update-and-draw) covers the 41 entry ticks, component callbacks, original AFP card transition, five-column view allocation, inertial scrolling, mounted graphics and branch to the guide or picker.
- [Selection captions and layer priorities](ORIGINAL_TEST_FLOW.md#selection-captions-and-layer-priorities) covers AFP text widths, scaled and scrolling labels, glyph clipping, difficulty effects, card shadows and the scrollbar marker.
- [Genre guide and music picker input](ORIGINAL_TEST_FLOW.md#genre-guide-and-music-picker-input) covers first-visit routing, the six original genre controls, touch release, scrolling, selecting a chart and the handoff to the matching callbacks.
- [Selection preview and replacement](ORIGINAL_TEST_FLOW.md#selection-preview-and-replacement) covers stream zero, delayed changes, cancellation during decode, the preview clock and mounted playback.
- [Offline confirmation and stage handoff](ORIGINAL_TEST_FLOW.md#offline-confirmation-and-stage-handoff) covers normal and local selection exit, the 1,780-byte stage record, CPU selection and allocation of the VS scene with its original movie table.
- [Guest VS screen and stage admission](ORIGINAL_TEST_FLOW.md#guest-vs-screen-and-stage-admission) covers the original VS compositions, dual callbacks, touch options, chart note buffers and admission of the game stage (37).
- [Offline guest stage playback](ORIGINAL_TEST_FLOW.md#offline-guest-stage-playback) covers scene 37 chart and bank loading, player setup, field geometry, live contact judging, rendering and the distinction between completion and retirement.
- [Guest stage result records](ORIGINAL_TEST_FLOW.md#guest-stage-result-records) covers both 84-byte player results, the stage recording, guest collection merge and session-only ghost slots.
- [Guest session record update](ORIGINAL_TEST_FLOW.md#guest-session-record-update) covers improvement checks, the current collection percentage, previous ranks and ordered shop entries for the offline stage.
- [Guest stage counters](ORIGINAL_TEST_FLOW.md#guest-stage-counters) covers offline stage progression through the key-zero guest parameter page.
- [Stage awards and result handoff](ORIGINAL_TEST_FLOW.md#stage-awards-and-result-handoff) covers the six ordered award selectors, original dummy bank, stage retirement and the request for scene 26.
- [Result scene admission](ORIGINAL_TEST_FLOW.md#result-scene-admission) covers the original CStageResultScene constructor, worker request order and cleanup before panel initialization.
- [Result skill and score totals](ORIGINAL_TEST_FLOW.md#result-skill-and-score-totals) covers chart ratings and the two lists built during result initialization.
- [Result character progression](ORIGINAL_TEST_FLOW.md#result-character-progression) covers experience, level advancement and the session card owner.
- [iPad cabinet admission](ORIGINAL_DEVICE_BOOT.md#ipad-input-and-security-check) covers the native input lifecycle, settling phase and original security-service absence.
- [Guest result movie setup](ORIGINAL_TEST_FLOW.md#guest-result-movie-setup) covers the 25 descriptors, eight AFP attachments, 19 image components and the selected jacket and difficulty bindings.
- [Result captions and controls](ORIGINAL_TEST_FLOW.md#result-captions-and-controls) covers character level art, title and artist bindings, three control regions and both sets of tempo digits.
- [Guest score panels](ORIGINAL_TEST_FLOW.md#guest-score-panels) covers both panel owners, side selection, card and rank movies and 23 counter targets per side.
- [Result player labels and area controls](ORIGINAL_TEST_FLOW.md#result-player-labels-and-area-controls) covers the player text bindings, companion texture atlas and ghost number before the award window.
- [Guest result award windows](ORIGINAL_TEST_FLOW.md#guest-result-award-windows) covers both release windows, grade items, the screen plate and entry callback state zero.
- [Result entry and outcome playback](ORIGINAL_TEST_FLOW.md#result-entry-and-outcome-playback) covers the guest result transition, score digits, original clear and failure movies and touch skip.
- [Guest result continuation](ORIGINAL_TEST_FLOW.md#guest-result-continuation) covers rank and award playback, NEXT, expiry and the battle parent's next selection request.
- [Continuous guest play and card-out admission](ORIGINAL_TEST_FLOW.md#continuous-guest-play-and-card-out-admission) covers two actual returns to selection, repeat-chart collection ownership and guest scene 31 initialization, auxiliary reset and guest display timing.
- [Guest game over and switch playback](ORIGINAL_TEST_FLOW.md#guest-game-over-and-switch-playback) covers session reset, duration, the game-over movie, shared RNG, switch cover and the local coin-end event.
- [Return to the attract parent](ORIGINAL_TEST_FLOW.md#return-to-the-attract-parent) covers the mounted process 2 mailbox, touch owner, scene 31 return and switch texture lifetime.
- [Live frame mixer](ORIGINAL_SYSTEM_SOUND.md#live-frame-mixer) covers the post-presentation update, stream overlap and per-variation effect fades.
- [Attract service selection](ORIGINAL_TEST_FLOW.md#attract-service-selection) covers EA3 ordinal 15, scene 4 session resets, local credit checks and cabinet volume.
- [Network notice scene 20](ORIGINAL_TEST_FLOW.md#network-notice-scene-20) covers service polling, regional error panels and the translated TEST press through the application mailbox.
- [Application clock and coin gate](ORIGINAL_TEST_FLOW.md#application-clock-and-coin-gate) covers process 2 setup, child entry, TEST device changes and local credit handling. See [application sound configuration](ORIGINAL_SYSTEM_SOUND.md#application-sound-configuration).
- [Credit display](ORIGINAL_TEST_FLOW.md#credit-display) covers process 70, the two local POS display reads and cabinet text ordering.
- [Process 71 playback](ORIGINAL_TEST_FLOW.md#process-71-playback) covers the mounted menu, real background, round selection, animated clock and layer lifetime.
- [Photo window process 73](ORIGINAL_TEST_FLOW.md#photo-window-process-73) covers the result eligibility checks, embedded callback, cooldown, message changes and timeout.
- [Photo service process 74](ORIGINAL_PHOTO_SERVICE.md) covers the mounted configuration, standard heap, standalone XRPC owner, service wait and ordered exit.
- [Attract recovery](ORIGINAL_TEST_FLOW.md#attract-recovery) covers scene 13, logo and license playback, solid fades, title indicators, price calculation and START dispatch to 32.
- [Mounted card wait](ORIGINAL_TEST_FLOW.md#mounted-card-wait) covers live price refresh, regional text placement, idle cancellation and title re-entry.
- [Offline guest entry](ORIGINAL_TEST_FLOW.md#offline-guest-entry) covers 100B1610, the publication guard, both choice panels, the credit check, caution and re-entry to mode selection. [Player start](PROTOCOL.md#guest-player-start) records the five fields and callback layout.
- [Mounted summary layers](ORIGINAL_TEST_FLOW.md#mounted-summary-layers) covers 101309E0, 10132850, 100741F0 and 10129660, including character and equipment placement, the stopped grade movie, class visibility, progress clipping and texture release.
- [Mounted coin and service input](ORIGINAL_TEST_FLOW.md#mounted-coin-and-service-input) covers cabinet edges, 1005D160, 101695D0, native touch conversion, the two-credit title gate, a single 10145360 start debit and timeout with preserved credit.
- [Continuous guest play](ORIGINAL_TEST_FLOW.md#continuous-guest-play-and-card-out-admission) covers the mounted process table, application-owned scene returns, native input, the shared frame composer and the guest clock through the second title. [Touch calibration](ORIGINAL_CABINET_INPUT.md#native-ipad-input) covers 10062670, 10061BB0 and stage field ownership.
