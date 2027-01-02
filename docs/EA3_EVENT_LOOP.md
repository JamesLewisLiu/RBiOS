# Primary EA3 dispatch and the offline boot return

With the supplied configuration the EA3 boot caller now returns to the native launcher. The launcher retires the temporary application and EA3 property documents and reaches `reflecbeat.dll:10168AA0` (`dll_entry_main`). The [game main owner](ORIGINAL_GAME_MAIN.md) continues from this call. The active EA3 status is a service error, not a working online session. This distinction matters: the EA3 boot function initializes the owners; its return does not confirm service discovery.

## What the selected branch does

1. The original primary task receives bit 28, schedules `services.get` on bit 12 and marks services pending. The worker dispatches the operation through the original machine program `aB`.
2. The offline service table cannot resolve the configured hostname. The admission routine allocates and frees its 440-byte call record and returns `-7` before request construction. No DNS request, connection or XRPC payload is sent. The disabled-service variant returns `-3`; a missing method returns `-4`.
3. Action `a` returns a negative result. The existing machine executes `B`, publishes notice 1 and raises bit 30. The group observes failure. This is driven by the service table and machine, not by a synthetic remote response. The status task subsequently publishes phase 1, code `2002` and detail zero. Its retry policy remains active until cancellation.
4. The caller installs two service watchers and fixes its outer cleanup stack with 18 entries. The runtime reports the AVS core finish (`bootComplete`), EA3 return (`ea3BootReturned`), XRPC admission (`serviceAdmission`) and service status separately. A nonempty resolved URL stops at the request encoder instead of inventing the same `-7` failure or pretending to receive data.

## Source map and ownership

All addresses are from the supplied 2.15.8 EA3 DLL except where noted. The code uses only native C++ objects and stack-safe bindings. The x86 comparisons run separately on a host with isolated inputs.

| Address | Recovered behavior |
| --- | --- |
| `1000C0E4`, `100256E0`, `10025600`, `100256B0` | Admit the 8,192-byte priority-2 task and bind +124 to its descriptor before registration. A duplicate must not steal the current event. Clear failed primary notices only and signal `10000000` except in group states 2 and 5. One primary is active. The [secondary workspaces](EA3_SECONDARY.md) are not a list of attached clients. |
| `1000C770`, `100469A0`, `10029760`, `100297A0` | Observe the current readiness mask plus the stop bit. Dispatch low bits first with the original per-machine column offsets. Insert equal deadlines newest first; when a timer expires, return ineligible bits to the event. On the no-address path no response timer is armed. |
| `10025790`, `100257B4` | Bits 28 and 30 evaluate the group; bit 29 does not. Check services before tracker, message, facility, optional PCB events and APS. Preserve pending notices and terminal states. A positive result from initial setup is not a positive status notice. |
| `100168C0`, `100168E0`, `10025F00`, `10016200`, `1000DA40`, `1000D29C`, `1000D840` | Use the existing service registry, client lock and private heap. Distinguish disabled, unknown, missing and unusable endpoints. Reject unresolved service addresses through the original negative action branch. The positive request builder at `1000D56D` remains open. |
| `1002BAC0`, `10025D10`, `10009640` | Commit the services notice at +36 and wake group evaluation. Read the resulting [status](EA3_DIAGNOSTICS.md) on the registered AVS owner, not by calling an AVS mutex from UIKit. |
| `1000C150`, `10011660`, `1000C2A0`, `100115A0` | Watch `ntp` then `avs_share`, and unwatch in reverse order. Use the existing finite notifier pool. The caller does not make pool exhaustion fatal; the status reports the actual count. |
| AVS `10012060`, EA3 `10029480`..`100296D0` | Publish the NTP address and port (zero becomes 123) without adjusting the clock. Apply supported share query fields in order, updating the package worker policy and preserving previous changes on a later malformed field. Cache discard remains read-only and is reported as a declined operation. |
| `1000B185`, `1000C364` | Copy the completed cleanup stack into the private heap. Stop and join the event task before disposing of its XRPC dependency. Interrupt cancellation without reporting successful game completion. |
| Launcher `avs/ea3.cpp`, `launcher/launcher.cpp`, `avs/game.cpp` | The inspected launcher releases temporary boot properties before the later game call. The iPad adapter does not run Windows loader hooks, API servers or optional overlay modules. The native entry boundary is `reflecbeat.dll:10168AA0`. |

## Verification and open branches

Run `python -B tools/verify_ea3_event_loop.py --game-root <root> --dependencies <pefile-and-unicorn-directory> --executable <rbea3eventloop> --report <fresh-json>`. The two hash-checked images run in isolated memory. The primary task comparisons use original constructors, registration, table lookup, service action and notification code, with synthetic task scheduling, resource operations, wait delivery and clocks. The oracle supplies a stop event only after pending events are exhausted and stops if a positive request would be queued.

- Eight startup sequences compare the admission result, group and machine state, notices and event order across service, PCB-event and method-registration flags. Native tests repeat the failed request and check duplicate-task protection, cancellation and a resolved URL.
- 16,384 group combinations compare notice updates, group state and next event. Eighty 32-operation timer sequences check insertion/removal and expiry masks. The expiry mask split is calculated in the fixture; it does not measure wall-clock precision.
- 204 synthetic share updates compare the resulting 216-byte image, incremental callback updates, product limits and discard requests. The selected launch receives neither notifier payload.

The native launcher waits for the initial local decision before publishing
diagnostics. The original worker can overlap later boot calls. For a saved
Service URL, [configured discovery](EA3_CONFIGURED_DISCOVERY.md) handles
the anonymous request and [tracker routing](EA3_TRACKER_EVENTS.md) handles
the next local decision. The comparisons above cover the offline branch.
Live registration, an attached secondary unit and remote diagnostics remain
unverified.

## Primary XRPC queue and replies

The primary client submits admitted operations to the existing XRPC
worker. EA3 1000D29C reserves 440 bytes per call. The native FIFO replaces
the queue links at +24 and +380 used by 1000D910. Event 1 wakes 1000E640
to detach a batch. The transport and completion callbacks execute outside
the AVS service mutex. The event owner waits for bit 15 instead of doing
a synchronous HTTP operation. Shutdown stops the producer and drains the
outstanding calls before releasing its captured state.

The in-memory transport checks its actual AVS task descriptor. The host
also stalls an admitted operation, checks the live private heap lease,
coalesces a second refresh, cancels and checks cleanup. This sequence
passed 40 consecutive event-loop runs.

The common response reader checks fault at the envelope and method
levels before method status and expiry. A nonzero fault returns -17,
a rejected method returns -18, and an unusable envelope returns -10.
This prevents a faulted HTTP 200 response from replacing a valid list.
The isolated comparison against 1000ECC0, 1000EA00 and 1000E920 covers
177 XML fixtures with two binary encodings. Of the 354 comparisons, 228
follow the original values. The other 126 verify deliberate bounds and
structure checks. The native path requires one expected method, rejects
nonzero root status, embedded NULs and malformed or overflowing numeric
fields. The original can accept some of those inputs.

The message reader at 10029E90 visits direct items in order. It reads
name, start and end into 32-byte fields and preserves the optional data
bytes. Relative times use the original wrapping second count. A failed
read leaves the active message bank unchanged. The isolated AVS and EA3
comparison exercised 32 sequences, 89 updates, 73 publications and 16
aborts. The reader alone does not initiate a message request.

```text
python -B tools/verify_ea3_response.py --game-root <root> --dependencies <dependencies> --executable <rbea3response> --report <new-json>
python -B tools/verify_ea3_message_reader.py --game-root <root> --dependencies <dependencies> --executable <rbea3servicelist>
```
