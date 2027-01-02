# Test cabinet sessions

Ordinary Service URL saves and retries keep the existing anonymous
services.get behavior. No cabinet or card fields are copied from the
offline profile. Without a saved Service URL the launcher stays offline.

## Explicit test flow

After selecting a resource directory and saving a server, open Service
URL again. Cabinet test session is available only while the saved address
and the editor text match. The separate review screen shows the destination,
four empty secure fields, a warning for plain HTTP and an authorization
switch. Pressing Return only dismisses the keyboard. Confirmation starts
a fresh application session, scoped to that destination. Cancel and
background clear the form. Retry or stop ends the session. Fields and
permission are never written to the game folder or preferences.

Use only a test cabinet and server for which registration is authorized.
Plain HTTP exposes these fields to network observers. The remote server
may retain a record of registration. No account login, card submission,
score, payment, matching or battle operation is enabled by this form.

The app permits the tracker and read-only message requests only for the
approved scheme, host and port. Each operation uses the published service
path. An ending plus is replaced with the module name. A changed origin,
unresolved route, unapproved session or cancellation cannot authorize
the next call. The Apple transport refuses redirects, has no cookie or
credential store and uses the normal platform trust checks.

## Source map

| EA3 location | Native behavior |
| --- | --- |
| 1000D29C, 1000D910, 1000E640 | Check service option, binding, worker, halt and endpoint, reserve a call record, queue the operation and deliver completion on the primary task. |
| 10010890, 10029C10, 1002A990, 10029AE0 | Build the call attributes srcid, model and tag. pcbtracker.alive receives hardid, softid and accountid. Optional agree and ecflag come from tracker words +312 and +316. The method-local model pointer is null. |
| 1000F8C0, 1000ECC0, 1000EA00, 1000E920 | Require HTTP 200. A different valid HTTP status produces -11 and detail 2000 plus the status. Property failures, faults, status and expiry have separate callback fields. |
| 1002B050, 1002AA20 | Consume the [tracker reply](EA3_TRACKER_EVENTS.md) and signal the original bit 9 result. A successful machine notice schedules message.get. |
| 1002B1C0, 100273D0, 1002B5F0, 1002B240 | The primary message request omits the optional method model. Store the callback at +192 through +208. Mask 0xC0000 until completion. Commit the message bank only after validation. |
| 1002B4F0, 100094D0 | Retry at half the remaining lifetime with a three-minute minimum. The default lifetime is 1,800 seconds. A changed tracker callback window raises bit 11. |

The independent test transport uses AVS binary properties over HTTP or
HTTPS and uncompressed replies. It accepts a bounded subset of XML replies
as well. There is no automatic negotiation of other payload formats. The
Apple XML adapter accepts only the supported ASCII response vocabulary.
The message bank receives raw AVS byte strings. The native reader reserves
the inactive bank at publication time. The original reserves it before
submission. The services callback fallback is still missing.

The next method, facility.get, remains outside the current permission and
has no sender. Its admission failure follows the original failure notice
and can produce 2009. A valid tracker reply alone cannot establish an online
session.

## Verification boundaries

The native event-loop fixtures start at the typed sender boundary. They
supply in-memory responses without identifiers or sockets. They cover
HTTP failure, envelope fault, tracker denial, successful tracker followed
by a malformed message, complete message publication and refusal of a
different origin, including a changed URL on refresh. The status group
remains failed when a later operation is unavailable.

The sender's authorized wire path, server acceptance and real-device behavior
require observation with an explicitly provided test cabinet and permission.
No identity was generated or submitted to run the regression suite.
