# EA3 tracker routing and failure handling

The build 255 device log showed an HTTP 200 response and 22 service items.
The next operation was pcbtracker.alive. That build rejected the operation
locally before sending any request. EA3 then reported 2003. The log proves
that the configured discovery endpoint responded. It does not establish
which tracker URL, if any, the returned service list contained.

## What the iPad reports

When a Service URL is configured, the startup log and Service URL panel
report the last service discovery and tracker decision separately.
[NETWORK CHECK](ORIGINAL_TEST_NETWORK.md) uses the primary EA3 worker to
repeat discovery. Its result also reaches Diagnostics and RBiOS.log.
The diagnostic callback supplies fixed text and counts. It omits returned
URLs, credentials and device identifiers.

| Observation | Meaning |
| --- | --- |
| Discovery fails | The latest request failed or the list could not be published. The new report clears the previous tracker decision. |
| The service list omitted pcbtracker | The published list lacks this service. |
| No resolved pcbtracker endpoint | The list advertises the name but EA3 has no usable resolved address. |
| Endpoint resolved | The local request checks passed. The client has no cabinet registration sender. No tracker request was sent. |

These checks cannot establish tracker reachability or a valid session.
Only the anonymous services.get operation uses the configured transport.
No configured URL leaves the client offline.

## Native bindings

Addresses refer to the supplied EA3 DLL. The tracker view borrows the
existing 344-byte record and the primary operation mask at +112.
The owner serializes all machine actions on the primary worker.

| Address | Recovered behavior |
| --- | --- |
| `1000DA40`, `1000D29C` | Use the XRPC workspace, option, registered binding, halt flag and service table before attempting a submission. The tracker always looks up its own published route. |
| `1002A990` | Initial and renewal actions preserve the mask on rejection. An admitted operation clears mask bits `0xD80`. |
| `1002A9F0`, `100098C4` | Read option word 3 for the b, e and h branches. Both settings are exercised without changing the production configuration. |
| `1002B050` | Copy five result words to +224 through +240 before signaling bit `0x200`. Native callback coverage is limited to negative replies. |
| `1002AA00`, `1002AE40`, `1002AA20` | Select initial or renewal failure handling. An initial -11 reports transport detail, -18 reports server status and other failures use 900 minus the result. A renewal considers status, the deadline at +176 and the remaining lifetime. An expired session reports 5000. |
| `1002ADE4`, `1002AE10`, `1002AE60` | Keep the retry and timeout nodes distinct, with event words at +264 and +288. A timeout removes both and sets detail 6000. |

Manual refresh uses a native request flag on bit 29. A successful list
notice schedules renewal on bit 14. A failed notice goes through the
normal resume call. The worker releases the primary mutex for transport,
publishes a valid list and dispatches bit 15 through cD or gD. The group
then rechecks the tracker against the updated table. UI delivery runs
asynchronously on the main queue and ignores cancelled sessions.

## Verification

The host comparison uses isolated instruction fixtures from the supplied
images. It passes submission outcomes and negative callback data in memory.
It never contacts an endpoint or constructs a player identity.

```text
python -B tools/verify_ea3_tracker_events.py --game-root <root> --dependencies <dependencies> --executable <rbea3trackerevents> --report <new-json>
```

The 708 comparisons cover four callback copies, 180 admission outcomes,
24 timeouts, 90 initial failures, 378 renewal failures and 32 masked timer
cases. The [primary event comparison](EA3_EVENT_LOOP.md) covers eight
startup sequences, 16,384 group combinations, 80 timer sequences and
204 share updates. The native integration test alternates HTTP 503 and
200, changes and removes the tracker endpoint, cancels refresh and throws
from a diagnostic observer. All requests in this test use an in-memory
discovery transport.

Successful tracker replies, live cabinet registration, card access,
authenticated sessions, real-device timing and later online calls remain
unverified. The negative callback and renewal paths are exercised with
fixtures until a sender and an authorized test session are available.
