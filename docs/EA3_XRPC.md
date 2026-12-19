# Local XRPC registration and service-list arguments

On the matching offline startup path, [EA3 configuration](EA3_BOOTSTRAP.md) feeds the local XRPC owner. The next call is `libavs-win32-ea3.dll:100120F0` from `1000CE47`, before the service-list buffers, task and refresh alarm are created. Nothing in the registration path invokes a method, resolves a hostname, opens an external connection or reports remote success.

## State and source mapping

| Source | Native behavior |
| --- | --- |
| EA3 `10010FE0`, `100562C0` | Acquire a real AVS service mutex and keep the bounded host, three debug lists, URL-slash, SSL and HTTP/1.1 flags. A temporary 88-byte private context is charged during local correlation-tag creation. The original clock selector is 0. A nonempty configured tag replaces the computed value, up to eight bytes. This is not a player ID or an authentication operation. Neither host nor tag is in the app report. |
| AVS `10011CC0`, `1003AB50`, `1003ACC0`, `1003ADB0` | The two local interface projections take four IPv4 bytes, then six hardware-address bytes per interface, from up to four 28-byte records. The offline app supplies no cabinet interfaces; it does not enumerate unrelated device identifiers. Synthetic snapshots exercise ordering and boundaries. The non-security tag uses the existing asset-format digest implementation, now shared before hex rendering. |
| EA3 `1000DA80`, `10052F60` | Install the one built-in protocol definition, ID 1, under the XRPC mutex. Five typed operation roles replace the original function pointers. This is registration metadata, not a working wire codec. Duplicate registration fails. |
| EA3 `1000DB60`, `1000DB90`, `1000DB9C` | Check module and method names, table length, kind and duplicate modules. Initial method bindings are typed route IDs, not raw addresses or success callbacks. Each module owns a high-end private allocation of 28 bytes plus three filter bytes per method. Internal flags are at +20 and +21. |
| EA3 `1000E2B0`, `1000E1C0`, `1000C2D0` | Names must be nonempty with only ASCII alphanumerics or underscore. The three case-sensitive lists match a module or a `module.method` name. Flags record metadata only. They never change the offline network policy. |
| EA3 `1000CDEE` to `1000CE47` | A host without a slash becomes `http://<host>/`; a complete URL is preserved. Service-list arguments are 2,048 bytes per buffer, the URL, `servurl/nr_notifier` and `option/service`. Formatting is not a service discovery request. |
| EA3 `10010F60`, AVS `10024610` | After owner creation, register the third EA3 finalizer. It closes the mutex, clears the 28-byte headers and releases modules in forward order, before filter and configuration cleanup. Mid-registration failure releases all prior modules. |

### Initial registry

| Add function | Method table | Module | Methods |
| --- | --- | --- | --- |
| `10029820` | `10053F40` | services | get |
| `100299E0` | `10053F78` | pcbtracker | alive |
| `10029C50` | `10053FB0` | pcbevent | put |
| `10029E60` | `10053FE8` | message | get |
| `1002A060` | `10054020` | facility | get |
| `1002A150` | `10054058` | apsmanager | getstat |
| `1002A1D0` | `100540A0` | sidmgr | create, open, touch, branch, close |

Only `services` sets both internal flags. Six 31-byte leases and one 43-byte lease consume seven 64-byte blocks. The registration data preserves the original method fields at +16 and +20 through +23. Generic dynamic tables, other method kinds, message framing, service handlers, session startup and live exchanges are not implemented here.

## Evidence

The version-bound [EA3 instruction harness](EA3_BOOTSTRAP.md) now also runs 80 cases from `1000AD20` up to the first service-list instruction, with an explicit stop hook before discovery. The original tag, registry order, module and method names, flags, allocations, service arguments and finalizer order are checked against the portable implementation. These cases use a deterministic synthetic clock, unavailable or synthetic interfaces, fixture locks and allocator, and the earlier property and logging fixtures. Original files remain unmodified. No live transport participates. The native tests separately cover duplicate registration, invalid order, allocator exhaustion during tag creation and after the first module, lookups and idempotent cleanup.

Official IDA MCP evidence remains outside Git: `official-ea3-services-registry.json`, `official-ea3-xrpc-tables.json`, `official-ea3-module-allocation.json`, `official-ea3-module-validation.json`, `official-avs-local-host-info.json` and `official-avs-local-system-read.json`. The earlier [Apple build](https://github.com/JamesLewisLiu/RBiOS/actions/runs/50538561327) at `738e9a3` reached XRPC entry twice in a synthetic simulator fixture, not service-list startup or physical hardware.
