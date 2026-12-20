# EA3 cabinet cache peers: offline branch

After the [cache command task](EA3_SHARE.md), the client now owns a real **loopback-only** TCP listener when the configuration enables it. This is not an EA3 backend. It never reads a peer request or sends a response. Offline discovery has no cabinet network interface. Instead of simulating successful discovery, startup takes the original nonfatal failure branch and continues to the [package list initializer](EA3_PACKAGES.md) at `libavs-win32-ea3.dll:10019500`. No remote compatibility, package download or gameplay is implied.

## Instruction map

Addresses below refer to the supplied EA3 2.15.8 image except where marked AVS. The source evidence comprises isolated IDA function analysis, instruction inspection of the listener worker and the two-image comparison harness.

| Address | Native behavior |
| --- | --- |
| `10028B40`, `10035BC0`, `10035A30` | Zero the listener owner. If configuration byte +202 is nonzero, request protocol 0, option 4 and the proxy port at +200. Bind immediately; on failure wait one second per retry. The source tests the 300 limit only after groups of 16 failures. The last possible success is bind call 305. Option failures are nonfatal. Request 1,000 ms send/receive timeouts and a 20,480-byte priority-1 AVS task. |
| AVS `10016940`, `1003A660`, `10016580`, `1003A780`, `1003A5A0` | Both the parent and each pending accept retain protocol 0, borrow a 12-byte socket slot, reserve 20 private bytes and allocate a type-15 descriptor. Close the native handle, release private work, return the slot and drop the protocol reference on failure or close. |
| `100354A0`, `10033010`, `10032180`, `10032280` | Listen with backlog one. A timeout (`80081000`) repeats; other errors back off 100 ms. An accepted address must be registered and older than the retry threshold. The table is absent during initial launch and empty after offline discovery. Reject and close without reading data. |
| `10034EF0`, `100330E0`, `10033170`, `100331A0`, `10034F20` | Allocate `4 * nr_open + 4` bytes for node references and `12 * nr_node + 8` for the allowed addresses. Both allocations are high-end. Create the allow-list lock and communication lock. |
| `10034F60`, AVS `1000AFB0`, EA3 `10014480` | Generate the group tag and original bounded configuration. The AVS type-21 memory reader uses the internal XML grammar, a 1,024-byte source and 2,424-byte property limit. Import the 17 fields at `10053000`. A null reader uses the original alternate defaults; it is not a successful 464-byte setup. |
| `10036E10`, `1002DD30`, `1002E638`, `1002DFD0` | Restore the 16-byte software/group tag, 80-byte filter, model lists, letter sets, date comparisons, ranges, wildcards and group masks. Use the selected model and destination to validate the group tag. |
| `1002EE10`, `1002EDD0`, `1002D780`, `10036C00` | Import the two generated event masks with separate 80-byte temporary allocations. Allocate `816 + 128*n + (2*n+3)*(align16(data)+24)` bytes. Build the aligned node and payload chains using native relative offsets. The selected configuration uses 20 nodes and 464-byte data, requiring 24,360 bytes. |
| `10036440`, `100366A0`, `10036574`, `1002D3F4` | Reserve a real AVS condition-state record. Selector 7 accepts a table of eight 28-byte interface records. An unavailable, invalid, down or loopback interface fails discovery and releases the condition and temporary arena. The caller sets the fallback address to `127.0.0.1`, ID zero, without admitting a sender or broadcasting. |
| `10034E30`, `10033030`, `10035BE0`, `10035A00` | Unpublish selection under the peer gate before releasing its locks and storage. Signal the listener, join the task, destroy it and close the parent socket. Repeated cleanup is harmless. The nested stack has eight callbacks when enabled, seven otherwise. The parent share callback is published only after package startup and finalizer fixation. |

## Platform differences and open work

The original wildcard bind is deliberately restricted to IPv4 loopback. The runtime verifies the bound address and never falls back to a LAN interface. Windows refuses the address reuse request because that option can share an occupied endpoint. The Apple adapter requests reuse. The owner can interrupt bind retries and accept waits during shutdown. An invalid zero node count stops explicitly instead of entering the original underflow loop. A nonnegative short interface table does not stand in for the unavailable-interface branch. Live EAUDP, peer registration, serving cache data and active package transfers remain unavailable.

## Checks

Run `python -B tools/verify_ea3_cache_peers.py --game-root <root> --dependencies <pefile-and-unicorn-directory> --executable <rbea3cachepeers> --report <fresh-json>`. The harness runs isolated original instructions with synthetic socket, time, task, memory and adapter boundaries. It compares 80 listener cases (36 admitted), 12 discovery configurations and 301 filter/tag cases (47 invalid). The native batch uses AVS tasks and a synthetic driver. A separate portable test connects only to its own ephemeral loopback socket and verifies refusal, cancellation on an occupied port, socket-pool exhaustion and clean release. No remote endpoint, shared game data or account input is used.
