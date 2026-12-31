# Cabinet settings, option reload and volatile play log

After the [first ten game-data callbacks](ORIGINAL_GAME_DATA.md), `OriginalCabinet` executes slots 10 and 11 on the AVS owner. The [next dispatch](ORIGINAL_GAME_STORAGE.md) is `CHitChartGameData` at `reflecbeat.dll:1008F520`. These are startup callbacks, not the interactive TEST settings pages.

**Use a separate cabinet copy when testing Release.** During the original settings callback the game can replace `dev/nvram/eacoin.xml`, even if it already passed the entry marker check. The first prior version is retained outside the resource tree via `CabinetConfigStore`. There is no play-log, score, account, payment, or history writer. The read-only Windows comparison supplies no backup root and reports the declined option write. Neither path contacts a service.

## Read and dispatch order

`10095240` uses the reset and validation methods at `10093EE0` and `10093ED0` before reading settings. `100645D0` requests a 10,240-byte property workspace per file and looks up the binary child `/cabinet/<key>` in `/dev/nvram/rb_<key>.xml`. AVS `1000C8D0` -> `10034000` -> `100340CC` compares base types and rejects values above capacity. A shorter value, including zero bytes, succeeds without padding the tail. Native code bounds the parsed tree and keeps the original field offsets in the 340-byte record.

| Bit | Key | Offset | Bytes | Behavior |
| --- | --- | ---: | ---: | --- |
| 0 | game | 20 | 32 | [GAME OPTIONS](ORIGINAL_TEST_GAME.md) persists this range. Reset from `10093E10`; `10093DB0` clamps two selectors to 0-2, applies the region table `10065140` and mirrors the stage field. |
| 1 | clock | 52 | 8 | EA3 `100198F0` receives commands 0 and 1 on the live bookkeeping owner. The initial clock offset is 32,400 seconds for J, zero otherwise. |
| 2 | coin | 60 | 16 | Starting credit and ratio fields for `100930E0`. |
| 3 | vcoin | 76 | 116 | Three 28-byte profiles and eight day selectors. `10093870` supplies defaults. |
| 4 | tax | 192 | 8 | `10092310` selects direct or two-step integer conversion. Unsupported modes fail visibly. |
| 5 | sound | 200 | 12 | [Attract, main and woofer settings](ORIGINAL_TEST_SOUND.md), saved by scene 63. |
| 6 | net | 248 | 32 | Local cabinet fields only. They do not grant network access. |
| 7 | eco | 280 | 60 | `10091E10` initial intervals. Fixed display bounds at 212-240 are not loaded from this file. |
| 8 | book | 244 | 4 | On failure, call bookkeeping commands 2 with `(0,1)` and 4. Live accounting writes remain declined. |

The loaded and invalid masks are separate. The selected snapshot loads game, coin, net and book (mask 325) without an invalid record. AVS clock 1 is sampled twice. `100932B0` computes the business day with a 05:00 cutoff, using AVS `100199E0` and the current GMT offset, not the host calendar. EA3 selector 10 can provide a 128-byte holiday table; the offline path has no such reply. `100947A0` checks inclusive intervals and caps the early part of an overnight interval at 05:00. Out-of-range profile selectors and oversized calendars stop instead of dereferencing invalid records.

## Options and log lifetime

`10094960` computes start and normal prices with different base amounts and selector tables. The active window subtracts the discount subject to the half-price and minimum limits. The native writer is deliberately limited to the four numeric leaves emitted by this flags-23, 1,024-byte property: enable, game/start, game/nstart and slot1/player under `/opt/eacoin`. The schema and exact XML bytes are checked against AVS `1000B6B0`, not copied from a sample file. Missing document or leaf admission skips the write. A replacement failure is reported. `10094E82` still asks EA3 to reload.

EA3 `100083B0` -> `10006D30` retires the previous options under the service mutex, reopens the actual mounted file with the retained option workspace and rebuilds the rules. Duplicate event names reuse their registration. The disabled return is -15. A dispatched reload can return zero with no loaded file; the runtime separately reports whether options exist. It never substitutes the proposed XML for a failed write or starts a payment operation.

`10095B50` -> `10095C70` -> `10095800` initializes a 2,812-byte session buffer. The two indices are at 2,804 and 2,808. The original maps at `10372CB8` and `10364488` import up to 50 32-byte player records and 100 12-byte music records. The extra iteration aliases index zero. A missing or malformed log resets the arrays and records the declined `100959B0` write; the original caller does not branch on that return. No player fields go into the diagnostic report or repository.

## Checks

Run `python -B tools/verify_original_cabinet.py --game-root <root> --dependencies <pefile-and-unicorn-directory> --executable <rboriginalcabinet> --report <fresh-json>`. The test runs both hash-checked images in isolated test memory, including the game callbacks, AVS binary parser, property lookup, map import, clock conversion and XML writer. File operations, allocation, EA3 command and facility responses, and the declined log writer are test boundaries. The native side is compared by payload, call order, clock results, window flag and exact serialized bytes.

The 3,790 comparisons cover 2,048 region/read masks, 252 calendar cases, 1,400 pricing cases, 72 field variants, 12 synthetic logs, five interrupted property builds and one mounted settings input. Portable tests separately cover reload failures, cancellation, two writable fixture launches with a changed binary tax record, and first-backup retention. The iPad simulator fixture uses Foundation XML and Metal; it does not contain the original game module. Physical iPad behavior, network replies, the full TEST interface and the remaining game callbacks are not verified here.
