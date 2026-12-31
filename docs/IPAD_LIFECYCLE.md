# iPad game lifecycle

The live Apple adapters share an audio state for each launch. The main thread owns
UIKit and the input lease. The game thread remains the only owner of the original
loop. An audio queue serializes Apple session calls and closes the engine before
its source node is detached.

## Frame and input behavior

- The original CApp input slot at `10169D00` still consumes one sample per
  admitted frame. The display checks activity at the event pump, before acquiring
  a drawable and before submitting it. The first clear can wait before application
  binding. The game owner can still accept cancellation while paused.
- Resigning active detaches the input surface, clears UIKit touch identities and
  dismisses the cabinet panel. Closing a panel cancels queued button transitions.
  If the last sample held keys, the next sample releases them before consuming
  new edges. Fresh contacts and an authorized in-memory card request have
  independent lifetimes. The panel shows the most recent sampled press and poll
  number without reading the next input sample.
- While a session is interrupted, the render callback returns silence without
  consuming any stream samples. An interruption that ends during inactivity
  cannot restart the engine early. An active interruption ending without
  automatic resume or a failed engine restart leads to a visible Retry action.
  Retry starts a new launch. An ordinary successful resume keeps the current run.
- A failure after the first published error wait at `100EAC8B` reaches the
  diagnostics view and session log after cleanup. Cancellation invalidates
  pending reports from the old run. Startup failures before publication still
  use the synchronous startup result. The AVS service clock continues independently.

## Verification

Host fixtures exercise a held TEST, COIN and direction across suspension,
a discarded pending SERVICE, a fresh contact and a short press between panel
refreshes. The launcher fixture injects a display failure after publication,
checks one notification and verifies cleanup even if the observer throws.

The iPad simulator suite covers panel detach, input cancellation, early and
overlapping interruptions, suspended renders, manual audio isolation and the
Metal display waiting for a fresh engine state. These fixtures control the
events and audio status. They cannot measure real iPad speaker latency.

For physical verification, open the right-edge controls at the cabinet check.
Tap SERVICE briefly and check Last press. Hold TEST while opening Control Center.
The panel should close. Return, reopen the panel and verify that Keys reads 00
until another press. Repeat while locking the screen, then use Retry after an
interruption. Check for a fresh poll count and no stale warning. Keep the build
and Git fields with any log report. No physical I/O, security device, card or
online service availability is implied by these tests.
