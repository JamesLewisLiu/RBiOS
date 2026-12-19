# Offline session startup and EA3 client inputs

The selected non-product configuration continues from the [service-list owner](EA3_SERVICE_LIST.md) through facility initialization. The [primary client](EA3_PRIMARY.md) is allocated at `libavs-win32-ea3.dll:1000BE98` (`ea3_new`), reached from `1000BE61`. No remote session, EA3 start sequence or game main loop has run.

## Source map and lifetimes

| Source | Recovered behavior |
| --- | --- |
| EA3 `10013680`, `10013741`, `1000C330` | Reserve the 1,456-byte property workspace, 31 peer records, a mutex and an event. With transport unavailable the non-product branch reports keepalive disabled. Product mode stops with an error. Neither branch claims a successful connectivity check. |
| EA3 `100138FC`, `10012D00`, `10013644`, `100133A0` | The original stride is 104 bytes: descriptor at +8, index +12, name +16, address +32, intervals +36 and +40, first clock +88. Native links keep full pointer width. Register server, center and router in slots 30, 29 and 28, with 1,000 and 5,000 ms defaults. Duplicates, invalid intervals and descriptor exhaustion reject a registration. |
| EA3 `10013AD0`, AVS `100249B0` | Read the mounted `/dev/nvram/keepalive.xml` through the bounded workspace. Install the three addresses and six intervals together or retain the defaults. Missing files, incomplete properties and unsupported content do not cause writes. The [XML builder](AVS_XML_PROPERTY.md) now handles typed address fields in network byte order. |
| EA3 `10013560` | Signal shutdown, release type-16 descriptors in active-list order, then dispose of the event, mutex and private lease. The offline branch does not create network workers. |
| EA3 `1001CD90`, `10053500`; AVS `1000A730` | Import the 48-byte session map. An empty `sidmgr/cardgid` uses `soft/model`. The group must fit 16 bytes including the terminator and use the AVS name alphabet. It describes software compatibility, not a player identity. |
| EA3 `1001BC70`, `1001CC80` | Acquire a mutex and two distinct type-6 events. Start a priority-2 AVS task with a 4,096-byte stack request. In the empty-session branch it waits up to 1,000 ms per pass. Wake and join it before releasing the completion event, group, mutex and wake event. No active session handling is claimed. |
| EA3 `1000AE9D`, `1000B278`, `100161E0`, `10016BF0`, `10016978` | Initialize the nine option words and local cabinet tag. Store the AVS2 version and revision in a 1,976-byte string arena. Invalid metadata bytes reject a pair. Exhaustion rolls back the pair. The two original `10016640` callbacks return immediately; native cleanup uses the same slots to release the metadata mutex and clear transient state. |
| EA3 `10026A80`, `10026870`, `1000BCBC`, `1000BD40` | Acquire the facility mutex, retain the text encoding and assemble the software code. The 100-byte original client input block maps to eleven bounded string views followed by fourteen 32-bit values. The Apple bridge only receives status and counts. |

Ten finalizers are live immediately before primary client creation. Cancellation unwinds facility, service metadata, local tag, idle session, keepalive, message storage, service list, XRPC, filters and configuration before AVS teardown. This does not establish shutdown of a fully started client.

## Verification

`python -B tools/verify_ea3_session.py --game-root <root> --dependencies <pefile-and-unicorn-directory> --executable <rbea3session> --report <new-json>` uses the same [paired images](EA3_BOOTSTRAP.md) as earlier checks. The 88 keepalive cases cover both product decisions, partial backups, descriptor pressure and original close callbacks. There are 260 group checks and 32 combinations through client allocation entry. The harness exercises the original idle loop and cleanup separately. It supplies synthetic transport failure, time, property, synchronization, allocation and scheduling inputs. Native tests use actual finite pools, descriptors and a worker with event wakeups. A separate read-only host run checks the supplied cabinet backup without printing its contents.

The external Official IDA MCP records are `official-ea3-module-allocation.json`, `official-ea3-service-list-extra.json`, `official-ea3-keepalive-session.json`, `official-avs-xml-ip4.json`, `official-avs-session-name-check.json`, `official-ea3-post-session-owners.json`, `official-ea3-boot-platform-id.json` and `official-ea3-services-environment.json`. The evidence files are not shipped with the app.

The later EA3 owners, optional service method execution, original game main, scenes, live client behavior and physical device acceptance remain open.
