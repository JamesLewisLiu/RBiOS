# Documentation index

## Project and delivery

| Document | Purpose |
| --- | --- |
| [STATUS](STATUS.md) | Implemented code, unfinished behavior and verification limits |
| [BUILD](BUILD.md) | macos-15 Actions, Xcode, unsigned packaging and minimum-OS checks |
| [VALIDATION](VALIDATION.md) | Host checks, original-instruction comparisons and resource audits |
| [RESOURCES](RESOURCES.md) | Original directory layout and runtime format support |
| [MIGRATION](MIGRATION.md) | Windows startup, original addresses and restored interfaces |
| [Machine-readable results](validation/local-results.json) | Saved validation summary |
| [Historical plans](plans/01-native-reimplementation.md) | Preserved decisions; follow numbered revisions |
| [Delivery revision](plans/06-english-local-delivery.md) | English cleanup, local commit and user-managed push |

## Core execution

| Document | Area |
| --- | --- |
| [ROUTE](ROUTE.md) | Route generation and redirection |
| [MOTION](MOTION.md) | Velocity timelines, geometry and integration |
| [NOTE_FRAME](NOTE_FRAME.md) | Note phases and per-tick transitions |
| [TOUCH](TOUCH.md) | Judgment geometry and touch queries |
| [TOUCH_INPUT](TOUCH_INPUT.md) | Original 15-slot association |
| [CPU](CPU.md) | Random distributions and CPU judgment |
| [SCORE](SCORE.md) | Scoring, combo, rates and result calculations |
| [STAGE_SCORE](STAGE_SCORE.md) | Stage score initialization |
| [GAMEPLAY](GAMEPLAY.md) | Judgment and submission call chain |
| [STAGE_SESSION](STAGE_SESSION.md) | Full-chart scheduling, ordering and lifecycle |
| [PROTOCOL](PROTOCOL.md) | Recovered fields, encoding and network boundaries |

## Original graphics

| Document | Area |
| --- | --- |
| [AFP](AFP.md) | Archive names, bitmap UVs, movies, BSI and geometry |
| [AFP_TIMELINE](AFP_TIMELINE.md) | Supported display lists, scripts, labels and clocks |
| [AFP_RELEASE_ORDER](AFP_RELEASE_ORDER.md) | Original cleanup and LIFO reuse |
| [NOTE_GRAPHIC](NOTE_GRAPHIC.md) | Head styles and draw parameters |
| [LONG_NOTE_GRAPHIC](LONG_NOTE_GRAPHIC.md) | Hold and Switch geometry and assets |
| [STAGE_LONG_PRESENTATION](STAGE_LONG_PRESENTATION.md) | Per-tick integration and catalog audits |
| [STAGE_LABEL_GRAPHIC](STAGE_LABEL_GRAPHIC.md) | Original normal-layout score labels and AFP bindings |
| [STAGE_SCORE_GRAPHIC](STAGE_SCORE_GRAPHIC.md) | Original score/combo glyphs and instruction comparison |
| [SCORE_DISPLAY](SCORE_DISPLAY.md) | Original per-tick score counter update |
| [STAGE_GRAPHIC](STAGE_GRAPHIC.md) | Judgment lines, Top chips and backgrounds |
| [STAGE_FRAME](STAGE_FRAME.md) | Original panels, named texture bindings, masks and child clocks |
| [CHARACTER_RESOURCES](CHARACTER_RESOURCES.md) | Complete portrait bitmaps and source artwork boundaries |
| [GAME_PRESENTATION](GAME_PRESENTATION.md) | Core-to-Apple presentation boundary |
| [STAGE_SOUND](STAGE_SOUND.md) | Original local hit sounds and pending audio recovery |
| [STAGE_CONTINUOUS_SOUND](STAGE_CONTINUOUS_SOUND.md) | Original Hold/Switch loop lifecycle |
| [MENU_SELECTION](MENU_SELECTION.md) | Recovered difficulty selection and original instruction comparisons |
| [MENU_PRESENTATION](MENU_PRESENTATION.md) | Original static title/selection/result artwork and remaining page bindings |
| [RENDER_TIMING](RENDER_TIMING.md) | Up to 120 Hz presentation over 60 Hz logic |

Authored documentation, interface strings and comments are English. Original game metadata and assets retain their original encoding and contents.

## Original execution recovery

- [FIDELITY_AUDIT](FIDELITY_AUDIT.md): recovered components versus rejected replacement flow.
- [ORIGINAL_BOOT_CHAIN](ORIGINAL_BOOT_CHAIN.md): loader, AVS, EA3 and original game entry.
- [ORIGINAL_TEST_MENU](ORIGINAL_TEST_MENU.md): original tables and decisions; subscenes remain unported.
- [AVS_BOOT_CONFIG](AVS_BOOT_CONFIG.md): bounded original AVS configuration transformation.

- [AVS_CONFIG_IMPORT](AVS_CONFIG_IMPORT.md): original 48-field configuration map, defaults and supported typed import.
- [Filesystem boot](avs-filesystem-boot.md): original registration/mount ordering and explicit backend boundary.
- [ORIGINAL_TEST_READINESS](ORIGINAL_TEST_READINESS.md): original TEST wait-state decisions and EA3 call boundary.

- [Accepted complete port plan](NATIVE_PORT_PLAN.md): execution order and updated storage/network decisions.
- [AVS descriptors](AVS_DESCRIPTORS.md): original token allocation and cleanup groups.
- [AVS property paths](AVS_PROPERTY_PATH.md): original query grammar and node lookup.
- [AVS file paths](avs-path-resolution.md): original normalization and prefix hashes.
- [Default filesystem reads](avs-default-file.md): actual host reads and remaining mount ownership.
- [Cabinet configuration writes](CABINET_CONFIG_STORE.md): backup and replacement platform boundary.

- [AVS XML metadata](AVS_XML_METADATA.md): original type aliases and count/size conversion.

- [Original startup entry](ORIGINAL_STARTUP_ENTRY.md): default entry, executed prefix and explicit stop.
- [AVS XML properties](AVS_XML_PROPERTY.md): original typed XML event semantics.
- [AVS mutexes](AVS_MUTEXES.md): real native resources and descriptor lifetime.
- [AVS thread context](AVS_THREAD_CONTEXT.md): registered calling-thread TLS and remaining worker initialization.
- [AVS mount registry](avs-mount-registry.md): read-only fs mounting and original option parser.

- [AVS thread bootstrap policy](AVS_THREAD_BOOTSTRAP.md): original stack, count, arena and affinity calculations.
- [AVS native workers](AVS_NATIVE_WORKERS.md): real worker lifecycle and remaining admission/recycling dependencies.

- [AVS resource pools](AVS_RESOURCE_POOL.md): real finite allocations, descriptor ownership and usage queries.
- [AVS tasks](AVS_TASKS.md): original task admission, worker recycling and failure side effects.
- [AVS alarms](AVS_ALARMS.md): original schedules, callback order and reserved worker boundary.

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
