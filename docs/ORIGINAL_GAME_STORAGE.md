# Late game data, rankings and game storage

The cold start now completes all 33 first-slot calls in the [game-data registry](ORIGINAL_GAME_DATA.md) and the four following constructors. The AVS owner reaches `reflecbeat.dll:1007DC80` with a four-byte network owner allocated. The [network initializer](ORIGINAL_GAME_NETWORK.md) runs with the offline platform. Neither the startup game data nor the offline EA3 failure is a live facility, ranking response or logged-in player.

## Hit chart

`1008F520` resets the hit-chart owner (`1008EB60`) before calling `1008F170`. It uses the game stream seeded during [game main](ORIGINAL_GAME_MAIN.md), not the CRT stream, a new seed, a chart's local RNG or a platform shuffle. The catalog supplies group bits at byte 12 and a signed tie-break key at +448 in each 556-byte row. The app reads these from the checked module, not a baked list.

For each of three periods the owner fills 945 16-byte records at the logical scratch location `1249B708`. Each pair of draws uses the low 31 bits, modulo 500,000, plus one. `1008ECF0` first sorts by previous value descending, then the catalog key ascending. Each of seven group bits advances its own previous position. `1008EC60` sorts by current value descending, previous position ascending and key ascending. `100302D0` uses a moving pivot and a short sort for at most eight records. The comparison never returns equality on a full tie. `OriginalHitChart.cpp` retains the observed swap and partition ordering without passing a non-strict predicate to a standard-library sort.

The output is group-major, three 732-byte periods per group. Each has a 12-byte header and 60 triples of song index, new position and previous position. Unfilled triples contain -1. The selected module produces 768 populated rows overall. The table of final scratch records and the advanced random stream remain with the game owner. No server score is synthesized or recorded.

## Remaining dispatch and ownership

| Slots / call | Native effect |
| --- | --- |
| 13-14: `10080F50`, `100817F0` | `10080E80` resets 3,780 score groups of 1,044 bytes. `10081730` resets two daily groups of 884 bytes. Each holds twenty records and twenty order bindings. The 75,640 targets are checked by allocation and offset, not truncated host pointers. |
| 15-16: `1008EA40`, `100917C0` | Bind the shop source at `102349C4` and its referenced label as owned fields. The class reset at `100916E0` preserves 15 numbered entries, their empty state and the original 15 enable words. No shop action or eligibility is granted. |
| 17-21: `10084B30`, `10088D60`, `100911D0`, `1007EA10`, `10082130` | Preserve the empty parameter sentinel, reset episodes and continuation, and initialize the top and rival arrays with the original absent-value sentinels. |
| 22-26: `1008E2A0`, `10085470`, `10081D80`, `10082490`, `10085570` | Initialize 32 bonus windows, clear the list and initially empty share/rival collections, and reset the 945 point entries. |
| 27-32: `1008E950`, `10089D80`, `10084090`, `100845C0`, `10087E80`, `100888E0` | Reset collection storage, character cards, quests, both friend groups, ghost buffers and 10,000 general events. These callbacks only prepare volatile storage. |
| `1016A1DD`..`1016A1EC` | `1008BA70`, `1008AF80`, `1008A880`, `1008B3C0` create three 24-byte list owners and one 32-byte tree in that order. Four iterator owners and a 44-byte tree head follow the original allocation order. This is the cold path with no preexisting auxiliary flags. |

There are 89 allocations and 7,689,676 payload bytes at the end of this phase with the supplied tables. The native metadata and GPU memory are separate. The four auxiliary owners are not additional virtual callbacks. The reset implementation covers initial construction, not arbitrary reuse after a live account session.

## File cache and drive

The caller emits `[00]Boot/GameData` only after the final auxiliary constructor. AVS getter `10027FF0` returns the `ramfs` definition at `10077B8C`. The original `10029080` validates the definition and its 27 operations. The native registration uses the same finite filesystem pool and type-9 descriptors as AVS boot (work sizes 0/40/12). The caller ignores its return, including a registration failure. This registers the filesystem; unimplemented RAM-file operations do not fall through to a host directory.

After `[01]Boot/FileCache`, `1016A247` obtains the ordinary `fs` name from AVS `10029510`. `1016A25C` calls AVS `1001B2D0` with `/e_drive`, `e:/`, `fs`, no options. The scoped device resolves to `dev/vfs/drive_e`. A nonpositive result sets application error 3 and returns 1103 without allocating the network owner. The positive branch emits `[02]Boot/mount` before allocation. The AVS owner retains the mount until cleanup. Windows memory-log writes at `10065320` are declined; milestones are in the diagnostic trace only.

## Evidence

`verify_original_game_data.py` runs the original sorting routine and comparators and compares three normalized memory snapshots per run, every binding, all final ranking entries, the source shop binding and the four final RNG words. It uses missing cabinet files and isolates the schedule, pricing and bookkeeping operations covered by the [separate cabinet checks](ORIGINAL_CABINET.md). Four of twelve runs force a zero RNG state in the test only to exercise comparator ties. `verify_original_game_main.py` adds twenty instruction-path comparisons using the two original AVS factory getters and the original registration validation with isolated registration, disk results and logging. Native tests also cover interruption, missing and duplicate registrations, a real scoped drive mount, and shutdown. No physical device, successful service discovery, BM2D, TEST, or game scene is verified by these checks.
