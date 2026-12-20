# EA3 package list and download task startup

Following [offline cache discovery](EA3_CACHE_PEERS.md), `10019500` creates the package service. The mounted configuration continues to [eacoin initialization](EA3_EACOIN.md) at `libavs-win32-ea3.dll:10006930`. This is the first caller after `10028B40` returns and the outer share finalizer is registered. It is **not** the end of EA3 boot.

## Call and allocation map

The addresses are from the supplied EA3 2.15.8 image, checked in IDA and against isolated instructions. Original data stays on the mounted path; all package state is transient.

| Address | Recovered behavior |
| --- | --- |
| `100196A0`, `1000DB60`, `100533A0` | Register `dlstatus.done` and `dlstatus.progress` unconditionally in the existing XRPC table. Both are type 1 with zero field +16. Registration is independent of the optional `package` module. Neither method is an acknowledgement. |
| `10019500` | Clear the 84-byte owner at `10058020`, reject a zero package access period, reserve `32 * nr_files + 44` and `640 * nr_open + 44` bytes from the high end, then create the two aligned AVS arrays and the descriptor mutex. List slots use 16 bytes and file slots 620 bytes. |
| `100196C0`, `1001974C` | Reserve an eight-byte page table followed by two buffers of `604 * pkglist.nr_entry` bytes. The 60-byte machine uses list counts at +24 and +32, two page references at +40 and +44, and a generation at +48. Both counts begin at -1 (unavailable), not 0 (published empty). Native bindings replace 32-bit pointers. Create the event and swap lock before the two priority-2 tasks. |
| `10016070`, `10016120`, `10016188`, `10015F10`, `10015FF0` | The 20-byte balancer retains the local phase word, strict and immediate flags, cycle, phase offset, previous time and deadline. Preserve the 64-bit product before shifting by 16, unsigned wrap before division and the first non-immediate deadline rule. Only the local service label and the existing volatile cabinet tag participate. |
| `10015E30`, `10015E70`, `10015EB0`, `10016050` | Sample AVS clock 1 in whole seconds. Compare unsigned low words, calculate the wait in 64-bit milliseconds, advance or change the period, then clear and release the record. |
| `10018E70`, `1000C520`, `10011AF8` | The 4,096-byte list task polls service availability every 100 ms until a real address is present. Its timer starts at 180 seconds with immediate access. A failed request doubles the prior retry interval from five seconds up to the configured cap. A successful decoded reply filters unsupported sum types and compacts accepted 604-byte records into the inactive page. Swap under the lock and increment the generation only on success. |
| `10017B04`, `10017C00`, `10017F50`, `100188D4`, `10018D90` | A missing list cannot be opened. Use a type-18 descriptor backed by a finite slot, generation and signed index. Iteration returns -1 for a stale or invalid cursor, 0 at the end and 1 for a copied row. Never expose page pointers across a swap. |
| `10016E20` | The 16,384-byte download task reserves `624 * nr_files` low-end bytes and creates separate ten-second and 1,800-second timers. Preserve the 100 ms idle wait, auto-download gate, missing-list result and zero-total progress branch. The offline profile declines a due progress request without transmitting anything. |
| `10028C81`, `10028C99`, `10028B10` | Add `100191E0`, fix the nested finalizer in private storage, then register the share owner on the outer stack. The selected configuration has nine nested callbacks and 13 outer callbacks. A disabled cache listener reduces the nested count to eight. |
| `100191E0`, `100192B4`, `100194A4` | Stop and join download first. Invalidate remaining native cursors on cancellation, signal and join the list worker, then release the swap lock, event, both pages, page table, descriptor mutex, file and list arrays and their backing leases. Only then tear down discovery, listener, commands, alarm and cache storage. |

## Evidence

Run `python -B tools/verify_ea3_packages.py --game-root <root> --dependencies <pefile-and-unicorn-directory> --executable <rbea3packages> --report <fresh-json>`. Both original images are checked by hash, mapped without host loading and run with isolated memory, clock, scheduler, service and decoded call fixtures. The native side uses actual AVS resource pools, events, task admission and TLS.

- 720 timer sequences compare the full record and time queries on creation, use and cycle changes, including time wrap and a zero update.
- 72 owner cases cover period rejection, slot capacities, allocation sizes, task admission order, the original no-service path and cleanup. Worker allocation order is compared independently of OS scheduling.
- 70 decoded response cases check filtering, compaction, list availability and generation. Portable tests also cover an oversized reply, dropped requests, cursor exhaustion and invalidation, an unavailable download workspace, startup cancellation and repeated shutdown.

## Limits

The supplied service table does not publish a package endpoint. The app installs no transport for `package.list` or `dlstatus.progress`; decoded responses are injected only in tests. No downloads, package file I/O, delivery acknowledgements or LAN discovery are enabled. For safety, the native code rejects results beyond either configured bound and invalidates open cursors during cancellation rather than allowing a dangling reference. Positive active downloads still require the original request, transfer and completion paths. No account, credit or score operation, full-process Windows replay or device test is implied.
