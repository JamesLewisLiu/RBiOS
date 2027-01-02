# EA3 tracker routing, callbacks and timers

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
| Endpoint resolved | The local checks passed. The default discovery path sends no tracker request. A separately approved test session can authorize the next method. |

These checks cannot establish tracker reachability or a valid session.
By default only anonymous services.get uses the configured transport. See [test cabinet sessions](EA3_CABINET_SESSION.md) for the per-launch exception.
No configured URL leaves the client offline.

## Native bindings

Addresses refer to the supplied EA3 DLL. The tracker view borrows the
existing 344-byte record and the primary operation mask at +112.
The owner serializes all machine actions on the primary worker.

| Address | Recovered behavior |
| --- | --- |
| `1000DA40`, `1000D29C` | Use the XRPC workspace, option, registered binding, halt flag and service table before attempting a submission. The tracker always looks up its own published route. |
| `10029C10`, `10029A00` | Clear +208 through +223 at submission. Read time, limit, ecenable and eclimit from the pcbtracker method node into four consecutive words. |
| `1002A990` | Initial and renewal actions preserve the mask on rejection. An admitted operation clears mask bits `0xD80`. |
| `1002A9F0`, `100098C4` | Read option word 3 for the b, e and h branches. Both settings are exercised without changing the production configuration. |
| `1002B050` | Copy five result words to +224 through +240 before signaling bit `0x200`. The native owner consumes each received callback once. |
| `1002AA00`, `1002AE40`, `1002AA20` | Select initial or renewal failure handling. An initial -11 reports transport detail, -18 reports server status and other failures use 900 minus the result. A renewal considers status, the deadline at +176 and the remaining lifetime. An expired session reports 5000. |
| `1002ABC7`, `1002AD38` | Apply the callback lifetime, copy fields +208 and +216 to +300 and +320 and publish seconds at +304, +324 and +328. Clear +308 and +312. Reinsert the retry node at +248. |
| `1002AE90` | Event M compares the last update at +328 and the window at +332 and +336. It may change the deadline and the retry node without changing the timeout. |
| `1002ADE0`, `1002ADE4`, `1002AE10`, `1002AE60` | Keep the retry and timeout nodes distinct, with event words at +264 and +288. A timeout removes both and sets detail 6000. |

Manual refresh uses a native request flag on bit 29. A successful list
notice schedules renewal on bit 14. A failed notice goes through the
normal resume call. The worker releases the primary mutex for transport,
publishes a valid list and dispatches bit 15 through cD or gD. The group
then rechecks the tracker against the updated table. UI delivery runs
asynchronously on the main queue and ignores cancelled sessions.

## Property response

The operation receives a decoded AVS property tree. The shared envelope
reader checks for one expected method in a response and rejects nonzero
root or method status. A zero callback result without a valid method
cannot advance the machine. An authorized test session may deliver the response through the primary XRPC queue.

The original reader requests 16 bytes per attribute from AVS ordinal 158.
A missing value or a value longer than 15 bytes leaves the cleared word
unchanged. AVS ordinal 233 reads a decimal prefix with optional whitespace
and sign, stops at the first non-digit and wraps at 32 bits. Malformed
embedded NULs are rejected before publishing any of the four words.

## Callback clocks

The primary event loop owns a single tracker view for the lifetime of
its task. Only an admitted operation can receive a callback. Processing
consumes the callback. An empty record, a duplicate event and a callback
arriving after timeout cannot create a successful transition. Only the separately authorized test route may submit a tracker request.

The clock at +176 uses milliseconds. A result of zero selects the signed
lifetime at +240 in seconds. A zero lifetime selects 259,200 seconds. The
retry timer uses half the remaining lifetime with a 180,000 ms minimum.
The independent timeout at +272 uses the whole seconds of the current
clock plus +212. A zero interval clears +304 but retains a previous timeout
node. If both timers expire together the more recently inserted node wins.

Event M ignores a window starting within 60 seconds of the last update.
Before the start it schedules a retry at the start plus the current second
modulo half the window width, with a minimum divisor of 900 seconds. At or
after the start it uses the current second and a 900-second interval.
Arithmetic wraps at 32 bits before conversion to milliseconds.

## Verification

The host comparison uses isolated instruction fixtures from the supplied
images. It supplies submission outcomes, callback fields and clocks in memory.
It never contacts an endpoint or constructs a player identity.

```text
python -B tools/verify_ea3_tracker_events.py --game-root <root> --dependencies <dependencies> --executable <rbea3trackerevents> --report <new-json>
```

The 2,084 comparisons cover four callback copies, 180 admission outcomes,
24 timeouts, 72 cancellations, 90 initial failures, 378 renewal failures,
512 initial clocks, 512 renewal clocks, 192 rescheduling windows and
32 masked timer cases plus 88 property cases. The latter run the original
AVS XML reader and the EA3 attribute reader, then compare the four words
against native XML and binary property trees. The [primary event comparison](EA3_EVENT_LOOP.md) covers eight
startup sequences, 16,384 group combinations, 80 timer sequences and
204 share updates. The native integration test alternates HTTP 503 and
200, changes and removes the tracker endpoint, cancels refresh and throws
from a diagnostic observer. All requests in this test use an in-memory
discovery transport.

A separate native sequence carries one record through initial admission,
completion, renewal and timeout. Its clock checks include the retained
timeout and duplicate-event rejection. No actual server payload was used.
Live XRPC delivery, cabinet registration, card access,
authenticated sessions, real-device timing and later online calls remain
unverified.
