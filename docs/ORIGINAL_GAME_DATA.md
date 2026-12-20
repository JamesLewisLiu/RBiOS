# Game data construction and first initialization pass

`CApp` enters `reflecbeat.dll:100907A0` from `1016A1D8` after [display setup](ORIGINAL_GAME_MAIN.md). Construction publishes all 33 owners before any first-slot virtual call. The dispatch loop at `10090DE3`..`10090DF9` visits the pointer table `[10A71050,10A710D4)` in ascending order. The [cabinet callbacks](ORIGINAL_CABINET.md) now run at `10095240` and `10095B50`. The [remaining callbacks](ORIGINAL_GAME_STORAGE.md) continue from `1008F520` through the auxiliary owners and the `/e_drive` mount. The [offline game network call](ORIGINAL_GAME_NETWORK.md) follows the mount. The [BM2D cold start](ORIGINAL_BM2D.md) now runs; the original game scenes are still pending.

## Native storage

`OriginalGameMain` owns `OriginalGameData` through CApp and supplies its active allocator. `OriginalGameData::Kind` indexes the registry, rather than casting a Windows vtable or pointer onto ARM64. Each allocation owns a bounded payload with the original offsets. Native references identify the field, target block and within-block offset separately. The memory is session-only. Cancelling startup releases it before closing the display and the EA3 owner. Allocation failures abort startup, not a partially initialized loop. This is a safe native failure policy, not a claim of matching a Windows null dereference.

The constructor makes 50 allocations: 33 primary records, 16 iterator owners and one tree sentinel. The two item initializers add 30 arrays. At the cabinet callback, before the auxiliary owners, payload on the supplied module is 7,689,512 bytes, excluding native metadata, temporary tables, other subsystems and GPU resources. This is not a peak memory measurement.

| Slots | Owner data | Construction evidence |
| --- | --- | --- |
| 0-2 | Common, event phase, stage result | `10012250`, `10080CB0`, `1001ABC0`, `1007FFD0`: six 1,780-byte stage records from +4, three nested ghost records per stage, the stage-local lists and one aggregate list. |
| 3-7 | Account, items, announcements, player info and configuration | `100122C0`: player info +308 holds 28 records with a 128-byte stride. No local account is loaded. |
| 8-11 | Music information, music records, cabinet settings and play log | `1008BE30`: 3,780 records of 148 bytes. `10012350`, `10093E10`, `10093870`, `10091E10`: region-dependent cabinet defaults, three schedules and display bounds. The constructor does not read or save cabinet settings. |
| 12-18 | Hit chart, shop score and daily rankings, item shop, class check, player parameters, episodes | `1008F760`, `10081540`, `10081BA0`, `10012240`, `10091530`, `100127B0`, `1000DD40`: empty collections, 15 class records, a 2,084-byte tree head and 256 episode slots. |
| 19-26 | Continue, top ranker, rival score, login bonus, my list, share box, rival ranking and music rank points | `10012460`, `10010630` and inline loops: three 945-entry rival arrays, empty list ownership, unset list IDs and 945 point records. |
| 27-32 | Just collection, character cards, quests, pickup friends, ghost and general events | `100124C0`, `10012510`, `10012660`, `10012560`, `100125A0`: seven collection buffers, 86 card slots, 336 quest entries, two five-entry friend groups, ghost buffers and 10,000 general-event slots. |

## Executed dispatch

| Entry | Effect on first boot |
| --- | --- |
| `100912E0`, `10090EC0` | Set the common defaults and initialize event windows, including open-ended times and the initial enable flags. |
| `1007ECC0` -> `10080220` | Reset and number the six stage records. `10065110` uses AVS clock 1 divided by 1,000, once per stage at construction and again at reset. `100A4C90` publishes the 16 playfield words including the derived span and midpoint. |
| `1008A2D0` | Reset the account fields and query EA3 ordinal 32, selector 4 (`100112F0` -> `10026460` in EA3) for `location/id` with capacity 9. No facility response is available offline. No substitute location or player identity is generated. |
| `10085D10`, `10086490` | Create two arrays per category using the 15 counts at `10293870`. Initialize 3,040 item and 3,040 announcement records with group and index, at strides 24 and 16. |
| `10087360`, `10089250` | Initialize player rows, original default strings, option values and starting selections on freshly cleared item flags. Later user changes and profile imports are not covered. |
| `1008D4C0` | Construct the 945-song information store: 60 slots per difficulty at +4, aliases at +`1BAF84`, 52-byte chart descriptors at +`1BBE48` and 144-byte default rules at +`1EBE18`. |
| `1008BB60` -> `1008CE80` | Index all four difficulties in difficulty-major order. Apply the initial common-flag branch and valid-level tests, then initialize the two trailing arrays. The supplied tables produce 273 slots in state 2. This is not a count of playable or account-unlocked charts. |

The startup bridge passes the already hash-checked DLL bytes by move. `OriginalGameTables::read` resolves file-backed PE ranges at the game call, never loading the module as code. It reads the five original byte strings and the 556-byte song rows from `101B4198`, then the signed-terminator tables at `102AF7B0` (54,662 values), `10363A10` (633 aliases) and `1034FA08` (2,155 descriptors). It rejects a missing terminator or a range outside the raw section or file. No extracted table, player record or asset is packaged or stored.

## Verification and limitations

Run `python -B tools/verify_original_game_data.py --game-root <root> --dependencies <pefile-and-unicorn-directory> --executable <rboriginalgamedata> --report <fresh-json>`. Twelve isolated runs combine four regions, two time series including a 32-bit seconds wrap, and a separate forced-tie case for each region. The original allocation, construction and virtual dispatch instructions run with a zeroed test heap, synthetic AVS clock and copy functions, and a missing facility reply. At the end of construction, before the cabinet callback and after all auxiliary owners, the test checks the class identities, allocation sizes and order, every normalized payload byte, reference targets and offsets, and playfield globals. The reference checks 36 links at construction, 66 after item allocation and 75,718 after the four auxiliary owners. Heap padding on other allocators is not established. The test exchanges snapshots through memory, not repository fixtures.

`OriginalGameDataTests` also covers 89 separate allocation failures, interruption across early and late dispatch, invalid table ranges, missing terminators and synthetic chart rules. `verify_original_launcher.py` separates the headless boot from a second read-only boot with a recording display and original module tables. The Apple test uses a real simulator Metal surface with generated tables; no original game files are sent to CI. Neither test is an end-to-end iPad run with original assets. Live account state, the game loop and normal game exit are still pending.

## Pre-play session reset

[TEST entry](ORIGINAL_TEST_FLOW.md) uses `10090650`, not a second invocation of `100907A0`. The +40 dispatch keeps all 89 existing blocks, skips cabinet and play-log callbacks and leaves the ranking RNG untouched. The comparator now verifies two consecutive resets, the exact owner order and all 47 clock reads on the selected empty-account path. This does not cover clearing populated online collections.
