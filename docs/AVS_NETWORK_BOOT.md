# Local AVS network bootstrap

This registration phase leads to [offline SNTP initialization](AVS_SNTP.md). Registration itself does not enter EA3, resolve a host, bind a socket, contact a time server or make a game request. Protocol registration is local state, not a connected client.

## Source map and limits

| Source | Implementation |
| --- | --- |
| `10014140`, `10025A70`, `10011E60` | The target has an empty optional network configuration file field. A nonempty path follows the original property reader sequence: open mode 1 with size 420, query the property size, seek to offset zero, allocate the property buffer, create the type-23 property object and read it. Every intermediate handle is released on success and failure. The platform operations are version-bound, so an arbitrary Windows callback table is not accepted. |

| Source | Implementation |
| --- | --- |
| `10014140`, `10025A70`, `10011E60` | The target has an empty optional network configuration file field. A nonempty path follows the original property reader sequence: open mode 1 with size 420, query the property size, seek to offset zero, allocate the property buffer, create the type-23 property object and read it. Every intermediate handle is released on success and failure. The platform operations are version-bound, so an arbitrary Windows callback table is not accepted. |

The original SNTP entry at `0x100142D0` logs `boot sntp`, creates the `sntp`
property view when present, and passes its result to the SNTP initializer. A null
configuration is passed through as the default-server path. The boot caller does
not consume the network boot return value. It then invokes `0x10014310`, which
validates the optional netsci server address, registers the netsci filesystem and
mounts `/dev/netsci`.

The SNTP initializer at `0x10012F40` reads `servers/addr`, resolving up to three
configured entries and using built-in fallback names when the property is absent.
| `1003AEC0`, `10058CF0` | Initialize a sixteen-record address cache. Capacity uses the low byte of the u16 input, clamped to 16. The expiry is at least one 1024 ms unit, rounded up from seconds. Entries have one-based IDs and free links. |
| `1001BEA0`, `10042A90`, `1001BF20` | Check out the shared condition-state pool, construct native synchronization resources using the thread limit and bind a type-5 descriptor. Unwind native failures without leaking slots. This is creation and lifetime, not the complete wait/signal export family. |
| `10025C10`, `10026435` | Windows acquires a real Winsock lifetime; iPadOS uses the platform socket stack with no process initialization call. Register IDs 0 and 1, then 2 only when configured. No raw socket is opened. |
| `10011DB0`, `1003B330`, `1003B020`, `1003B124`, `1003B160` | Register optional `100`, `101`, `103` (hex) in order, then derive `102` from a retained and released ID 0. Enforce the three ID ranges of 8, 14 and 10 slots. Preserve vacant, initializing and active reference states in the actual private table. |

The supplied configuration selects `0, 1, 2, 0x103, 0x102` with eight cache entries. The fixed protocol initializers have no protocol-level work buffers; the optional three report socket work sizes. Native records retain IDs and those sizes without copying function pointers. Missing packet handlers, resolver behavior, SNTP, optional netsci, final boot work and original shutdown sequencing are not represented as working. The runtime keeps all resources alive until cancellation and unwinds them in dependency order.

## Validation

`tools/verify_avs_network_boot.py --dll <libavs-win32.dll> --dependencies <analysis-packages> --executable <rbavsnetworkbootstrap.exe> --report <new-json>` runs the original local boot instructions with Win32 imports, descriptor allocation, condition-slot checkout, synchronization primitives, logging and memset isolated. Unexpected imports fail. Across 161 cases it compares cache sizing, expiry, logging, free chains, registration order, slot selection and socket work sizes. It also verifies all 19 original callback entries per installed protocol are non-null and checks the base alias. No packet operation is part of these comparisons.

The AVS boot caller at `0x100138C0` invokes network boot at `0x10013F96` and
does not consume a network return value. It then calls `0x100142D0` for `boot
sntp`, followed by `0x10014310` for the optional netsci filesystem, and only
then reaches the final boot and finish stages. The netsci phase validates the
server address, registers the filesystem, and mounts `/dev/netsci`; each
failure has a separate original log branch.
`tools/verify_avs_config_import.py` additionally accepts `--cabinet-executable <rbavsnativefilesystem.exe>` to pipe the original XML fixture's verified 2,528-byte image into the native owner. This path uses Python XML tokenization and gives the runtime no backup/write destination. It reads the selected original `clock.xml` through AVS mounts, not a synthetic success callback. It is independent of Foundation, simulator and device tests.

Original SHA-256: `d062780e88927b442eb6443f310d9b9f692ce6426e3bbf7e284e9d0a15bdfc91`. Official IDA MCP evidence in `native-port-346cf6a` includes `official-net-start.json`, `official-net-context.json`, `official-net-register.json`, `official-net-pools.json` and `official-net-admission.json`. The instruction and host reports stay outside Git.

The original open-failure path logs `avs_fs_open_r()` and continues with a null
network property, which then reaches the SNTP default-server path. RBiOS now
preserves that behavior for a configured path that cannot be opened. A readable
network property still stops explicitly until its original property-query
adapter and SNTP consumers are implemented.
