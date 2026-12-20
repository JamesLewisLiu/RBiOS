# Offline cabinet bookkeeping

After [POS configuration](EA3_POS.md), EA3 `100199C0` starts the bookkeeping dispatcher. The caller continues to [shared cache initialization](EA3_SHARE.md) at `10028B40`. This is not EA3 completion, TEST entry or a game session.

## Boundaries

The selected mount is read only for bookkeeping. The three original `bookkeep0.xml`, `bookkeep1.xml` and `bookkeep2.xml` files in `/dev/nvram` contain packed binary properties. They are operational cabinet counters, not configuration edits or player saves. The original task can request output during the first timer pass and on shutdown. The app does not replace these files, redirect output to another directory or claim success: it reports unavailable writes and keeps a failed-bank bit mask in `AvsNativeRuntime::Report`. Writes are nonfatal to the original dispatcher. The separate test-only writer uses a new isolated fixture directory and `CabinetConfigStore` to check restart and first-backup retention. No player data, deferred upload, external service or real transaction participates.

## Source map

| EA3 address | Recovered behavior |
| --- | --- |
| `100199C0`, `1001B2E0` | Create the AVS mutex and event, initialize the two activity banks and the machine-time bank in order, then admit the 4,096-byte priority-3 AVS task. The original state begins at `10058080`; the live activity tables are at +1012 and +2616, and the time fields at +3728. |
| `1001B0C0`, `1001AC30`, `1001B230`, `1001B2A0` | Lease a 2,560-byte workspace and use a temporary type-20 descriptor with a 256-byte bounded header destination. Preserve version-specific packed-property field order, types and array lengths. The first two records use a 148-byte prefix and 644-byte value block including the length. The third uses 80 and 152 bytes. |
| `1001AD20`, `1001AE90`, `1001ACC0`, `10053420`, `100534A0` | Read each mounted bank separately. A missing or invalid bank retains its initialized state. Track invalid and loaded banks separately. Interleave eight daily and 53 weekly timestamps and counters in native state, with seven weekday and 24 hourly counters. The third bank has four time counters and 32 variables. |
| `100198F0`, `1004A7FC`, `1001A240`, `10019D90` | The typed command API covers selectors 0 through 12: calendar and offset, enable and query, reset, rollover, series, activity change, summary, time query, duration, masked variable sum and indexed variable update. Retain missing-value markers, ring epochs, unsigned wrap and notification bits. These commands are not a replacement operator UI. |
| `1001A6A0`, `1001AB90` | The first event wait is 1 ms. Later waits target the next hour on AVS clock 0. `1001A6CE` and `1001A76D` combine the low 32 bits of the initial active counter multiplied by 1,000 with elapsed whole seconds. Preserve this unusual source behavior, not an assumed unit correction. |
| `1001A9C0`, `1001AB40`, `1001A930` | Under the AVS lock, snapshot the banks selected by bits 0, 1 and 2. Perform I/O outside the lock, in bank order. The native sink receives contiguous bytes corresponding to the two original write vectors. |
| `10019970`, `10019980`, `100252C0` | On teardown issue the rollover check and signal `0x80000003`. Join the worker before closing its event and mutex, then release POS work. The combined POS finalizer is installed after task admission and before share initialization. |

## Verification

Run `python -B tools/verify_ea3_bookkeeping.py --game-root <root> --dependencies <pefile-and-unicorn-directory> --executable <rbea3bookkeeping> --report <fresh-json>`. The hash-bound, offline host harness runs original AVS property import/export and EA3 bookkeeping instructions. File operations and time, waits, descriptors, allocation, logging, locks and task scheduling have isolated fixtures. It compares 24 worker sequences, 144 scheduled passes and 1,204 commands. The original emitted 295 write vectors across the scenarios. These are not additional independent test cases. The selected-record data is transferred only through the local process pipe, not printed or stored in the report. Native tests also exercise resource exhaustion, malformed data, failed writes, shutdown and restart.

External Official IDA MCP evidence includes `official-ea3-bookkeeping-records.json`, `official-ea3-bookkeeping-worker.json`, `official-ea3-bookkeeping-file-buffers.json`, `official-ea3-bookkeeping-control.json`, `official-ea3-bookkeeping-commands.json`, `official-ea3-bookkeeping-access.json`, `official-ea3-bookkeeping-queries.json` and `official-avs-bookkeeping-map.json`. Full property-service coverage, live operator interaction, share startup and real device validation remain separate work.
