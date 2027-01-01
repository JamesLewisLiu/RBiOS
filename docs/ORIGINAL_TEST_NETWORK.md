# Network settings children and the iPad interface

## Reading a connection report

The Service URL panel and the beginning of Diagnostics show independent
observations from the last startup.

| Observation | Meaning |
| --- | --- |
| Discovery | The HTTP result and validated service list from services.get. The initial bootstrap entry is separate from the returned count. |
| Local IPv4 | The game initializer received an eligible address and network fields. The socket pair remains local. |
| EA3 | Actual status from the service worker. A separate flag identifies an unimplemented local tracker submission. |

A configured iPad on build 255 returned 22 services, then reached the
unbound pcbtracker.alive action. The primary worker declined the request
before submission. The tracker error mapped to 2003. EA3 ordinal 15
returned 2 and the service notice at 100C66B0 continued waiting. A
successful HTTP result cannot establish an authenticated cabinet session
or a successful keepalive. The native status display checks the actual
worker flag instead of attributing every 2003 to the same cause.
[Tracker diagnostics](EA3_TRACKER_EVENTS.md) now repeat the local checks
after each successful discovery and report the latest result to UIKit.

## Adapter and local sockets

On a configured launch, the Apple bridge reads one active Wi-Fi or wired
IPv4 interface and netmask. A numeric service on the same subnet gets
priority, then en0. Loopback, point-to-point, multicast, link-local and
invalid masks are excluded. Without a Service URL there is no device
enumeration. No hardware identifier, DNS, domain, gateway or DHCP value
is synthesized. The interface contents stay out of the shared startup log.

AVS 10026150 through 100261BD populate the 28-byte record. Offset +8
contains the local IP. Offset +16 contains the mask. Offset +12 contains
the directed broadcast, computed as IP OR the complement of the mask.
1003AB50 and 1003ACC0 project these fields as selectors 0, 3 and 2.
The earlier adapter named the last two results in reverse. Scene 49
refreshes its local snapshot at most once per second using selector 10.

The gameplay driver keeps its original loopback-only socket restriction.
1007DC80 can now finish with a local pair and a selected interface.
The tick accepts either a complete pair or no pair and rejects active
peer queues. When a pair is bound, a broadcast heartbeat is withheld.
When no pair exists, the original invalid-descriptor result remains.
Neither branch grants matching, login or player access.

## NETWORK CHECK, scene 49

| Location | Native behavior |
| --- | --- |
| 1036C684, 10002FE0, 100D49A0 | Layer 4, 548-byte owner, tag 10291284, thirteen 32-byte display slots starting at +128 |
| 100D5530, 100A0C80 | Link the 72-byte callback at +544 and snapshot router, center and server baselines. Request one anonymous service refresh when configured. |
| 100D52D0, 100D4D30, 100D4C20 | Sample fields and maintain address, keepalive and participation channels separately. |
| 100A0B80, 100A0A60 | Accumulate wrapping counter deltas at a changed second when all three peers exist. Preserve signed display of percentage bytes. |
| 100D5320, 100D5070 | Draw 17 original rows and style-7 animated links. Omit the participation row in region setting 3. |
| 100D4CB0, 100D4990, 100D4D00 | SERVICE or a fresh unclaimed contact queues an exit. The next update requests the pop and draws once before retirement. |

The keepalive owner has no active raw probe transport. Counters may stay at
zero and link status may read UNKNOWN. Participation reads the actual EA3
state. HTTP discovery is never counted as an echo reply.

## SHOP NAME SETTING, scene 50

The 10003070 factory creates a 1,000-byte owner with tag 10291484.
100D3A70 links the callback at +996. The 25-byte edit buffer belongs to
the network parent. 100D3400 and 100D3650 select categories and cells,
100D2E40 and 100D2F00 edit two-byte CP932 slots and 100D3370 retains
the timed empty-name warning. 100D3140, 100D37C0 and 100D3000 draw the
category, character page and twelve name slots. 100D4030 restores the
parent's selection and draft. Only a later confirmed save in scene 48
can replace rb_net.xml under the existing first-backup policy.

## Verification

- The isolated scene 49 comparison covers 43 cases, 249 snapshots and
  10,611 labels. Synthetic counters and adapter values exercise valid,
  missing and wrapping inputs, participation and both exit methods.
- The scene 50 comparison checks 611 snapshots, 95,348 labels, 3,073
  sprites, 50 selectable character pages, 3,301 cells and six returns.
- The game network comparison covers 400 selector cases and 472 startup
  cases. The local driver test retains a real loopback pair over 120
  ticks and verifies release without peer traffic.
- The mounted guest route visits 48, 50, 48, 49, 48, 49, 48 and 38.
  It checks both exits, two refresh requests and discard without a write.
  Captures use a synthetic documentation address. They do not measure
  iPad Wi-Fi, cabinet authorization or a real multiplayer session.
