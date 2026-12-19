# Primary EA3 client and machine records

After [facility and client-input setup](EA3_SESSION.md), the native launcher now creates the primary EA3 owner, starts its idle XRPC task and registers the selected optional service tables. EA3 then enters [POS setup](EA3_POS.md) at `10025330` from `1000B072`. Neither creation nor a populated operation mask means that the EA3 main loop, transactions or game have started.

## Ownership and layout

| Source | Native behavior |
| --- | --- |
| EA3 `1000BE98` | On the primary branch, reserve 156 bytes from the high end of the AVS private heap. Retain the 100-byte argument layout with eleven native string views and fourteen 32-bit values. Allocate the client event at +108. The operation word at +112 is initialized separately from the XRPC and core machines. The eleventh EA3 finalizer is added only after the complete constructor returns. |
| EA3 `1000E470`, `1000E5E0`, `1000E3A0`; AVS `100248B0`, `100248EC`, `10024980` | Reserve 88 bytes plus two configured XRPC buffers. The capacity falls back to 4,096 and timeout to 60,000 ms on zero. The eleven AVS encoding aliases use ASCII case folding; an unknown name adds no encoding bits. The working image contains relative offsets and tokens, never host addresses. Sizes outside the signed heap domain fail before allocation. |
| EA3 `1000E640`, `1000E3B0` | Allocate a wake event, RPC mutex and completion event, then admit a priority-2 task with a 32,768-byte stack request. It must enter with its real AVS TLS descriptor. It waits without a deadline, reposts the shutdown bit and checks the empty queue under the mutex. A nonempty transaction is unsupported, not a successful response. Wake and join the worker before releasing events, mutex and buffers. |
| EA3 `10025D40`, `10026080` | Create the shared core mutex, then the six owners in the order below. Each state header contains the action map at +48, indexed by the low seven bits of the symbol. Option word 4 controls whether the PCB event owner and its queue exist. Each live owner contributes its own operation mask before the primary-only bits are applied. |
| EA3 `10026000`, `10025F00` | Assemble two 6-bit states, 14 bits of detail and six flags. A missing secondary state suppresses a detail update. Dispatch uses the current row and local event column. The original action sequence, signed result tests, direct actions, previous-state write and notification decision are applied. An unavailable required action throws; the implementation does not install always-success handlers. |
| EA3 `1000AFFF` through `1000B05F` | Register `cardmng`, `package`, `userdata` and `userid` only for nonzero service option bytes at offsets 472 through 475. The two internal flag bytes are independent. The supplied configuration selects the first two, for nine modules and 21 method definitions including the original seven modules. These definitions do not invoke any method. |
| EA3 `1000C340`, `1000C364`, `10025AF0` | Dispose of XRPC before the machines. Release PCB events, tracker, APS, facility, message and services, then the core mutex, primary event and storage. Construction failure also unwinds acquired resources. The app never runs a Windows module. |

| Machine | Constructor | State / action tables | Owner offset | Bytes | Columns / actions |
| --- | --- | --- | ---: | ---: | ---: |
| Services | `10016AD0` | `1005334C` / `100532C0` | 132 | 256 | 5 / 9 |
| Message | `1002B630` | `10054240` / `100541E0` | 144 | 248 | 4 / 8 |
| Facility | `10026970` | `100539A0` / `10053940` | 148 | 248 | 4 / 8 |
| Tracker | `1002B090` | `10054180` / `1004D5E0` | 136 | 344 | 6 / 13 |
| PCB events | `10022DC0` | `10053740` / `1004BD60` | 140 | 352 | 6 / 9 |
| APS | `1002BB20` | `100542D4` / `10054280` | 152 | 240 | 3 / 7 |

The PCB event owner additionally leases 128 bytes and twelve bytes per configured queue element. Its initial clock is sampled before allocation and stored at +288, unlike the other owners at +176. These are volatile service records, not a local score or upload history.

## Evidence and limits

`python -B tools/verify_ea3_primary.py --game-root <root> --dependencies <pefile-and-unicorn-directory> --executable <rbea3primaryclient> --report <new-json>` runs 144 original owner lifetimes including the earlier 48 reference cases, 1,024 packed-state updates, 2,100 dispatches across every machine cell, and all 16 optional module combinations. The comparison observes private allocation and release order, descriptor counts, width, format, timeout, masks, indexes, action order, notifications and module metadata. The host-only harness supplies allocator, synchronization, clock and task boundaries. Original action callbacks are replaced by controlled signed results; their business side effects are not verified here. The native side creates a real worker and separately tests partial heap, mutex and event exhaustion, cancellation, missing handlers and overflow rejection.

External Official IDA MCP records include `official-ea3-primary-owner.json`, `official-ea3-primary-components.json`, `official-ea3-primary-local-owners.json`, `official-ea3-primary-operations.json`, `official-ea3-control-machine.json`, `official-ea3-action-families.json`, `official-avs-primary-encoding-lookup.json` and `official-avs-primary-encoding-name.json`. No original file or cabinet value is bundled. Secondary clients, XRPC request execution, business handlers, the EA3 start sequence and the original game loop are still open.
