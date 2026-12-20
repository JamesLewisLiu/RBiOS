# Secondary EA3 client workspaces

The [service-status owner](EA3_DIAGNOSTICS.md) is followed by `libavs-win32-ea3.dll:10015D40`. The original cabinet has no `client/nr_clients` override: the application retains its primary client and prepares **zero** secondary workspaces. Nonzero counts are tested separately. Allocating a slot does not attach a player, start a network session or grant access to a service.

## Source map

| EA3 address | Native behavior |
| --- | --- |
| `1000B121`..`1000B152`, `10015D40` | Read the validated image at +480, +484, +488 and +492. Narrow the client count and number of coin slots to bytes. Reserve `312 * count` high-end bytes when count is nonzero. Both child initializers run for zero as well. Register outer cleanup `10015CE0` only on return. |
| `1001DDC0` | Reserve `48 * count` bytes for the POS owners. Walk client IDs from one. In each record store the two workspace sizes at +4 and +16, their native bindings at +8 and +20, the mutex token at +36, the wrapped slot capacity at +43 and the slot binding at +44. The slot allocation requests `24 * uint8_t(nr_coinslot + 1)` bytes. |
| `1001B910`, `100196C0` | Reserve `60 * count` machine bytes and `4 * count` page references. Each reference resolves to an eight-byte binding table and two high-end `604 * pkglist.nr_entry` workspaces. Take the capacity from the resolved share map, not from a hard-coded cabinet value. |
| `10015CE0`, `1001B890`, `1001DCD0` | Release the machine arena first. Walk the page pairs and their binding tables forward, release the reference array, then walk the POS records forward, releasing slots, mutex, options and configuration. Release the two remaining arrays before service-status teardown. Partial initialization uses the same ownership rules. |

The native implementation uses indices for original four-byte references. A request outside the signed AVS heap range fails without converting it into a small allocation. The host and simulator startup tests include nonzero configurations and shutdown; only the mounted path establishes the selected cabinet's count.

## Verification

Run `python -B tools/verify_ea3_secondary.py --game-root <root> --dependencies <pefile-and-unicorn-directory> --executable <rbea3secondaryclients> --report <fresh-json>`. The harness compares the selected original instructions against native heap observations and mutex counts using 192 synthetic cases, 48 of which narrow to zero clients. It checks up to 24 simultaneous workspaces and includes wrapped slot capacities. Portable tests also cover unavailable mutexes, short heaps, signed capacity overflow, cancellation and invalid IDs. Original allocations and mutexes are isolated fixtures; there is no external I/O or client attachment. [Active EA3 processing](EA3_EVENT_LOOP.md) starts at the subsequent `1000C0E4` call.
