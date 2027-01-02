# Game network-system initialization

The [storage caller](ORIGINAL_GAME_STORAGE.md) allocates the outer four-byte owner (`12477E80`). It then calls `reflecbeat.dll:1007DC80` at `1016A2BA`. **The original condition at `1016A2BF` checks the outer pointer, not the function's boolean return.** A missing outer owner produces application error 4 (return 1104). The inner initializer returns false on an offline launch without a cabinet interface. Configured launches can initialize with a local address while the EA3 tracker remains unavailable. The outer pointer exists, so the caller emits `[03]Boot/NetworkSystem` and starts the [BM2D allocator](ORIGINAL_BM2D.md) at `10024490`.

This result is independent of [EA3 service status](EA3_EVENT_LOOP.md). It is not a successful session. No DNS lookup, external listener, packet transmission, authentication, player identity, match or result submission is part of this startup step.

## Native lifetime and decisions

| Source | Recovered cold path |
| --- | --- |
| `10187BC0`, `10188430`, `10188450` -> `10021160`, `10188470` -> `10022090` | Set up the 2,768-byte publication block, cold address state, three lists and three tree owners before the game entry checks. The native object belongs to the launch, not the process. |
| `1001AF40`, `1007B1E0` | Create the 13,376-byte inner record, set +36 to 600, clear the 12,800-byte area from +52 and initialize both maps. Retain the reset flags at +12857, +12864, +12865 and the end-state fields. The application allocation is separate from the AVS private heap for sockets. |
| `10079D70` -> `1001D340` | Construct the 20-byte receive manager, then four 56-byte list records for Just Reflec, judgment, message and score. Each owns a proxy, head and real recursive lock. No packet is placed in a queue during this phase. |
| `1005A960` -> `10058FF0`, `10059C00`, `10059560` | Open UDP, bind port 5700 and set AVS options 9 and 0. Prepare sixteen 1,064-byte connection records with indices 1-16 and state 2. Open TCP, set option 9, bind 5700 and listen with backlog 16. Failed stream setup closes the stream before releasing the datagram; a failed interface lookup releases UDP then TCP. |
| `100598F0`, `10059300` | Registration continues even on local socket failure. Bind twelve stream and eight datagram entries from `102938B4` and `102938E4`, using the three model bytes and an index. Tables are separate. The original entry addresses identify methods; no host pointer is derived from them. Packet consumers are not implemented by registration. |
| `1007DD37`, `1007A8A0`, `1007A1D0` | Copy the local address and effective port at +13288 and +13292. Request selector 2 independently, even when setup failed. Fewer than four bytes returns false. With a valid row, publish the directed broadcast and local endpoint and allocate the 4,184-byte forwarding record with the `1007B400` callback identity. |
| `1007C650`, `10079CF0`, `1001CFD0`, `10058F90`, `100599C0` | Retire receive queues in reverse order under their locks, release the socket owners and drop the launch-local storage. Partial startup never runs a successful game exit. |

The offline platform reuses the AVS type-15 datagram owner and loopback stream driver. Both are restricted to `127.0.0.1`, not the Windows wildcard. AVS `100168A0` -> `1003A3B0` -> `100276B0` maps option 9 to nonblocking mode and option 0 to the broadcast flag. Setting a socket option does not transmit anything. This adapter exposes no send, connect or accept operation. A bind failure is an observed local failure, not a reason to start on another port.

## Address and facility boundaries

AVS ordinal 98 (`10011CC0` -> `1003AB50` -> `1003ACC0`) projects each of up to four cached 28-byte records. Selectors 0, 2 and 3 return four bytes per row at offsets 8, 12 and 16. The offline profile supplies no cabinet records. [Configured iPad launches](ORIGINAL_TEST_NETWORK.md) use one IPv4 record. The directed broadcast occupies +12 and the subnet mask occupies +16. Loopback handles do not count as a cabinet interface. Capacity errors reject the entire projection. The original length checks use unsigned branches; the native caller explicitly stops on negative or inconsistent sizes rather than publishing undefined memory.

When selector 2 succeeds, the original counts zero and link-local entries to compute an index, falling back to zero when the count reaches the number of addresses. It asks EA3 for `portfw/privateport`, `portfw/globalip` and `portfw/globalport` in order, even after a missing field. Selector 6 reads u16 ports; selector 9 preserves the IP bytes. A nonzero local address and all three fields are required before sampling four ticks and writing the endpoint records. Those fields are not a connection result. Actual facility responses, network I/O and callback dispatch remain unverified.

## Evidence

Run `python -B tools/verify_original_game_network.py --game-root <root> --dependencies <pefile-and-unicorn-directory> --executable <rboriginalgamenetwork> --report <fresh-json>`. The test executes the original CRT owners, initializer, table registration, address selection and teardown in isolated memory. The matching AVS selectors and memory operations run against a separately relocated AVS image. Socket calls, external APIs, allocation, locks, clocks and EA3 field reads are controlled fixtures. No PE code is executed by Release.

The 472 cases compare socket call and cleanup order, allocation sizes, handler keys and bindings, connection slots, normalized owner/endpoint bytes, four receive-list lifetimes and final return. Of these synthetic cases, 336 reached the forwarding owner, 136 returned false and 28 populated both endpoint fields. Another 400 checks compare selector lengths and destination bytes, including insufficient capacities. Portable tests separately exercise real loopback creation and teardown, partial cancellation and service lifetimes. The mounted comparison uses a recording display and real cabinet input. The simulator uses Metal and generated inputs. Neither is physical iPad or live-server validation.

## First offline ticks

The [boot loop](ORIGINAL_BOOT_FRAMES.md) reaches `100A1FA0` with the online flag clear (state 5, detail zero). `1007B480` decrements the signed heartbeat timer and rearms it to 36,000 ticks after the first attempt. `10059210` and `1005ABD0` frame the two-byte payload with the model tag, big-endian length and AVS 260 checksum. The actual offline socket ID is zero: AVS 114 (`100162E0`) rejects it with `80080009` before transport. The native code preserves that error and makes no external call.

`1005A130` and `100590A0` have no active peers or live sockets. The original empty per-tick proxy and sentinel (4 and 12 bytes) are released in the same pass; the native empty path checks the lists without retaining this scratch. `1007A8A0` now creates the forwarding owner and its proxy without the startup callback. `1007A630` retries the interface and facility lookup but supplies no address on the selected profile. The retained count rises from 67 to 69 blocks (21,624 bytes). Six isolated passes compare the retained images and packet, including the original AVS invalid-descriptor branch. A portable test separately exercises the full 36,000-tick interval.

## Local session reset

The [TEST controller](ORIGINAL_TEST_FLOW.md) reuses `1007C100`. It sets +12864/+12865, clears +12868/+12869, six bytes at +12892, byte +12898 and the word at +12900. The offline poll comparison includes this call on the fourth tick. A pending owner at +12888 needs `10059B70`; the native code explicitly declines this case rather than discarding a live connection.

## Game service publication

The game service record at 12477E60 and the EA3 service worker are
independent. A saved Service URL can yield HTTP 200 and a valid list
while the Japanese network notice still waits. EA3 ordinal 15 returns
2 on boot code 2003. The original 100EB740 route selects scene 20
before consulting credits. The 100C66B0 callback requires a real status
change to 3 to pop the notice. There is no guest timeout on this path.

The frame owner calls 100A1FA0 before scene dispatch and copies the state,
code and detail into AppSelection. A change on scene 20 also records the
game state, EA3 boot phase, code, detail, worker phase and resume count in
the current log. It suppresses identical frames and resets on scene exit.

| Source | Publication behavior |
| --- | --- |
| 1005C5E0 case 22, 1005C390, 100A2270 | The cabinet worker owns the service enable byte at +1, blocked byte at +3 and started word at 1249841C. The [device worker](ORIGINAL_DEVICE_BOOT.md#remaining-boot-checks) now runs the initializer after the input and data checks. Discovery alone cannot grant participation. |
| 100A1FA0 | Disabled, blocked and not started publish states 5, 3 and 1 respectively. No EA3 calls are made on these branches. The frame writes state at +4 and reason at +12. |
| EA3 ordinal 11 at 1000AC10 | A nonzero boot phase publishes code and detail at +16 and +20. Code 2012 sets state 6 and reason 7 without querying ordinal 12. |
| EA3 ordinal 12 at 1000AA40 | The primary path observes pending, retry, failure and server keepalive. The native adapter has no active maintenance window or override owner. The game handles the complete return range using isolated inputs. |
| 100A1FA0 live switch | Live 2012 also selects state 6 and reason 7. Phase 2 replaces code and detail. Phase 3 sets the one-time latch at +668. A stored error survives a poll that does not write a replacement. |

The original-instruction comparison runs with controlled EA3 publications
and no server or game process. It compares five record offsets, both call
counts and the original write sequence. It passed 2,716 cases with 2,688
boot calls and 2,128 live calls. In 790 cases the final code was 2003.
The separate game network comparison passed 472 startup cases, 400
interface projections and six offline ticks. These checks do not verify
physical cabinet initialization or a connected iPad session.

```text
python -B tools/verify_original_service_poll.py --game-root <root> --dependencies <dependencies> --executable <rboriginalgamenetwork> --report <new-json>
```
