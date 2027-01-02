# Game XRPC module ownership

The cabinet worker calls 1005C390 at state 22. Its game service initializer
calls 100A1B10 and then 1009F360 even if the EA3 boot code already describes
a service error. This path now owns its standalone client for the lifetime
of the game network. It makes no remote request.

## Local client and method registration

| Location | Native behavior |
| --- | --- |
| Game 10187C30, 1009F0A0 | Seven module owners in declaration order, 572 bytes each. The 256-byte service and module names begin at +4 and +260. All use client slot zero. |
| Game 1009F360, EA3 ordinal 2 at 1000C720 | The existing standalone client provides one worker, its synchronization objects and two 4 MiB buffers. The format comes from SHIFT_JIS. The client is distinct from the primary service worker and the photo uploader. |
| Game 10177790, 10178640, 10178390, 10177970, 101781C0, 10177670, 10177FD0 | Allocate the game method records in original order. Store names at +4. Native callback state and vectors replace process addresses. The player start poll uses method index 3 of the player module. |
| Game 1009EF30, EA3 ordinal 17 at 1000DB60 | Filter the method list with the fourth flag, append the 28-byte logical entries and a zero terminator. Publish only nonempty lists. The service route can differ from the module name. |
| Game 1009F300, EA3 ordinal 3 at 10015400 | Release the game-side method owners before joining the standalone client. The immutable EA3 registration tables remain valid until registry teardown. |

| Module | Service | Methods | Locally registered |
| --- | --- | ---: | ---: |
| services | services | 1 | 0 |
| cardmng | cardmng | 5 | 0 |
| info | local2 | 6 | 6 |
| player | local2 | 17 | 17 |
| lobby | lobby2 | 3 | 3 |
| shop | local2 | 3 | 3 |
| pcb | local2 | 5 | 5 |

The native registry holds its AVS mutex while adding the five tables.
Re-entry reuses identical tables. If allocation fails, the registry
removes the partial batch and retains the earlier system modules.
Registration installs metadata and idle method storage. Method-specific
payload preparation, response parsing and live handling still need
individual verification. No identifier, account, authorization, payment
or score is created by this step.

## Verification

```text
python -B tools/verify_original_game_xrpc.py --game-root <root> --dependencies <dependencies> --executable <rboriginalgamenetwork> --report <new-json>
```

The isolated comparison reads the hash-checked game module, identifies the
seven virtual constructors and runs the original table assembly with
controlled allocations. All 88 output rows matched. The comparison covers
the 40 names, sizes and flag sets, 34 registered entries and seven terminators.
The allocator, callback bodies, real calls and a live EA3 server are outside
this comparison.

[Mounted launcher verification](ORIGINAL_DEVICE_BOOT.md#mounted-service-check)
checks the worker token, buffer capacity, encoding, counts and cleanup.
A local 22-item response reaches error 2003. The same application then
accepts TEST, visits I/O and lamp check and returns through GAME MODE
to the network notice. The worker token stays unchanged and the log
reports game state 2 with EA3 boot phase 1 and code 2003. That result
does not establish online participation.
