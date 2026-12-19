# Offline AVS SNTP startup

`libavs-win32.dll:100142D0` receives the `sntp` property, not a pointer into the 2,528-byte boot image. The Apple bridge passes a copy of the original typed subtree into the dedicated runtime. A missing subtree retains the original defaults. The XML fixture comparison can supply those same typed fields to the native read-only cabinet check.

## Recovered paths

| Source | Native behavior |
| --- | --- |
| `10012F40` | Preserve `ea_on`, `adjust`, original millisecond defaults, unsigned seconds conversion, same-name address traversal, three successful addresses maximum, and both fallback names only if none resolve. |
| `1002AFD0`, `1001CBF0`, `1001CEA0` | Reserve 872 bytes (14 blocks) from the high end of the last suitable private heap extent. Socket work uses the low end. |
| `10016940`, `1003A660`, `10027C60`, `10016760`, `1003A3B0` | Retain protocol 1, lease a socket slot and 20 private bytes, allocate a type-15 descriptor, create a real datagram socket and bind an ephemeral port. Both timeout requests use the low 32 bits; requests over 600,000 ms fail without turning an ignored option result into a fatal boot error. |
| `10013570` | Attempt a mounted read of `/dev/nvram/sntp.xml`. Require both signed 64-bit differences. On success seed from clock 5 plus `ntp_rtc`, then read clock 6. On failure read clock 6 then clock 5, with both differences cleared. |
| `100120B0`, `10012D20` | Start a real task via export 091 with stack request 4096 and priority 1. The no-server path enters a one-second wait without a successful adjustment. The native wait is interruptible for owner teardown. |
| `10012DE0`, `10012DA0`, `10012890`, `100194C0` | Bind the smoothed and direct clocks to selectors 1 and 3. Preserve unsigned wrap and the two-thirds/four-thirds convergence limits. The debug offset applies only to selectors 0 through 4. |

On cancellation the owner removes the two clock bindings, wakes and joins the task, then releases mutexes, socket descriptor, private leases and protocol references before shutting down worker and network services. Failures at a later boundary follow the same lifetime rules. Startup never reports a completed time exchange.

## Platform and evidence limits

Only offline mode is connected. The resolver is disabled, including default hostnames, and the socket is confined to loopback instead of the Windows wildcard. There is no send/receive path, live time query, host clock change, new SNTP backup write or EA3-provided peer. The reader supports bounded original binary properties. Unsupported or missing backups take the local-clock path without replacing the file. The `netsci` decision follows this stage; enabled nonempty configurations stop before the optional filesystem registration, and disabled configurations reach the logger boundary. Neither represents AVS boot completion.

`tools/verify_avs_sntp.py --dll <libavs-win32.dll> --dependencies <analysis-packages> --executable <rbavssntp.exe> --report <new-json>` compares 210 configuration cases and 1,028 clock pairs against original instructions. Configuration lookups and resolver results are fixtures; native resource lifetimes are checked in separate tests. Repeated construction, active-task cancellation, optional backup reload, malformed input, high/low heap coalescing, descriptor release, missing socket capacity and mutex failures are covered without game files in CI.

AVS2 2.15.8 r6631 SHA-256: `d062780e88927b442eb6443f310d9b9f692ce6426e3bbf7e284e9d0a15bdfc91`. Local Official IDA MCP reports in `native-port-346cf6a` include `official-sntp-owner.json`, `official-sntp-clock.json`, `official-sntp-resources.json` and `official-avs-tail.json`. The clock register arguments were checked against the instruction stream. No original binaries or decompilation reports are in Git.
