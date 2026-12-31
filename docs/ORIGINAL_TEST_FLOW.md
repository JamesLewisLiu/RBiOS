# Process mail and the TEST parent

[Scene 63](ORIGINAL_TEST_SOUND.md) extends the mounted surface route with sound adjustment, a discard choice and return to the existing TEST parent.

The game now uses one dispatcher for `CBootScene` (0), `CTestModeFlow` (3) and [the main TEST page](ORIGINAL_TEST_MAIN.md) (38). `OriginalGameMain::runBootFrames` passes the same cabinet frame to this dispatcher and submits its output to BM2D and the existing Metal surface. Registration does not initialize either TEST owner. The only application root is process 0. The supplied offline configuration reaches [device error 2](ORIGINAL_DEVICE_BOOT.md) with native iPad input and no security service, or error 1 without an input provider. Neither admits TEST. The [mounted surface route](ORIGINAL_CABINET_INPUT.md#surface-navigation-in-test) independently checks admission from a service notice and GAME MODE return.

## Dispatcher and transfer records

| Original | Native behavior |
| --- | --- |
| `1006A1A0`, `100695A0`, `100697E0` | Find the factory in the module table, reject an active duplicate, allocate the scene and its sequence, bind the native services and fill the first free layer slot. Slots start at state 1 with flags 3. A missing registration returns false. A registered but unimplemented factory raises an error with its ID instead of reporting a transition. |
| `10069CB0`, `100699F0` | Visit eight layers of sixteen slots in ascending order. Publish ID, layer, state and the current mail recipient, including for suspended owners. State 1 initializes and can update on that same tick. Flag bits 0 and 1 control update and draw independently. The sequence's visibility byte also gates virtual +64. |
| `10069920`, `1006A340` | After drawing, change states 1 and 4 to 2, then drain the actual outgoing queue. A child admitted now does not initialize until the next update. |
| `100687D0`, `10068BF0`, `100688E0`, `10068A30`, `10068800` | Use two separate 16-entry arrays of `(command, target, value)` at a 12-byte stride. Offset +4 equal to `7FFFFFFF` means empty. Reject command zero and sentinel targets on append. Remove the first or first matching entry, compact later rows, then clear the tail. Full queues reject the post without rolling back earlier posts. |
| `1006A340` cases 1-5 | Forward to incoming, admit, retire and purge both queues for the ID, suspend (state 3, both bits cleared), or resume a suspended owner (state 4, both bits set). No mailbox swap. |
| Cases 6-10, `10069FC0`, `1006A150` | Enable update, enable draw, disable update, disable draw, or retire the entire active set and clear both queues. Case 10 precedes target filtering; other commands ignore the three reserved IDs. Normal retirement calls virtual +4 before detaching the record and destroying the owner. Native interruption releases resources without pretending a normal exit was requested. |
| `10068350`, `10068250`, `10068190`, `100680C0` | Replace, push, pop or unwind. The sequence is 20 bytes: tag, visibility, parent, child, previous. The transfer at `10371FB4` is a shared six-word record: tag, argument, mode, parent or target, child, previous. The token in each message refers to this single record, not to a captured copy or a native address. |
| `100684A0`, `10068000`, `10067FA0` | On initialization, modes 1 and 2 supply sequence links. A resume needs state 4 **and** addressed mail. Mode 3 clears the child link and passes the result; mode 4 propagates without the normal step. Normal updates drain remaining mail for their recipient. |

## TEST lifecycle

`10001400` constructs the 56-byte parent with vtable identity `1028CE34`. `100EBD60` first resets the pre-play session. A pending player account is not silently discarded. `10090650` calls virtual +40 on **25** of the 33 game-data owners in the original order. It does not call the cold initializer loop or reload cabinet settings. Item and announcement arrays are reused. Stage timestamps use AVS clock 1; `100A7320` and `100B0BF0` apply the default item records and the 66-row table at `1024F778`. Each timestamp uses a fresh clock read, including the second write when equipping an item. The local offline network reset at `1007C100` preserves unrelated sockets, endpoints and heartbeat state. A live connection release remains unsupported.

`100EBCC0` sets the render owner's +736 color to opaque black, initializes timing mode 20 and clears four words at +744 through +756 on return to `100EBD60`. The parent's +64 (`1006ABE0`) is empty. BM2D submits an explicit clear-only frame for such passes; Metal does not allocate a zero-length glyph buffer or draw placeholder content. `100EBC50` restores the white clear value on normal exit. Optional secondary display, active effects, an existing login and a resident reload requested by later TEST pages are not part of this offline path.

The controller at `1006ABF0` uses phase +44, child +48 and argument +52. The first update advances to phase 1. The second calls `1006AC90` -> `100EBBE0`, selects 38 and posts suspend 3, admit 38 and send to 38. A normal menu exit posts retire 38, resume 3 and send to 3. On the next update `100EBBB0` selects the sentinel for a zero result from 38. A nonzero result overrides this choice. Child 67 would normally select 38 again; this decision was tested without running 67. The isolated root retires when it has no parent. This is **not** a verified return to the attract loop.

## Evidence

- `rboriginaltestflow` exercises the normal lifecycle, queue compaction, partial posting, flag changes, failure and interruption, an unbound touch calibration child, and cleanup. The test-only `ProcessRig` admits 3 directly into an isolated dispatcher, without launching a game, simulating USB success or exposing a Release entry switch.
- `tools/verify_original_test_flow.py --game-root <root> --dependencies <dependencies> --executable <rboriginaltestflow> --report <fresh-json>` runs original factories, wrappers, sequence transitions, router, parent and main-page callbacks in isolated memory. It controls the service, allocator, file and draw boundaries. The comparisons cover 32 lifetimes, all four regions, 288 frames (192 page draws), 16 event-mode exits, 256 queue batches with 3,074 post attempts, 80 parent decisions and 816 transition cases. Checks include both complete mailboxes, slot and sequence state, parent fields, menu selection, callback counts and render fields. An additional 60 nested lifetimes exercise [SCREEN and COLOR CHECK](ORIGINAL_TEST_DISPLAY.md). Another 48 lifetimes cover the [I/O menu and its input/output children](ORIGINAL_TEST_IO.md). Four more lifetimes run the [lamp sequence](ORIGINAL_TEST_LAMP.md). The read-only mounted integration submits 98 native frames including six clear-only passes, 244 sprites and 99,600 glyph vertices. All 24 monitored configuration files remained unchanged.
- `verify_original_game_data.py` compares every allocation and normalized reference after each of two successive pre-play resets in each of 12 cases. It checks the 25 callbacks and 47 clock reads per reset. `verify_original_game_network.py` runs the local reset during the offline polling trace. Neither comparison establishes behavior with an active player or peer.
- `RBLauncherTests.testTestFlowOnMetal` uses generated fixtures and checks the actual offscreen target, including blank frames and the selected last row before exit. The production launcher test independently requires zero TEST activations and no TEST setting write on USB error 1.

The upstream activation path, remaining TEST subpages, device lifecycle and real server operations still require verification.

## Application parent admission

The isolated `p62-app-admission.txt` trace and `official-p62-app-owners.json`
map factory `10001380` to a 64-byte layer-4 owner with tag `10290774`.
`100EDBE0` posts five kind-2 messages between startup service calls.
The dispatcher admits IDs 70 through 74 at frame completion. Their factories
are `100035D0`, `100036D0`, `10003610`, `10003650` and `10003690`.
The last invokes `10056060` and sets byte 89. No upload is initiated.
`100EDA60` queues removal in reverse order.

`OriginalProcessesTests` checks admission order, layer assignment, sizes and
the first two updates of offset 56. The third update in `100ED970` selects
a child on the third tick and copies its ID to offsets 44, 48 and 52. The native
counter now preserves the observed 0 -> 1 -> 2 -> 3 progression. The application bindings now use the AVS clock, live cabinet data, native
sound owner, local POS events and actual selection callbacks. All five
auxiliary owners now have bindings for the offline guest route.
Photo capture and remote transfers remain open. The isolated admission fixture can record
those callbacks without changing the Release branch.

## Application clock and coin gate

100837F0 prepares the auxiliary owner before touch and device creation.
1005D060 calls 1005CF00, zeroing the pending coin data and requesting
/coin/reset. After all five auxiliary requests, 100EDBE0 sets the shop
watch active, configures the sound pairs and clears the scene to white.
The initial timestamp uses AVS selector 1. The TEST request and enable
flags become false and true respectively.

100A7040 and 100A6EE0 read wall time from AVS selector 0. Cabinet +56
is the UTC offset in seconds, +44 is the closing minute and +40 enables
the watch only at 1. A negative local difference adds one day. The
exact closing minute at second zero is already closed. 100A6E70 treats
the difference as signed after the original 32-bit subtraction. The
three inclusive thresholds are 1800, 600 and 0 seconds.

1005D160 posts slot and SERVICE pulses, accumulates pending cues at
coin +8 and computes the converted amount and remainder at +28 and +32.
101695D0 admits a new SERVICE press after that update. 100A6FD0 closes
the logical gate at states 2 and 3 unless TEST owns the devices.
The driver blocker byte is independent of the converted amount.
1005BE60 and 1005BDD0 perform the TEST entry and return changes.

The 100ED7F0 entry dispatcher handles the original cases 1, 3, 4, 28,
31, 32 and 38. The card-out branch reads account flags +22, +23 and
+28 before 100A0660. The local POS provider only acts on rules present
in its configuration. No external payment, authentication or result is
generated. The physical coin mechanism, optional session owner, alternate
music data and unrelated live server transitions are not verified.

Run `tools/verify_original_operating_hours.py <root> <process-test-executable>`.
The offline verifier compares 5,460 frames with the supplied PE, including
all thirteen conversion settings, midnight, exact close, offsets, wrapped
clocks, TEST inhibition, SERVICE delay and overlapping coin cues. The
mounted application test uses the production prepare, configure and
entry callbacks with controlled clock, status and event providers.

## Screen fade process 72

The layer-6 factory `10003610` creates a 40-byte process with vtable
`1028D4D0`. The dispatcher keeps the 116-byte controller separate and leaves
scene mail and current-scene identity unchanged. Initialization at `1016AB80`
uses `10077340`, `100778D0` and `100776B0` to bind eleven package-2
`switch_00` movies before layer creation with arguments 10 and 3.

Update at `1016AB00` dispatches through `10008D60`. On the first tick
`10077040` calls `10029810` for each movie before the counters at offsets
32 and 36 advance. Draw at `1016AAF0` uses the ready gate in `10077220`.
The dispatcher fixture covers idle mode 8 with a recording layer.
The BM2D provider mounts the group-4 archive independently of the cold
resident groups. It shares immutable movie data across eleven playheads.
The guest exit exercises mode 5 and slot 7 as described below. Other
transition modes and comparison against device captures remain open.

## Auxiliary callback evidence

Process 70 initialization at `101681F0` sets the global credit mode to 2 and
marks owner offset 40 active. Its update callback is a null operation. Its draw
callback enters `101683C0` only when the global mode and availability flags permit
it, then formats EVENT MODE, FREE PLAY or CREDIT text through the original text
renderer. The offline application binds this path using slot-one values.
See [credit display](#credit-display). Process 71 initialization calls
`10166570`, which creates the original
menu graph and background object. Its update and draw callbacks forward to two
global graphic objects. The native BM2D bindings now supply both owners.
See [process 71 playback](#process-71-playback).

## Process 71 playback

10166620 and 10166570 bind one persistent CMenuBar and CMenuBG2.
The dispatcher admits 71 at layer 6. 10166390 advances the owners after
the foreground scene and 10166360 submits their state. The compositor
places the background before the scene, then the upper and lower bar
and timer before cabinet text and the switch. The texture handles use
a separate cache so release of a group-9 scene cannot evict the menu.
The dispatcher retires the owners on ordinary and interrupted teardown.

10167EC0 uses resident row 6. Two placements on menu attach menu_up
and menu_under. The timer follows menu_up/timer. Visibility, transforms
and opacity are sampled on the active parent frame, including the out
sequence at frame 60. 101675A0 loads background row 3 in the guest
fixture. Mode 5 hides it. Mode 0 starts bg above the white backing
rectangle. The graphics binding accepts the other two original group-3
rows, but this fixture does not exercise them.

10167970 reads the 25 six-word rows at 10286508. The title and round
textures come from 1036C3E4 and 1036C414. 100AF850 uses the live stage
index, cabinet allowance and premium flag. Immediate entry and the
delayed out transition share the same movie instances. 100B91B0
selects row 20 for the versus scene. 100B9326 hides the bar on exit.
Result playback binds row 6 and 100BE020 requests row 0 on card-out.

The managed timer advances once in the layer-6 pass. 1013A1E0 sets the
initial seconds, with 99 seconds for event mode. 1013A3F0 decrements
before 1013A450 binds the two digits. Sound command 0x5D90 is requested
only on enabled whole-second crossings from ten down to one. The
fixture also checks the one-time first-play override and the independent
local timers used by isolated tests without an application process.

Run `tools/verify_original_menu_bar.py <root> <resident-test-executable>`
with the offline PE dependencies. It checks all 25 menu records, five
round keys and 2,000 timer cases against the supplied image. The mounted
three-stage runs observed 2,037 visible bar frames and 314 single-step
timer changes. Their row order was 0, 1, 2, 20, 0, 6, 2, 20, 0, 6,
2, 20, 0, 6, 0. The captures use the host sprite and glyph recorder.
Physical device output, scene-specific priority interactions outside this
route and online transitions are still unverified.

## Photo window process 73

10165DC0 calls 10165D20 to create the 196-byte CPhotoWindow with
vtable 1028D6DC. The inherited list at +28 and vector proxies at +60,
+84 and +108 have their own native lifetimes. The embedded callback
at +132 uses 10008D60. Layer 11, the initial empty message and the
10165E40 handler come from 101662D0 and 10165FB0.

The result entry calls 10166170. The phase flag at +196, account
flag at +24 and region zero gate initialization. The allowance is read
from player info +224. The ready callback independently checks phase
+208. A request consumes one press and starts a 30-tick cooldown.
TEST hides the component. Result exit schedules the disabled state.

10165DD0 changes the message key every 20 ticks and returns to ready
after the callback at age 600. Only an explicit completion selects
101661D0, plays slot 19 and holds the confirmation through age 120.
10166270 supplies the original style-6 text coordinates (990,1262).
The horizontal coordinate is outside the 768-pixel viewport. This
binding preserves the observed command. Actual visibility during
photo capture is unverified.

Run `tools/verify_original_photo_window.py <root> <process-test-executable>`.
It compares 1,356 updates with isolated original routines, including
disabled and guest paths, allowance checks, cooldown, the one-frame
request flag, callbacks, message keys, sound calls and timeout. Save
outcomes are controlled inputs only in this comparator. The mounted
guest route runs the actual process 73 for more than 18,000 ticks and
does not request capture. This does not test a signed-in user, JPEG
encoding, a server transaction or final on-device presentation.

## Photo service process 74

10056660 initializes the sequence at +40 of the 128-byte owner. The
idle callback is 10056630. Its clock advances with 1000DEC0. The
application now creates a separate XRPC client and the service worker
through the same AVS descriptors, event pool, task table and heaps as
the other services. See [photo service lifecycle](ORIGINAL_PHOTO_SERVICE.md).

The three-stage host fixture records registration and holds discovery
unavailable. It asserts both task tokens and the live service wait
while the guest passes through all three stages. Ordinary dispatcher
shutdown returns both tasks, standard-heap leases and transport work.
An original capture request is reported as unavailable until frame
capture, encoding and a real provider are connected.

## Credit display

101681F0 initializes process 70 in hidden mode 2. Attract mode selects
0 and TEST selects 2. The normal 10168560 draw runs 101683C0. The
cabinet event flag takes precedence over free play. In normal operation,
EA3 POS selectors 2 and 1 supply credits and unconverted pulses. The
display clamps credits to 0 through 99. 100AF300 selects the required
coin denominator for the cabinet setting. 10183AE0 initializes the
white style-5 text at (754,1340), using right alignment and layer 8.

The composer tracks the first overlay vertex. When another movie
covers the scene captions, the credit quads use the original font atlas
above that movie and below the switch. This leaves the result and
game-over text ordering intact. The offline EACOIN path emits no paid
balance. Live wallet and uploader capture states remain unverified.

Run `tools/verify_original_credit_display.py <root> <process-test-executable>`
to compare the offline 10168560 path with controlled POS inputs.
The test covers 3,360 credit cases, including negative query replies,
the credit clamp, all conversion settings and hidden modes. The mounted
fixture checks the atlas output, positions and separate TEST presentation.

## Application child return

The dispatcher posts child removal, parent resume and addressed mail through
`10068190`. Frame completion drains the queue. On the following update,
`100ED970` resolves a zero result through the native 100ED610 selector and restores
offset 52 for the previous-scene sentinel. An explicit target runs entry
handling before the end check. The common push path updates history without
restarting the three-tick startup delay. The end sentinel uses `100680C0`.

At `100ED4F0`, route 12 takes priority over the one-shot startup TEST
request. Mode 3 requires cabinet offset 248 to equal 1 for scene 28.
That scene also requires state 6 at owner offset 4 and the enable byte.
The immediate at `100ED54E` selects scene 4 otherwise.

The host fixture enters process 3 through the startup TEST request with recording services.
It exercises a zero return with a pending TEST request, admission of process 3,
TEST data and network resets, then an explicit end return. The selector checks
the request and enable bytes before inspecting the previous scene. TEST cleanup
precedes the route-12 and route-28 checks. Scene 22 uses the signed session
count and calls the preparation hook before returning 27. The main owner
sets byte 60 on initial selection of 28. Live session inputs remain integration work.
Retirement at frame completion releases 74 through 70 in reverse order,
including the dedicated fade destructor. Interrupted stop remains separate.
The fixture does not verify production scene selection, graphics, or uploads.
## Default flow 4

The original table at 1036C438 identifies layer 4 and factory 10001580.
The 56-byte scene uses vtable 1028CF54. Initialization at 100EBA60
clears two counters, resets data, sets the flags at 10A74364 and applies
cabinet volume in the range 0 through 10. The sound binding represents
the volume and enable operations together. Exit at 100EBA40 disables it.

1006ABF0 advances offset 44 once before 1006AC90 requests a child.
100EB740 selects 20 on the first gate, 16 for a positive /coin/start
outside event and free play, and 13 otherwise. 100EB9E0 reapplies sound
for 13. 100EB4F0 maps returns through the nine entries at 100EB544.
The draw slot is 1006ABE0. The mounted guest test uses the same session,
continuation and sound bindings as the application. On every entry,
10090650 resets 25 owners and 10091180 resets the continuation record.
The cabinet value at +200 controls the [attract mix](ORIGINAL_SYSTEM_SOUND.md#attract-mix).

### Attract service selection

EA3 ordinal 15 dispatches 1000A8C0 to 1000A8D8. Read the current
service worker publication and machine presence. A missing event
machine returns -1. Initial checking returns 0. With a boot error,
2015 and 2017 return 1 and other codes return 2. A successful boot uses
the live phase when APS is present and the phase differs from 3.
Otherwise, event machine bytes 344 and 345 select 2 or 3.

100A5DF0 and 100A5E60 short-circuit on the route flag, machine state
and codes 2014 or 2015. 100A5E60 also checks mode 3 and the region-2
exception. The zeroed owner fields reflect the initial 10187BC0 state.
Later online changes to the owner are not verified. 100EB740 consults
the local POS rule only when the notice test fails.

Run `tools/verify_original_attract.py <root> <process-test-executable>`.
The verifier runs the local EA3 and game images with controlled status,
lock and POS providers. It compares 2,208 cases including query counts.
The mounted Japanese guest fixture injects EA3 status 2 and observes
target 20 before and after the battle. No external requests are made.

### Network notice scene 20

The Japanese offline path enters process 20 through 100EB740 when
EA3 status is 2. The 100034D0 factory and 100033E0 constructor produce
a 240-byte owner with vtable 1028D42C. 100C6910 stops audio, selects
display mode 20, restores a black clear, disables the switch movie and
closes the logical coin gate. The two progress primitives at +100 and
+132 use the BM2D owner. No physical coin-blocker result is supplied.

100C68E0 advances the loader, progress counter and callback beginning at
+168. Method 100C66B0 polls service status and returns to the attract
parent on 3. A machine error instead queues 100C66A0 on the next tick.
100C6770 selects the waiting panel or dispatches 100F4EA0. Both layers
use the 150-tick opacity cycle. The game tables supply rows 7 through
25, both languages, extra instructions and the two sets of positions.
The panel and the progress primitive share the same floating opacity.
The offline test has no active download progress. Physical output and
the full online overlay still require verification.

On normal detach 100C6850 restores the clear color, releases the
progress layers and joins the task. The original base scene TEST
check at 1006AB68 reads a translated driver press only after phase 3
is reached and the application gate is enabled. The mounted test
exercises the disabled key, a held key, release and re-press. The
mailbox unwinds 20 and 4, resumes 2 and admits 3 followed by 38.
The fixture uses read-only bookkeeping and an unavailable coin service.
The normal recovery case admits 13. Both routes use controlled status
changes, not a real server session.

Run `tools/verify_original_notice.py <root> <resident-test-executable>`.
The verifier replays the observed frame numbers because task admission
is asynchronous. It compares the original member methods, pending
targets, counters, selected row and both opacity values across a full
cycle on both paths. The harness intercepts external providers and
does not claim pixel parity.

## Network data update scene 13

Factory 10001310 and constructor 10001250 allocate 0x1098 bytes on layer 4
with vtable 1028CDB4. The dispatcher test verifies admission from flow 4,
the cleared 4096-byte workspace, parent link, callback tag and disabled
sequence drawing. Initialization 100EA210 binds 100EA100 and clears
10A57F53. Only the drawing gate of 1006A860 is represented.

The callback pass at 100EA490 runs 1000DEC0 before the base step.
100EA100 starts a 40-tick render transition when the existing duration is
nonzero. A busy owner waits through counter 180 and queues 100E9290 on
181. Otherwise the next state compares unsigned elapsed seconds against
7200. A recent update queues a pop and an expired one queues 100E9DC0.
The dispatcher applies both requests on the following tick.

Host fixtures cover 7199 and 7200 seconds, the busy timeout and TEST
restoration on retirement. The fixture uses a native AVS task pool and an isolated exit hook.

### Base scene worker and progress text

1006A990 requests stack size 4096 and priority 1. The 1006A8E0 worker
calls the empty 1006A760 slot and publishes completion. The native owner
samples an atomic completion flag during update, keeps the descriptor at
offset 68, and joins before releasing scene storage. Admission failure
leaves phase zero eligible to retry. The first phase-3 tick enables drawing.

100EA2C0 uses the active callback to select one of ten progress steps.
The label at (22, 50) advances its dots every 70 draws and resets at 280.
The pop callback selects the finished label. Both labels select style 3
at 100EA32A. Initializer 10184E40 loads 1.0 from 102924D4 for all four
components of 1247C4E0 via 10024940. The native font composer looks up
each label independently. Mixed-style tests check glyph widths, advances
and the next default label's atlas coordinates. Device pixels, memory diagnostics, platform
timing hooks and the remaining graphics cleanup still need verification.

## Scene 13 offline exception checks

100E9DC0 checks exception.txt in text mode. The native owner uses the
selected AVS root for the working directory. Empty and oversized files
select the original messages. The 4096-byte workspace reserves one byte
for termination. CRLF and Ctrl-Z are handled locally. The original
1036CB4C replacement pair is still unverified. No diagnostic is sent.

With no usable input the next tick enters 100E9C70 and probes /dev/raw/uae
without reading it. Either available report follows the unavailable
10098700 service branch to 100E9290. Absent files schedule 100E9A30,
described below. Online acceptance, retries and deletion are untested.
The host test checks both probes, sizes 0, 1, 4096 and 4097, deferred
transitions and mount release with temporary files.

## Scene 13 request admission

100E9A30 checks 124A3F24 before admission and polling. A set flag queues
100E9920 for the next tick. The regular and alternate callbacks request
10098D00 and 10097FE0 respectively. Missing or refusing services queue
100E9290. Accepted requests defer polling to phase 1. Status 3 waits on
both routes. Regular status 2 also waits while 100AFFF0 returns true.
Alternate status 4 schedules 100E97F0. The regular result reader and subsequent callbacks are described below.

OriginalProcessesTests uses isolated service callbacks to verify missing
and refused admission, delayed polling, repeated waits and deferred pop.
No live transport, successful response or server write was exercised.

## Scene 13 result and follow-up requests

10098C00 reads the flag at 0x27f, 25-byte name at 0x257 and three bytes
at 0x27c through 0x27e. Native decoding rejects a short owner or missing
terminator. 100E9A30 sets 124A3F24 before reading. Empty names and the
original CP932 unset marker skip the name handler. Cabinet hooks receive
the other names and the final two bytes converted to minutes. The disabled
branch calls the 100B0060 binding before deferring to the alternate route.

100E97F0 starts 1009A260 and records selector-1 seconds only on status 4.
100E96A0 starts 1009A0D0 unless 124A3F25 is set. Success sets this flag
and queues 100E9670, which defers 100E9470 by one update. Both requests
wait on status 3 and schedule pop on refusal. The fixture exercises
synthetic results and polling. Live transport and cabinet side effects remain unverified.

## Scene 13 range and final requests

100E9470 reads the signed batch size at 10A71050 +16. On its first tick,
a nonpositive size or cursor at or above 945 skips the range stage.
Otherwise 10081010 runs once. The request at 10099E70 uses the current
start and an inclusive last index. Status 3 waits and status 4 commits
the exclusive end to 124A3F28. Phase 2 either repeats or calls 100811F0.
A refused request or failed poll schedules 100E9290.

100E9350 checks 10A71050 +5 before requesting 10098290. Any terminal
status schedules pop on the next tick. The host fixture checks two batches
from 940 through 944, skip conditions, refusal, waiting and failure.
Services are injected. Production data binding and server behavior remain open.

## Boot to application handoff

At 100EB399 the joined worker error flag selects either the error handler
or a deferred replacement of process 0 with process 2. At 100EACEE the
permitted TEST edge sets 10A57F52 after requesting the same replacement.
The application now owns the selection state across frames and supplies
102AEDC8 and cabinet offset 248. SERVICE does not set the TEST latch.

OriginalProcessesTests uses a synthetic joined worker and a separate
TEST-enabled error row to check both transitions at frame completion.
The disabled USB row still waits. No physical device pass is synthesized.
The real hardware success path in OriginalDeviceBoot and application
preparation, graphics and audio bindings remain incomplete.

## Application device records

After the preparation hook and before the five auxiliary requests,
1005BCB0 allocates the coin, switch, tower LED, security key and card
unit owners in that order. Their sizes are 40, 20, 40, 8 and 72 bytes.
The native records mirror the no-driver fields from 1005D060, 1005C180,
1005B1F0, 1005BB00 and 1005D7D0. The card constructor 1005D880 seeds
state 4 before 1005D7B0 clears it. Activation bytes describe software
owners only. The application now requests /coin/reset through the local
POS provider. Physical outputs and card polling remain unavailable.

The dispatcher samples the existing driver before the process walk.
1005C0D0 maps the three low bits to pressed, held and repeated masks at
offsets 8, 12 and 16. The application fixture checks allocation order,
initial values, exclusion of bit 3 and neutral input on the next tick.
The production prepare and configure hooks bracket touch and device
admission as described in the application clock section.

## Application touch records

10062410 copies eight signed words from cabinet offset 212 to owner
offset 180. The native frame owner supplies this block before admission.
10062670 stores two float scale and offset pairs at 164. An isolated
instruction run with (100,200,20,40,30,60,10,20) yielded (4,-20,4,-40).
The platform already supplies game coordinates, so these coefficients
are retained for raw input and are not applied twice.

The 0x438 owner links a 0x3c4 contact table and 0x3a4 input record at
212 and 216. The fixture checks the final slot of the fifteen 64-byte
records from 10060E50, including the fields read by 100616B0 and the
release transition. 10023AB0 creates a 0xA60 library record and 10023C40 initializes its
1360 by 768 dimensions and invalid four-byte device handle. The native
adapter uses the synchronized cabinet frame instead of a Win32 USB thread.
100623A0 saves the 0x118-byte sample at +0x1F4 before 100611A0 copies
0x3A0 bytes from library +0x6B0 to adapter +4. The coordinate loop accepts
second-axis values 10 through 1350 and subtracts the first axis from 1360.
The test checks edge rejection, ordering and preservation on release.
Platform IDs still supply contact identity. Raw tracking, touch effects
and physical device polling remain open.

## Mode-zero touch selection

100613C0 saves the first pre-selection coordinate in the sample at +0x30C.
100621E0 keeps the first accepted contact when the previous sample is empty.
Otherwise 10005870 measures Euclidean distance from the previous selected
point. Strict comparison retains the earlier candidate on ties. The dispatcher
passes the selected contact to scene updates and drawing and retains the
unfiltered input in the adapter. UIKit coordinates already use game space.

Isolated x86 execution of 100621E0 and the native dispatcher fixture both
selected (10,1359), (11,1358) and (10,1358) for first, nearest and tied
candidates. The fixture also checks neutral input and claim release.
Mode-one gameplay association, subsequent tracking passes and touch effects
remain separate work. No original hardware or device performance is inferred.

## Mode-one contact association

The dispatcher samples the mode from the application binding. Mode 1 uses
the 70-pixel limit from 10061C10. 100619D0 retires releases, 10061E50
selects the globally nearest unused pair below the limit, and 10060FD0
updates position history, stationary ticks and the 20-pixel movement flag.
10061810 assigns IDs and uses the first vacant slot. Release state 4
occupies its slot for one pass. Platform claims follow the matched point.

The native fixture and isolated x86 passes at Y=200 used X pairs (100,300),
(320,119), (189,320), then no contacts. IDs 0 and 1 held across reordering.
The 70-pixel jump released ID 0 and allocated ID 2. The next pass cleared
slot 0 and released IDs 1 and 2. This checks the default distance limit.
The live scene additionally checks calibration before tracking and
the [near-line marks](TOUCH_INPUT.md#near-line-filtering) that precede
new contact allocation. Physical touch timing remains open.

## Multi-contact suppression and history

10061810 counts unmatched, unmarked points before allocating slots. With at least
three new points, 10061770 marks a fresh contact claimed when an earlier
press has equal X and a Y difference below 40. A hold of at least two
updates also qualifies within 40 pixels horizontally when its Y is outside
the open field interval. The native check uses the active field boundaries.

10020540 ages the ten 16-byte records before admission. Each new contact
advances the index at +160, wraps at ten and stores X, Y, age zero and ID.
The original instructions retained age 30 and cleared the entry on tick 31.
The mode-one fixture checks age advancement, replacement and wrap. Isolated
x86 and native runs with 2, 3, 4 and 15 contacts agreed on second-contact
claim bytes 0, 0, 1, 1 and write indices 2, 3, 4, 5. The three-contact
case uses a 40-pixel separation and the others use 39.

## Touch ripple commands

10165880 and 10004820 initialize fifteen effect slots. 10165C00 selects
package 0, eff_hamon, layer 9. The dispatcher emits slot state in Draw.
10165740 advances the pool before accepting up to ten fresh unclaimed
contacts in slot order (100614D0). 10165960 starts at the press position.
10165A00 follows the ID through release, grows alpha and scale by 0.2
up to one, then fades alpha by 0.05 after losing the ID. Disabling the
manager clears the slots.

The application binding supplies FieldGeometry for the held-contact gate.
Tests compare top edges 199 and 200 for a hold at Y=200, track reordered
IDs, exercise the ten-press limit and clear active slots. The native AFP
movie binding, production field changes and device pixels remain open.

## Touch ripple rendering

The game frame now passes active touch effects to OriginalBm2d after
scene composition. It resolves eff_hamon from the resident cmn.ifs
timeline, samples at movie FPS against 60 Hz updates and applies placement,
scale and opacity to sheet-backed triangles. Blend 8 selects a separate
Metal source-alpha additive pipeline. Empty glyph lists permit sprite-only
frames. The center is calculated from the AFP location
fields. The supplied export spans 0 to 200 on both axes and contains
60 frames at 60 fps. BM2D caches sampled commands and sheet UVs per
movie frame until resident teardown. Instance transforms remain independent. Exact anchoring, layer ordering relative to other
movies and Metal pixel parity still require comparison.

The read-only rboriginalresident --inspect run with the supplied directory
checks the four first-frame parts, position, blend selection and sheet
availability through tick 120. It compares the vertex bytes on ticks 60
and 120 against tick zero and exercises 15 concurrent ripple slots. This does not exercise hardware input or
establish that the full application reaches the effect manager.

## Attract recovery

After a real service status change to 3, the 100C66B0 branch retires
the network notice. Flow 4 resumes with child 13. The application binds
the AVS clock, mounted files, graphics cleanup and loader task. The
mounted test starts its 60 Hz clock at 41 seconds and uses the short 100EA100 branch.
An absent online request owner still takes the existing rejection path.
The test supplies status changes. It does not establish a real connection
or advance the production offline state artificially.

The same dispatcher then admits scenes 14, 15 and 16 with the mounted
archives. 100C7590 reads the phase word at +52 to choose the logo variant.
The 100A5FA0, 100A5EF0 and 100A5FF0 checks use the shop clock, regional
and service state, cabinet free play flags, touch hold, credits and
the reader input byte. Slot 3 is played on the warning exit.
The license scene reads the catalog and uses black text on the active
white clear. The host recorder now includes the native clear color.

The 10077490 fade method advances the shared process 72 clock and
submits the 10077180 black or 10077100 white rectangle. 10077600
reverses an outstanding outgoing fade at title entry. A covered
switch resumes from its current cover or stop position via 100773A0.
The title prompt is attached to the original timeline. 100AFDC0 uses
the slot balance, cabinet +68 start index and +64 conversion before
subtracting partial coins. The credit counter does not start the game
without the separate button event.

100C57C0 binds the phone, wallet and free-play indicators in order.
100C5720 hides the card hint during shop closing. 100C5680 hides the
payment strip when no payment service is available. The offline
profile has no tracker grant. 100C5DD0 emits the software identity
at (19,12) with style 3. The diagnostic gesture clock is tracked,
but the diagnostic identifiers and other title service messages are
not yet rendered.

Run `tools/verify_original_title_controls.py <root> <process-test-executable>`.
The controlled PE run checks 15,680 title price cases and 942 fade
values, including zero duration and the endpoints. The mounted
`--multi` run additionally checks 1,195 logo submissions, the license
page, 710 title frames, the title cue pair and the previous frame's
START bounds. A controlled positive credit and a fresh panel press
return through 16, 4 and 2 to scene 32. The [mounted card wait](#mounted-card-wait)
runs through its full timeout, followed by a fresh START with retained
credit. All children are selected by the application dispatcher. The
alternate error path continues to validate TEST entry.

## Logo scene 14

10001A50 creates a 92-byte layer-4 scene with tag 10291DA4 and a
self-reference at offset 80 to the state and counter at 72 and 76.
100C7590 requests package 48 and eleven layer-17 movies. Variant 3
selects konami_50. The base worker and sequence gate are shared with
scene 13. The immediate draw slot 100C6BE0 returns without geometry.

The 100C7420 switch starts with 100C7220, 100C6BB0 and 100C7350.
The fixture follows a real dispatcher return from 13 through parent 4,
checks regional warning selection and 30/180/30 ticks, and exercises
the time-state exit and task cleanup. The three warning exports sampled
from title_logo.ifs each yield one 768 by 1360 first-frame quad.

The test records layer, fade and service requests. Production package
loading, sound and graphics bindings are pending. The fixture now continues through all fifteen entries of 100C754C.
100C7160, 100C6B80 and 100C70A0 cue the selected Konami movie, start
playback after 20 ticks, hold for 200 and fade out over 20. Mode 3 skips
e_logo unless cabinet offset 248 equals one. The remaining order is
e_logo, regional BEMANI, regional RSA. 100C6FC0, 100C6E50 and 100C6D00
allow a fresh unclaimed contact from hold tick 30 and expire at tick 180.
100C6C80 hides the final layer and posts a zero return to parent 4.

The host fixture verifies both routes, early and claimed input, timeouts
and deferred retirement. Sampling frame zero of the twelve candidate
movies in title_logo.ifs succeeded. Production playback and pixel fidelity
are still pending.

## Logo graphics binding

OriginalGameMain binds the scene 14 graphics callbacks to BM2D and
submits visible layers before touch ripples. Row 48 resolves to group 9,
storage 2. The owner reads title_logo.ifs through a temporary imagefs
mount, releases the mount and retains the in-memory AFP package. The
multi-sheet package uses individual decoded UV rectangles and a white
texel for solid geometry. Texture handles are released on scene exit
or renderer teardown. This differs from full native AFPU sheet allocation.

The read-only OriginalResidentTests --inspect path exercises all 12 exports
over 1000 frames, including the 200-frame konami variants, and checks
sheet lifetime. The recording device does not establish Metal pixel parity.
The mounted recovery path now binds the application services, phase
variant, sound, gate queries and fade provider. Device playback remains
unverified. See [attract recovery](#attract-recovery).

## License scene 15

Factory 10001AF0 calls 100C7D60 for a 160-byte CLicenseScene on layer 4.
Its tag is 10291D24. Initialization 100C7F70 binds the shared worker and
a member callback at +72. The three states 100C7CF0, 100C7820 and 100C7DF0
queue transitions after counter values 15, 60 and 15. This includes tick
zero and yields 93 updates per page. The final pop returns zero to flow 4.

100C7900 mounts /data/others/license.ifs and checks at most 136 matching
records using the stems at catalog offset 517. The native loader sorts
by signed key at +448 and applies the live music category with fallback
to the catalog when the rule equals 5. The page advances after a record
takes the line count above 80. 100C7B80 draws centered style-6 text at
X 384 with 12-pixel spacing. 10187640 initializes opaque black.

The dispatcher fixture verifies the transition from 14, two synthetic
pages and cleanup. The read-only resident test loads the original archive
with forced category inputs and checks the optional final three labels.
Native loading currently rereads the archive on entry. Text measurement,
equal-key ordering, fade mode selection, the skip path, live service gates
and device pixels still require comparison.

## Title scene 16

Factory 10003240 calls 100C5290 for a 192-byte layer-4 CTitleScene with
tag 10291EA4. 100C4FB0 starts with drawing disabled. Its worker slot at
100C5E60 requests resident rows 49 and 50 in order. The native AVS worker
publishes completion with release/acquire ordering. The owner installs
the 100C5C00 callback tag after publication. A failed load stops explicitly.

100B2A40 selects the regional suffix from 103765CC using cabinet offset 36.
Index 2 selects ka. Other supported entries select ja. The fallback at
100A2840 uses entry zero. BM2D retains the regional texture package for
the entire lifetime of the main package. The first five bindings in
100C5EF0 use layers 21, 19 and 18.

The dispatcher fixture follows the license return through parent 4 and
checks worker order and callback publication. The original resident
inspection mounts both language variants and samples the first frame of
all five exports. The remaining 100C5EF0 setup, dynamic object binding,
100C53A0 object updates, 100C5DD0 drawing and full teardown are still pending.
The dispatcher fixture supplies isolated object and session bindings.
Production interaction still requires the platform services below.

## Title callback sequence

100C59A0 dispatches the member callback before object updates. 100C5C00
starts the title movie and checks the bgm and skip labels. The supplied
2040-frame export runs at 60 fps and has one-based labels 148, 658 and
659 for bgm, skip and loop. The BM2D bindings resolve these from the
timeline. A fresh unclaimed touch can skip the intro independently of
100C5A10 admission. 100C5B10 schedules 100C5020 after 1500 combined
ticks. A start request supersedes that timeout. 100C5A60 plays the
confirmation sounds on entry and pops when its counter exceeds 60.

Host coverage includes claimed and fresh touches, delayed entry, sound
request IDs, the exit boundary and worker release. The resident inspection
checks play and skip for both regions. Dynamic object rendering, live
sound, coin and session bindings and the timeout branch need further
validation. Sampling the complete title requires mask and blend support.

## Title AFP frame submission

The title draw callback requests one submission per draw pass. BM2D
uses the visible title timeline and regional texture fallback. Texture
handles have a separate lifetime from the logo scene. A duplicate load
is rejected so the worker cannot reset live layers. Screen-aligned masks
intersect the game viewport at pixel centers. Metal resets its scissor
before drawing geometry and text. Rotated masks remain unsupported.

OriginalResidentTests --inspect samples 2040 frames in each of the ja
and ka variants. Frame index 293 includes an additive layer clipped to
(0,515,73,214). The test checks texture ownership, label boundaries,
duplicate load refusal and one-shot submission. This covers the main
movie without dynamic object updates, game-service decisions, original
loop scripts or a device pixel comparison.

## Title start prompt

100C53A0 selects slot 2 for positive start credits outside time states
2 and 3. Otherwise states 1 through 3 hide the prompt. The cost path
clamps to 1..99 and selects slot 4 for one digit or slot 3 for two.
BM2D replaces title/start and start/start_bt_text in display-list order
and composes their transforms, opacity and clips. The digit instances
start_coin_as_10 and start_coin_as_01 resolve the corresponding textures.

The resident fixture checks both languages at the skip label. Changing
27 to 28 changes only the units sheet at (355.5,1048.5) in screen vertex
coordinates. The application now reads the POS consume condition and
slot balance. Real cabinet inputs, title system messages and device
playback still require validation.

## Title START hit testing

100C5A10 checks /coin/start before querying button slot +80. The virtual
target 10060D90 accepts states 5 and 6. The default press path at
1005EE10 uses 10061E20 and 10061CB0, with strict interior comparisons.
The native adapter uses the previous submitted title/start placement
and bounds while the ready prompt is visible. Fresh unclaimed contacts
compete by screen-space distance to its center. The separate 100A5FF0
gate remains independent.

Both regional fixtures check (179,1023) through (591,1111), including
edge rejection, a held contact, claimed input and ID zero. The dispatcher
fixture checks that credit alone does not start a session. The placement
is a proxy for the original touch binding. The full button state 5/6
event ordering, hit padding and physical input still need comparison.

## START event lifetime

1005F070 initializes state 7 and age -1. Each 1005EB60 reset ages the
previous press through 30 inclusive. In default press mode 1005EE10
reports 5 for a first press and 6 for a second within that interval.
10060D90 accepts either. Held, moved and outside events do not start a
session. The adapter maps a newly claimed captured point to cancel and
drops capture when the active point disappears.

Isolated original instructions and the native fixture produced states
5,3,1,6,7,5 across press, movement, exit, second press, release and
another press. The 30 and 31 tick boundaries produced 6 and 5. A separate
original event run gave 5,2,4 on press, hold and cancel. Platform event
ordering and exact touch object geometry still need device comparison.

## Title audio

100C5350 requests slots 87 and 189 once. On entry to 100C5A60,
100522F0(-1) stops six stream slots and 10052240 stops effects 1 through
233. The bank and output device remain available. Slot 190 precedes
100A6A10, which consumes one draw from the shared 10371FD0 stream.
The lookup at 102925B4 selects commands 15232, 15312, 15392 or 15472
for 1006BC80. These select variation zero of slots 88 through 91.

The isolated instruction probe used states (0,1,2,w) for w from 0 to 3.
The dispatcher tests check the resulting (1,2,w,w) state and effect order.
The mixer fixture checks silence after stopping voices and subsequent
playback. Original bank inspection confirms all seven slots are loaded.
This callback does not establish a player session. Live volume changes,
session entry and device audio timing still require validation.

## Card entry scene 32

The title end sentinel causes flow 4 to pop with result zero. The
application selector maps a zero return from 4 to 32. The isolated flow
test verifies retirement of 4. Card entry admission is tested separately.

10001F00 and 100BEAC0 allocate a 0x440-byte layer-4 CCardEntryScene with
tag 10292024. The native owner initializes the callback enable byte and
embedded panel tags. 100BEA50 requests timing mode 5 with 140.0 and
passes selector-1 seconds to the coin configuration boundary. 100BED30
loads rows 19,20,55,56,23,24,7,8,25,26,11,68 in order on the base task.
Regional variants retry with index zero. The host test checks the order,
first failure and task release. Original resident inspection opens both
language sets and checks mount counts after every archive.

This is the worker prefix. The native path reports a load failure explicitly
instead of continuing construction after a failed request. Embedded
containers, live timing and coin configuration, 100BEDD3 onward, scene
drawing and reader interaction remain pending. No card or server is used.

## Card entry object records

After the AVS worker publishes package completion, the dispatcher constructs
the eight records from 100BEDD3 through 100BEF55. Moving allocation onto
the dispatcher avoids concurrent changes to its block directory.
Offsets 104h through 120h link the font manager, intro, new and used card
menus, new player menu, consume panel, player count and rival wait window.
The records preserve the primary tags, button arrays and initial sentinels.
Nested containers and backend resources remain incomplete. 100BE8D0 gives
the cleanup order. The fixture injects all eight allocation failures and
checks that the links and allocation count return to baseline.

100BFA60 binds the font manager and embedded panel, then 100BFAC1 reads
the 44-byte continuation owner. Only a set byte at +4 permits copying
the two 17-byte fields and the word at +40. Tests use synthetic bytes.
No identity is logged or sent. Font setup follows at 101449A0.

## Card entry text pools

101449A0 creates two arrays via 10007EC0 with a four-byte count followed
by 15 and 40 records of stride 0x4C0. 10008000 links free records through
+0x4BC. Native block references retain the count prefix and payload offset.
The style table at 1024D4D0 maps language 2 to styles 19 and 18. Missing
entries fall back to 10 and 9. The UTF-16 strings are read from the
module pointers at 1024CF54 and 1024CF5C. 10183DE0 supplies the color.

The dispatcher fixture checks all 55 links and both allocation failures.
Original resident inspection verifies the source styles and distinct strings.
This checks initialization only. The next stop is the intro binding at
10144550. Card interaction and rendered text remain unverified.

## Card entry intro bindings

10144550 binds the context at scene +0x90 and three package-19 movies
through 10066D20. Their level offsets 5, 5 and 1 are added to 21.
The intro takes one row from each text pool. The strings at tables
1024CF80 and 1024CF90 replace the initial text and target te_a_00
and te_a_01 in cmp_a. The guest button links cmp_a to bt_guest.
The intro installs 10144280 and starts hidden.

Tests cover both language tables, free-list advancement, movie table and
button allocation rollback. Original resource inspection resolves all
three timelines. The fixture samples both intro routes and bt_guest.
The mounted card wait now checks live text placement. A successful
guest request from this entry point remains unverified.

### New-card movie registration

100BFB36 calls 10141320 on the scene +0x10c owner with base level 21.
The menu stores the entry context at +0x44. At 101414E2, 10066D20
receives eleven 20-byte descriptors for package 19. Strings at
102801FC through 10280258 identify cmp_c through cmp_g at level 26
and bt_cancel, bt_signup, bt_takeover, bt_yes, bt_no and bt_skip at
level 22. The native table at +0x48 uses eleven one-based handles
with count at +0x4c. Binding publishes only after all exports resolve.
Allocation and binding failures leave the intro intact and the menu
table empty. This rollback is a native safeguard.

### New-card layer parameters, labels and controls

10066C30 obtains movies from 1002B7A0. Static initializer 10188600
constructs 0x800 entries of stride 0x22c with 10029A00, which installs
vtable 1018A294. Slot +0x70 resolves to 1002B580. Calls at 10141509
through 101415BC set word zero of each button movie's 20-byte AFP
user parameter block to 0x80000001. The original forwards +0x210 to
afp_layer_set_user_params via 10189460. Native layers retain the block.
Script consumption remains unverified.

101415BE through 10141918 attach fifteen distinct text rows at menu
+0x50 through +0x88. The 16-byte descriptors at 1024CF40 supply the
pool and localized UTF-16 pointers. ID 10 is reused six times. The
final pair uses IDs 21 and 20 in that order. Including the intro,
the two used counts are 2 and 15. Tests check row identity, language,
layout, ownership, and free lists.

1014191E through 10141A86 create six 0x1f0 controls at +0x8c through
+0xa0. Movie slots 5 through 10 attach to parent slots 1, 0, 0, 2,
2, 4 respectively. 1005DEB0 calls 1005F9F0 and disables byte +5.
Each control selects the touch label at +0xe5. The native path covers
the absent global manager branch. Global registration, hit testing,
rendering and card service behavior remain unverified.

The child at +0x958 uses cmp_f and group 1. Its initializer 1013D160
is called at 10141B04 and walks 19 entries at 10369FDC. Each 0xd8
object (10071440) receives the movie and attachment at +0x14 and
+0x18 via 10070FC0. 10070F30 writes f_bt_10 for element 10 and
f_pass for elements 11 through 18 at +0x38. 1013D050 dispatches to
10167130 to clear group byte +13. Allocation tests exercise rollback
at the group, first, middle and last element. No card data is used.

### Card menu completion and second panel

10141B06 allocates an independent 0x4bc label at +0xac. The base
constructor 100757D0 clears the UTF-16 buffer. The derived object
uses vtable 1029398C, style 10, level 21, layout 5, origin (0,0)
and the opaque black color initialized at 10183E10. Its attachment
is cmp_f/te_f_06. The embedded keypad at +0xb0 binds eleven 0xc4
controls through 10008390 and 1005E490. These retain byte +5.
10141C48 requests 32 hidden text objects in cmp_c through cmp_g.
10141F76 installs callback 10141130 and 1013F670 clears byte +13.

100BFB46 invokes 1013C610 on scene +0x110. It uses separate package
19 movie instances for cmp_h, cmp_e, cmp_i and cancel, yes, no.
The last three receive user parameter 0x80000001. Thirteen pooled
labels at +0x50 through +0x80 bring pool usage to 4 and 26.
Three button handles start at +0x938. Group 0 at +0x934 binds cmp_h,
including the exact f_passb_0 spelling from 10369F90. The independent
label at +0x944 targets te_h_05 with the color from 10183E40.
The second panel requests 18 hidden objects, binds the keypad at +0x8c
and installs 1013C0C0. 1013B1D0 disables eight display elements via
10070EC0 and clears the panel visibility byte.

The native layers keep hidden names in AFP sampling options. Live
movie traversal, callbacks, global input registration and drawing
remain unverified.

### Name entry initialization

100BFB56 invokes 1013F5D0 on scene +0x114. It owns the 0x3a8 child
at +0x50 constructed by 10142740 and initialized by 101434D0.
The game region at 12478FF0 selects the initial sort at child +0x39c
(zero for Japan, two otherwise). The text language is independent.

* 10143649 and 101436CD bind package 23 with fallback 24. The first
  table contains name, four sort buttons, bt_deside and bt_eff.
  The second contains sixty bt_font instances with independent state.
  10143671 sets the effect user parameter. 101437C0 selects value 8
  for AFP parameter 0x1006 via 1002A2D0. Both values are retained
  on the native layer pending live AFP traversal.
* The effect controller at +0x58 owns a copy of the attachment name.
  Six parts at +0x5c cover sorting, positions and confirmation. Eight
  more at +0x74 bind ok_as_00 through ok_as_07. Reset 10142560 sets
  the eight indices at +0x37c to -1 and 10142240 disables their parts.
* 10143A00 creates five controls at +0x94. 10143A7C binds sixty
  as/bt_XX controls at +0xa8 and their bt_base and as parts at
  +0x28c and +0x19c. Movie handles are one-based within each table.
  10143BB4 takes text ID 44 from the first pool for the text target
  at +0x198. Pool usage now reaches 5 and 26.
* The child installs 10143170 and its owner installs 1013F510.
  Both start hidden. The host fixture exercises two region values,
  individual key names, allocation order and failure cleanup.
  The resident fixture resolves the timelines against both languages.
  Live key interaction, text editing and confirmation remain open.

### Player count, tutorial and rival matching

100BFB66 invokes 1013E020 on scene +0x11c. The context is at +0x82c.
1013DDB0 hides the owner before 1013E24A binds eleven package 25
movies at +0x44. Slots 2 and 3 are distinct bt_player_sel instances.
The four embedded buttons at +0x4c (stride 0x1f0) attach to bt_1p,
bt_2p, bt_tuto and bt_notuto. 1005ED10 clears each button's byte +12.
The four effect handles at +0x80c own copies of bt_eff. Each targets
a separate movie in slots 6 through 9 with first user word 0x80000001.
Four label handles at +0x81c select the two player labels and the
tutorial yes/no labels at level 22. The callback is 1013DD70.

100BFB76 invokes 1013D4F0 on scene +0x120. The context is at +0x258.
Seven independent movies at +0x48 share the same package and regional
fallback. Slot 3 receives 0x80000001. 1013D6C1 forwards the mask
arguments (0,733,768,393) to afp_layer_set_mask via 1002B330 for
kyotai_2p. Four controllers at +0x50 attach matching, bt_eff,
kyotai_1p and kyotai_2p. The two labels at +0x60 use level zero.
1005DA20 disables the embedded cancel control and its movie. The
callback is 1013D2F0. Native state retains the mask for rendering.

Host tests cover both owners, ordered allocations, binding failures,
partial effect and label cleanup, and regional archive lookup.
Live rendering, input dispatch and network matching remain open.

### Start panel and EA3 prices

100BFB86 calls 10147BF0 on scene +0x118. It delegates to 10146720
for the embedded start panel at +0x50. Offsets below are relative to
that panel. 10146AC9 binds 21 independent timelines from package 7
with texture fallback 8. Slots 6 through 10 and 20 receive the first
AFP user word 0x80000001.

* 10146C51 builds three start_bt_text attachments at +0xbc.
  10147063 creates 17 parts at +0xc8. The circular list at +0x30
  contains these objects followed by ten borrowed font rows.
  100044D0 writes next, previous and object into a 12-byte node.
  Native code defers sentinel allocation to panel initialization.
* 101470F8 and 1014723F read /eacoin/start and /eacoin/nstart.
  EA3 ordinal 78 at 100085E0 returns the unsigned 16-bit rule price
  or propagates an error. 10007390 returns -15 when unavailable.
  The display takes signed remainders and hides higher digits once
  the quotient is nonpositive. An absent rule on a ready service
  raises a native error. The original assertion handler is unverified.
  No transaction is submitted.
* 10147460 creates six buttons at +0x78. 10147708 assigns ten text
  rows at +0x90, overriding the sixth style to 7. The pools now hold
  9 and 32 active rows. Thirteen hide requests include the original
  paseli_rogo spelling. Callbacks 10145520 and 10147B20 start hidden.

The fixture checks positive and unavailable prices, leading digits,
both language pools and partial allocation cleanup. Actual input,
rendered prices and callback execution remain open. The next dispatcher
call is 100BFB92 invoking 10132190 on the common panel at scene +0x12c.

### Common player data panel

101325DE initializes 23 layers at +0x84. The base level is 21.
Slots 15 through 17 use the existing cmn.ifs resident (row 0).
Slot 20 uses p_wear.ifs (row 68), while slot 19 loads the same
export name from playdata.ifs (row 55 with fallback 56). The other
slots use playdata.ifs. Slots 5 and 6 receive 0x80000001.

* 10132850 through 10132CC1 register 16 attachments in +0x8c
  through +0xc8. The level-up effect starts disabled. Eight score
  cards request three hidden objects each, spelled nopaly_0 through
  nopaly_2 in the module.
* 10132EE4 through 10133E78 register 54 parts at +0xcc through
  +0x1a0. The original appends both groups of ninnuki parts before
  their titles and then their plus indicators. The field order differs
  from the circular list order. The head is at +0x5c and size at +0x60.
  Native allocation of the head is deferred to this initialization.
* 10133F00 attaches four embedded movie controls via handles at
  +0x1b0 through +0x1bc. Only score and next select the touch label.

Run `python tools/verify_original_common_panel.py <rboriginalprocesses> <reflecbeat.dll>`
with pefile, Capstone and Unicorn available. The isolated reference
fixture checks the module digest, intercepts external calls and captures
the movie descriptors, list registrations and button triples. It also
captures text fields, numeric descriptors and grade arguments through
10134FE3. The comparison covers 153 records. It does not exercise
AFP drawing, service calls or button hit testing.

### Common panel text, numbers and grade

10134115 creates three independent 0x4bc fields for name, torina and
id at +0x1a4. They have empty content, level 27, style 10, layout 5
and the color initialized by 10184020. They do not consume pooled rows.

10134989 creates 20 numeric owners starting at +0x1c0. The two loops
at 10134A68 and 10134CC0 create four more per score card. The first
five cards use a 20-byte column stride and the remaining three use
12 bytes. These 32 owners belong to the secondary list at +0x7c
with count +0x80. The primary list at +0x5c ends with 94 entries.
Native sentinels are allocated during setup and released even on
partial construction failure.

10071FE0, 10072330 and 10071B00 initialize 0x384 numeric objects,
their ten formatted labels and 0xe4 digit children. The native fixture
checks initial zero visibility, leading opacity and alignment. The
reference comparison checks the descriptor parameters and first label.
Animated value changes and later digit updates remain open.

10134F53 calls 10129900 with grade zero. Five grade_icon timelines
come from package 11. 10129660 selects the first and leaves it stopped.
The panel hides pastel_lvgauge and installs 100050E0. The scene then
installs 100BF940 at +0x50.

### Card entry service transition and first updates

100BFBDA checks the two process 71 owners independently. 10167E10
requests menu 9 and 10167BB0 commits pending changes. A nonzero
background mode is reset to zero. Package 3 is reused when already
loaded. The other path releases, loads and initializes the background
before enabling it. SceneOverlays models this order with provider
callbacks. The mounted test uses the live process 71 graphics. The isolated
fixture covers absent owners, package replacement and reuse.
100BFC62 sets flow byte 18 and advances state 2 to 3 or sets byte 13.

1006AAF4 invokes setup once and falls through to 1006AB10 in the
same pass. 100BE830 advances 1000DEC0 before the panel updates.
100BF940 first stops effect 189, then queues state 1. On the next
pass 10144470 plays variation 1. The cabinet and session gates select
the normal cue, continuation cue or bypass. 10143D30 commits the
queued intro callback and starts the movie before waiting for the
render transition at +748. The continuation path retargets the
first text row to te_b_00 using table 1024CFA0. The bypass path
queues 100BF590 after result 5.

100BE7C0 submits the active intro through the BM2D sprite path.
Resource tests exercise 120 ticks of each cue in each language,
verify nonempty sprite output, check sheet ownership and verify
release. No physical iPad comparison has been performed.

### Mounted card wait

The application and the mounted guest route share the card entry
bindings. 100BEA50 sets mode 5 at 140 BPM and reads clock 1 once.
10094960 refreshes prices using the existing cabinet owner. No cold
default import, accounting reset or second sampling of the clock takes
place. The original write provider decides whether a replacement is
permitted. The host uses a read-only provider and records the write
attempt and the subsequent reload. Portable tests also decline an
individual property operation and inject a failed backup.

After title START the live dispatcher mounts all twelve card scene
archives. Both text-pool rows use their actual UTF-16 contents, base
color and font style. The composer samples te_a_00 and te_a_01 at
(384,450) and (384,833), hides the marker artwork and centers each
formatted line separately. The continuation route binds te_b_00.
The mounted fixture checks the Japanese color runs and both regional
text and placement bindings. This does not establish Korean device
font parity.

The no-input route exercises 1,800 decrements before a second attempt.
It observes the guest button center at (384,915), takes the 100BEC40
cancellation and returns to the title through parents 2 and 4. A new
START press uses the unspent credit. The retained balance skips the
title animation. On tick zero 100C5B10 calls 100C5350 for slots 87 and
189 before handling START. Slot 190 and the selected voice follow.
No card is supplied.

### Guest button and card wait

The normal intro now follows root frame actions. The cmp_a/bt_guest
placement supplies the transform and local bounds for both input and
the bt_guest display list. On the sampled waiting frame the original
rectangle runs from (264,870) to (504,960). A press must be inside the
edges. The out label starts at zero-based frame 60 and reaches frame
119 after 60 submissions. Both regions check the center, an excluded
edge, the absence of the control on cmp_b and the exit duration.

101442F5 reads the previous update's button state at +0x28 through
10060D90. Timeout takes precedence over card admission, which in
turn precedes guest input. Menu row 9 provides 30 seconds at 60 Hz.
1013A1E0 substitutes 99 seconds in event mode and 101664E0 suppresses
the timer there. The final ten seconds use sound 0x5d90.

* Timeout publishes result 1. Card admission plays 0x25a0 and queues
  state 2. Completion of out selects 10143EB0 on the following pass.
* Guest input invokes 100B1610 with an empty identifier, plays 0x6470,
  starts out, disables the timer and button, and queues state 3.
  Status 3 waits. Status 4 copies the session result to scene +0xf0.
  State 4 publishes result 5 via 10143E80 and queues 100BF590.
* 100AFC30(0) uses cabinet fields +4, +60, +64 and +68. The native
  result applies the truncated percentage before the multiplier and
  returns zero for event mode or free play.

Run `python tools/verify_original_guest.py <rboriginalprocesses> <reflecbeat.dll>`
to compare 12 updates across three routes. The reference runs 10008D60
and 10144280 with isolated service responses. Button edges, remaining
time, card presence, movie completion and request status are inputs.
The comparison covers state transitions, result fields and call order.
It does not validate network behavior or input sampling on a device.

### Offline guest entry

The mounted `--multi-guest` run follows title START before any stage. It presses the guest button on the 140th visible frame using the
AFP bounds. The [player start guard](PROTOCOL.md#guest-player-start)
reads the offline game publication independently of the controlled
service notice status. The fixture observes one request attempt, one status
read and one result read. The account remains unsigned.

The same input path chooses one player and declines the tutorial.
10145360 checks and consumes one fixture credit. The separate
[mounted POS runs](#mounted-coin-and-service-input) use the production
Ea3Pos bindings. No real accounting or network operation occurs in the test.
100ED610 sends the return through 32, 22 and 23. The run loads caution
archives 27 and 28, renders 164 caution frames and checks the mode hit
area after 46 new mode frames. Menu 9 gives way to 15, 0 and 1. The
[three stages](#continuous-guest-play-and-card-out-admission) follow
the mode choice. On return the test checks the retained texture count
against the pre-run count plus the font atlas.

The player panel uses the [mounted summary layers](#mounted-summary-layers).
Original device comparison, authenticated entry, two-player matching
and the live submission path remain open. Cabinet self-check results
are unchanged.

### Mounted coin and service input

`OriginalGameMain::CreditBindings` supplies the same EA3 POS owner to
process 70, title eligibility, the price prompt and guest entry.
1005D160 posts `/coin/slot1` on the incoming COIN pulse. 101695D0
queues the SERVICE edge for the following tick. The slot balance comes
from 100233B7 and 1002346A. Admission uses selector 3 at 100235A0
before the 10145360 start event. A displayed credit alone cannot grant
permission to start.

Run `python tools/verify_original_guest_credit.py <root> <rboriginalresident>`.
The host reads only the POS subtree from the supplied EA3 configuration
into the property fixture and loads the cabinet coin options. Each
process uses its own idle primary worker and AVS heap. A fifth task slot
lets a scene load while the audio, primary and two photo workers are
live. All task slots and graphics handles must be released at teardown.

The supplied configuration has 35 rules, one credit per pulse and a
two-credit start. The tests hold each key through three updates and
release it on the fourth. The first press leaves one credit, a one-coin
prompt and no START area. The second enables the area. The two sounds
and two event edges are counted independently of the title sound list.
The control port also delivers START, guest, one player and tutorial
decline through the native coordinate conversion.

| Route | Balance on timeout | Start debits | Balance after play |
| --- | --- | --- | --- |
| `--multi-coin` | n/a | 1 | 0 |
| `--multi-coin-touch` | n/a | 1 | 0 |
| `--multi-switch` | n/a | 1 | 0 |
| `--multi-service` | n/a | 1 | 0 |
| `--multi-coin-timeout` | 2 | 1 | 0 |

The timeout test observes zero debits and two credits on return to
the title. It starts a second time without another pulse. All routes
then play three stages, retire the guest session and display the title
again. The verifier checks both source configuration files after every
run. The fixture controls service status, inputs and the clock. It uses
no real payments, physical security admission or live services.

The paired-touch run uses the same slot and guest choices as the
single-finger COIN run. A second point lands 64 logical pixels beyond
the nearer line, at a different X. The test observes the two sensor
points, the calibrated coordinates and the remaining live slot after
dispatch. Both calibrated points remain available to the
[supplemental hold query](TOUCH_INPUT.md#supplemental-hold-coverage).
The reference results match across 117, 130 and 130 pairs.

### Mounted WHITE HARD stage

The `--multi-switch` route retains the first two COIN stages and uses
the existing guest permissions for the final song. It taps the visible
card for catalog index 761 and the same difficulty control twice. The
selection advances from 0 to 2 to 3 through 100E68D0. The test asserts
the selected chart before loading the original stream and chart.

The host schedules the same Switch gestures used in the
[catalog runs](STAGE_SESSION.md#manual-switch-sequences) alongside the
ordinary taps. This route uses the live cabinet and application dispatcher,
with no direct touch-slot creation. The last stage contains 40 local
Switch heads and 134 transitions. It observed 174 JUST boundary events,
104 complete finger press and release pairs, and 2,836 held note views.
The fixture checked 1,800 processed events across both players. It scored
3,348 local points at an 80.67 percent rate with the [hold particle pass](GAME_PRESENTATION.md#hold-exit-particles) and returned to title. This
is a scripted host run with a controlled clock and service status.

1014C440 attaches the regular title to the width-aware caption at +1884.
The native renderer measures the mounted mn marker and uses the stage
clock for its 10129060 caption. Short strings remain centered, strings
up to twice the available width scale horizontally and longer strings
scroll within the marker after 120 ticks. The tutorial retains the
independent fixed title. Host tests cover centering, clipping, the
first moving tick and the long title in this route.

### Card continuation and result display

10143FC4 resolves the session identifier and type from the current
context, falling back to the borrowed card source. 100B17F0 admits
the request once. 100B1780 polls on later ticks. Status 3 waits,
status 9 selects result 2, and status 4 imports the 17-byte result
and three flags at context +0x2c and +0x54 before selecting result 3.
Rejection or another status selects the error path with result 1.

101440C5 and 10144182 use the original text tables at 1024CF50 and
1024CF60, with sound commands 0x25f0 and 0x2640. Both check new,
unclaimed contact edges from tick 30. The automatic limits are ticks
90 and 180. 10144228 starts cmp_b/out, hides the movie at its last
frame and publishes completion. The next parent tick queues 100BEC40,
100BF8A0 or 100BF7E0 according to the result.

The resident fixture checks both language variants. The direct label
operation 0xf09 goes through libafp RVAs B1EED, B2050, 235D0 and
2F0F8. The label index is used directly. Subtracting one incorrectly
lands on the preceding loop at index 529. The continuation exit now
covers indices 530 through 569. Legacy numeric-frame callers keep
their existing indexing.

Run `python tools/verify_original_card_resume.py <rboriginalprocesses> <reflecbeat.dll>`
to compare 353 ticks of 10008D60 and 10143EB0 in isolated memory.
The four cases cover admission refusal, pending status, the two success
routes, failure, touch gating and automatic expiry. Request, sound,
movie and text services use test doubles. No real identifier is used.

### Player summary preparation

1000DEC0 moves the queued callback and resets the two tick domains.
100BF590 reads 50 floats from musicRecord +0x8895c at stride 12 via
100AD0E0. Each addition rounds to float. The result times ten is
truncated and stored at playerInfo +0x124 and +0x128. The descending
100AD020 threshold lookup stops at tier 10. The previous +0xcc value
is copied to +0x130. A zero playerConfig +8 permits the first equipped
entry from item group 6 to select the initial value. Two isolated
reference samples yielded (10000,10000,1,19) and (59901,59901,10,19).

### Summary binding and player count

101309E0 transfers current and previous scores to the common panel.
10130C15 scans 945 songs and four difficulties using the category
override, song item mask and record +140. A category 3 song admits
its first three charts. Signed-in entry also admits category 2 charts
subject to the fourth difficulty flag. A record or item unlock can
admit a chart independently. The higher signed value at +12 and +56
determines clear status. Bit zero at +36 or +76 determines full combo.

100ABE30 uses the level table at 10241BD8 to compute the progress
fraction. 100ABB20 and 100AB810 select HP and hit bonuses separately
from eligible equipment in groups 9 through 12. The native panel reads
titles, rank bonuses, properties and color constants directly from the
verified module. The account label is formatted only in session memory.
The optional event and ranking selectors still use their initial -1
values in the production adapter.

Run `python tools/verify_original_card_summary.py <rboriginalgamedata> <reflecbeat.dll>`
to compare the original loops and native calculations for guest,
signed-in and fourth-chart unlock scenarios. The 48 comparisons cover
the twelve counters, HP, hit, level and gauge for each scenario.
The script uses synthetic inputs in isolated memory.

10135620 shows playdata_in. 1013EB60 queues 1013EAA0 on the player
owner. That callback starts cmp_player and bg, selects menu 15 and
enables controls. After 30 ticks it queues 1013E9A0. Button edges are
consumed on the following update. Timer expiry overrides selection
with one player. 1013E880 exits through the out labels.

Resident checks exercise both language variants, label placement,
the 1P and 2P hit areas and animation completion. Signed-in preparation
at 100B0260, online submission and real card admission remain open.

### Mounted summary layers

100BF590 calls 101309E0 and 10135620 before the player choice. The
renderer uses the original 10132850 attachment order and the transforms
of the current `playdata_in` frame. 100741F0 resolves each composition
against its parent. The native composer carries the parent matrix,
opacity, blend and clip rectangles through the nested placements.

| Panel field | Parent placement | Submitted content |
| --- | --- | --- |
| +0x90, +0xd8 | `characard` then `characard_s` | Row 55 frame and the selected 160 × 230 portrait from `characard_s_00.ifs`. Missing characters select 999. |
| +0x94, +0x98 | `pastel` then `pastelcard` | Row 55 frame and the seven original row 68 sprites, including both arm placements. |
| +0x190 through +0x1a0 | Row 68 equipment | Player +188 through +200 select head, top, lower garment and arms. Both arm images use index 3. |
| +0x290 | `grade` | 10129660 selects one of five row 11 movies and stops on the grade modulo twelve. Values above 59 use the first movie. |
| +0xf0 | `class` | 101309E0 hides the mark for -1 and selects the numbered image otherwise. |
| +0xa4 | `pastel_lvgauge` | 10134F53 hides the marker. The attached movie retains its own frame from 101309E0, with a moving 130-pixel clip. |

The summary, grade and gauge each keep one sample in local coordinates.
The summary labels and sprites consume the same sample. Changing the
class or selected grade invalidates the corresponding geometry. Scene
release drops all three samples and the card texture handles. Live
counter substitutions and parent placement still run every draw.

Run `tools/verify_original_common_panel.py <rboriginalprocesses> <reflecbeat.dll>`
to compare 153 registrations and 76 grade selections. The latter runs
10129660 up to its return and intercepts the list reset, frame and stop
calls. The mounted `rboriginalresident --inspect <root>` pass checks six
summary changes for each language. It compares recorded texture bytes
with separate reads of the game archives, checks the seven avatar layers
in order, and verifies the moving parent mask, grade symbols, hidden
class, portrait fallback, gauge clipping and final texture release.
The integrated `--multi-guest` route uses current session data. These
checks do not establish device rendering parity or level-up playback.

### Tutorial and guest routing

1013E7C0 starts cmp_tuto and bg, reapplies menu 15, and enables the
four controls. The two active placements bt_tuto and bt_notuto bind
bt_yes and bt_no. Their transforms supply the hit areas. After 30
ticks the panel queues 1013E6C0. The first update enables the timer
unless event mode is active. Timeout takes precedence over a simultaneous
press and selects skip. Both choices play effect 195 and queue 1013DF20.

1013DF20 disables input and the timer. One-player guests queue 1013DD70
immediately. The two-player path waits for the out animation. The parent
reads completion on the next pass at 100BF6BA and copies the selection
to scene +0x438 and the player count to +0x43c.

* 100BF390 invokes 100BEBB0 for one player. Account +12 receives the
  existing guest result. 1008C790 applies item state 2 difficulty masks
  to eligible records in session memory. It checks the category and
  adjusted chart level via 1008DED0. The start owner queues 10147C50.
* 100BF410 passes the tutorial flag to matching admission at 1007C480.
  A successful dispatch queues state 1 for 1013DC30. Production matching
  is unbound. No peer, card identity or payment is generated.

Run `python tools/verify_original_tutorial.py <rboriginalprocesses> <reflecbeat.dll>`
to compare 107 callback ticks against the verified module. The three
cases cover yes, no and timeout overriding a yes press. Movie, menu and
sound calls are isolated. The resident tests separately sample the
original tutorial layers through entry and exit in both language variants.

### Single-player guest start

100BF390 polls the start owner before 10147BB0 advances its two callback
records. On tick zero 10147C50 dispatches 10145C40, which queues 10145360
on the embedded panel. This method runs in the same pass. It uses
100AF260 to query /coin/start with EA3 ordinal 32 selector 3.

* Admission leads to 100AFF00 and a local /coin/start or /coin/sfree
  event. The prepared cabinet cost is stored at scene +0xf4 and the
  inner panel queues 10144BD0. A local event dispatch failure is
  reported explicitly rather than advancing on an unrecorded debit.
* Denial or a failed query enters 10144D00. Ordinal 69 checks
  /opt/eacoin/slot1/player. State 2 requires ordinal 71 cancellation.
  That operation remains provider-bound. The panel queues 10144BC0.
* The owner publishes completion at +0x48 on the following tick. The
  third tick queues 100BF280 on admission or 100BEC40 on rejection.
  Both routes retire scene 32 through the process mailbox.

Run `python tools/verify_original_credit.py <rboriginalprocesses> <reflecbeat.dll>`
to compare three updates for each of five cases. The reference runs
100BF390 and 10147BB0 with isolated EA3 calls. The checks cover the
event path, order, callback records and result flags. They exclude
live debits, the cabinet credit mirror, bookkeeping and online payments.

### Guest session and cancellation

100BEC40 conditionally notifies the member service, resets the offline
network through 1007C100, releases an optional session owner and resets
the fade and render transition. The sound owner stops scene voices.
Cabinet +16 receives +48 and continuation reset 100911D0 preserves
padding byte +39. The outgoing parent argument is 4. Missing member
cancellation remains an explicit failure.

100BF280 calls 100BF1E0. The guest branch of 100BEF70 clears the six
account flags, copies the two 16-bit costs and samples the AVS clock
only when the 64-bit session timestamp is zero. Player +0xe0 receives
the starting stage allowance. 1008D5E0 then assigns session levels.

* 100AD7E0 selects sufficient grade samples. 100AD920 interpolates
  fallback values. 100ADFD0 weights the best personal accuracy by
  play count. 1008CF80 orders by level then descending estimate.
  The shared 100302D0 sort preserves the equal-pivot run. Level
  partitions produce 37 boundaries stored as per-chart indices in
  musicInfo +0x1ebe20 with 144 bytes per song.
* 100AE6B0 uses 12 guest-eligible rows from 102462E8. Phase gates,
  existing chart state and category determine whether a row applies.
  The account gate at 100AE570 excludes guest writes.
* 100954F0 resolves the cabinet region from the facility response or
  destination fallback. The native guest visit counters are transient
  and separate from the original parameter tree. 100AAA70 records the
  first visit as a type-5 episode in session memory. Continuation and
  member parameter updates remain open.
* Mode 16 and the tutorial route are published before the fade and
  parent return with argument zero. The isolated fixture tests removal
  at frame completion and selector 32 to 22. It does not run a live
  parent or establish display timing parity.

Run `python tools/verify_original_guest_session.py <rboriginalgamedata> <reflecbeat.dll>`
for 1,440 comparisons across four grades, including ties, with the
original sort and synthetic chart inputs. These are level assignments,
not full gameplay runs. The separate game-data oracle also checks
the existing hit-chart sort and session resets.

### Scene 22, caution

Factory 100032B0 allocates 88 bytes with vtable 102920A4. 100BE680
loads rows 27 and 28 in order (caution.ifs and caution_ja.ifs), creates
the 72-byte callback record at +72, and binds one level-17 movie at
+76. Display mode 18 precedes EA3 command 11/12 variable updates for
index 0 and, when account byte 28 is set, index 3. The test fixture
records these calls without touching an operational bank.

100BE650 invokes 1000DEC0 before the base scene update. 100BE520
selects menu zero, starts the movie at numeric frame index 13 and
requests a 40-tick transition. The wait ends when render +748 reaches
zero. State 2 queues exit only when its tick is greater than 120.
State 3 captures the outgoing screen and returns argument zero through
10068190. 100BE470 releases the movie and restores the TEST gate.
The native path also releases partially initialized packages on failure.

10077C20 captures the screen on byte +742, publishes +741, and uses
integer alpha 255 times remaining ticks divided by duration. The Metal
display copies the scene to the second target before presentation and
retains submitted sheets across process retirement. The simulator TEST
fixture exercises the overlay path. Its pixel checks read the first
target, so they do not prove final blended pixel parity.

Run `python tools/verify_original_caution.py <rboriginalprocesses> <reflecbeat.dll>`
to compare 164 state and alpha samples in isolated memory. The original
device, movie, menu and mailbox calls are isolated. A separate resident
check samples all 164 native frames against the mounted archives. The
fixture directly admits scene 22. Full application entry remains unverified.

### Scene 22 return and subsequent owners

100ED610 prioritizes playerInfo +0x70 and stops scene voices via
1006B1E0 before selecting 27. Otherwise account byte +24 and signed
count +32 select 24 when active and at most one, or 23 by default.
The fixture tests the selector and separately admits the three owners.

| Scene | Factory and vtable | Native boundary |
| --- | --- | --- |
| 23 | 10001900, 102922A4, 312 bytes | 100BB360 selects menu 1 and display mode 6. 100BAD90 loads 29, 30, 17, 18, 15, 16, then 1012FE20 requests 9, 13, 14, 10, 62. 10079B00 checks the selected character image. 100B9B70 registers the attachment descriptors at 100B9FC9 and initializes the unlock panel at 1012DFB0. |
| 24 | 10001970, 10292424, 216 bytes | 100B42D0 loads 69 and 70. 100B4300 binds four layers, two attachment records, three choices and confirm. The return argument zero selects 23. |
| 27 | 10001C40, 10292124, 80 bytes | 100BE400 requests rows 53 and 54, then 1015E140 visits the twelve entries at 1028DA4C. 100BE2D0 prepares both players. 1013AD50 binds the three tutorial movies. 1015E180 now reaches sound selection at 10163DE0. |

The mode information owner at +0x11c uses 101391B0 and 101393D0.
Four phase values select bounded image names from 1027C3BC. The
available entries are spaced 178 units apart. Native bindings cover
the six information movies and ten main movies, including the alternate
bt_shop export. See [Mode information pages](#mode-information-pages)
for page selection, close handling and remaining differences.

100B4270 waits for the 40-tick screen transition. 100B41C0 accepts
an unclaimed press or a counter above 300 and plays characard_select.
100B4010 consumes prior button edges. Confirm and timer expiry take
priority over changes to the highlight. Selection updates group 6 and
playerConfig +8 in memory through the observed 10085E90 branch.
The opening renderer places the child animation and confirmation
button at their named parents. Each hit rectangle is derived from the
current transform. The resident test samples 500 frames, including all
four hit targets, and checks archive unmount and texture release.

Run `python tools/verify_original_opening.py <rboriginalprocesses> <reflecbeat.dll>`
to compare the isolated callback records, selected character and
transition counters. The fixture supplies button edges and intercepts
movie and mailbox calls. It does not verify a live signed-in session.

### Tutorial stage participants

100BE2D0 resets the active stage in the six-entry stageResult owner.
It sets mode 6 and song 435 and populates two 320-byte records at
+0x334 and +0x474. 10080790 reads account, player, equipment, cabinet
and region data. 100AA830 sorts five ranking triples using 100AA7E0
and copies the first four. 10080AE0 uses descriptor 18 at 10284FD0
plus 18 times 24. Its four 100ABEC0 equipment draws share the live
game RNG and always include item zero. The final 92-byte option blocks
set both percentage values to 100 and the following word to 3.

Run `python tools/verify_original_tutorial_players.py <rboriginalgamedata> <reflecbeat.dll>`.
This compares 640 player bytes and the four final RNG words with a
synthetic session. The reference executes the original constructors,
ranking sort and equipment selection, with the prior stage reset,
facility, temporary vector storage and string operations isolated.
No tutorial song is played by this test.

### Mode information attachments

100B9FC9 binds four mode_info_s_icon buttons on the small information
layer. The button positions advance by 60 pixels. The visible count at
scene +0x12c controls the visibility flag at button +0x2c. 100BA16A
through 100BA654 register 17 more parts on the scene list. These
include the character image, its black shadow at opacity 50, six button
decorations, four thumbnail slots and four new indicators. 100BA6A4
uses the small-image pointers at 1027C3B8 (stride 36), independently
of the full-size presence checks at 1027C3BC. 1012DE50 constructs the
0x134 child at +0x120 with its list and vector proxy.

The host fixture checks the live button flags, layer handles, shadow,
thumbnail labels and list count before child allocation. The resident
fixture resolves the small texture name through the mounted package.
The next mode callback is 1012D560. Live rendering and interaction
remain unverified.


### Mode unlock panel

1012DFB0 binds two movie tables from package 13 at +0x64 and +0x6c.
The first holds eleven instances, and the second holds nine cover
instances. Slots use one-based native handles across the two tables.
The callback appends nine attachments, twenty parts, two captions
and three standalone text records to the list at +0x5c. The two mj
parts set +0xd4 to 3 and are tracked in registration order. The
icon at +0xc0 receives 0x80000001. The final control at +0xfc binds
item_set_bt and its touch label. See [Mode reward playback](#mode-reward-playback)
for the runtime behavior after the level-22 overlay.

Run `python tools/verify_original_unlock_panel.py <rboriginalprocesses> <reflecbeat.dll>`
to compare 55 descriptors against the isolated initializer. The
fixture substitutes allocation, font, movie and list helpers. It checks
the descriptor sequence and selected fields, not pixel parity. The
resident check resolves all twenty movie exports. Native jacket tracking
does not yet implement the global manager's live update and deduplication.

### Tutorial sheet and timing

1013AD50 creates the 0xe8 gameplay owner. 1015E180 dispatches
10160D40 to install the two 0x30 callback records and the method
table. The native music request uses the original mounted 2DX bank,
waits for the existing worker and checks for errors before sheet loading.
No audio is bundled with the application.

1014B650 reads /data/sound/ply2/rb6_tutorial_b.ply through the AVS
registry. Stage mode 6 permits unequal side counts. The active stage
timestamp supplies the seed, falling back to AVS milliseconds when
zero. The original version-20 loader and preparation paths are compared
by setting RBIOS_GAME_ROOT to the game root and running
`python tools/verify_sheet.py --tutorial`. The side-zero fixture
uses seed 41000 and compares 4,650 fields before and after preparation.
The real file contains 70 objects, 148 BPM and a duration of 116757 ms.
The initial 10149010 clock starts at tick -150 and ends at tick 7005.
The catalog timing option is independent of the duration. This path
covers the command-free tutorial, not other timing command sequences.

The next scene 27 boundary is 10163DE0. The dispatcher fixture
uses isolated music and chart providers and checks both failures.
It does not establish live music playback, audio synchronization,
tutorial completion or physical device performance.

### Tutorial sound selection

Scene 27 now executes the selection portion of 10163DE0 after the chart
clock is initialized. The stage owner at 10A71058 selects row +4 with
stride 0x6F4 and index +0x29BC (0..5, otherwise zero). Row +0 and +0x434
supply bank bytes +4 and +5. Row +0x3E8 indexes the four 14-entry tables
at 100B08B0, 100B0820, 100B0790 and 100B0700. 10163960 fills +8..+34.
The low byte of the pushed argument is the only byte tested at
10163993. Slot +18 stays at 0x2500 when the flag is clear and becomes
0x3AE0 when set. The expanded [sound trace](STAGE_SOUND.md) supersedes
the earlier inference from the nonzero upper bytes of the row pointer.

OriginalProcessesTests covers options 0 through 14, stage 5, index
fallback at 6, both flags and all twelve slots. The priming trace
below covers 10051CF0. Hardware playback remains unverified.

### Tutorial effect priming

10163DE0 scans two groups of five IDs with a shared previous value
(initially 0x2500). Each group ends with an unconditional call for its
separate ID at +30 or +34. The nine resulting calls use 10051CF0 with
CX zero. The native sound service locks the variation write (+2080C,
six bytes per key), current selection check (+20638), active voice
update (10051BE0) and existing 100539B0 playback path together.
The caller continues after a failed voice. 100B0A90 maps signed stage
+3F8 to the clamped decile level at bank +38. 1015E2A1 then creates
the 0x2C controller at game +50 with +28 set to -1.

An isolated local x86 run of 10163DE0 exercised options 0..14 with
percentages -1, 0, 9, 10, 59, 99, 100 and 110. All 120 traces matched
the expected zero writes, playback arguments and levels. Device volume,
playback and mirror calls were intercepted. OriginalSystemSoundTests
checks active and reloaded variant attenuation and rendered silence.
OriginalProcessesTests checks the nine calls and levels from -1 to 110.
Controller initialization at 101650E0 and audible gameplay remain open.

### Tutorial controller

1015E2ED calls 101650E0 with the sheet and catalog row 435. The native
scene owns a typed controller alongside the sheet and drops it first
during scene teardown. The catalog row is resolved by index. No Windows
pointer is stored in the ARM64 model. Only the prepared mode 6 route
with stage type zero and both difficulties zero is supported here.

For each side 10164160 and 10164630 reset player state, select the chart
side and resolve Just Reflec counts from the positive rule override or
the chart record. Mode 6 overrides +54 and +58 with 93 and 58. Descriptor
+358 (stride 320) indexes 10284FD0, with fallback 3. Byte +35C supplies
both CPU flags. 1015DE90 and 1015DE30 use sheet +58 minus +68 and +78,
consuming the application random stream in player order. 101554C0 uses
the stage scales, gauge limits, life floor and catalog/profile life level.
The controller rate at +24 starts at 0.9.

OriginalGameDataTests covers asymmetric counts and the resulting stream.
OriginalResidentTests --inspect checks the mounted chart and DLL tables,
70 CPU entries in total and levels 18 and 16. OriginalProcessesTests
checks ownership release at the next boundary. The two global bindings
at 12479294 and 12479290 and their consumer at 100A48C0 remain open.
No tutorial frames or device timing are verified by initialization.

### Tutorial stage and AFP pools

100A48C0 fills 53 signed entries at 12498330. 1015E30C uses the stage
timestamp, then a fresh AVS millisecond reading, then 77. The third
word at 1249840C multiplies by 77 below 1000 and divides otherwise.
1015DF40 installs player order 0,1 and 1015EEE0 selects controller mode
0 or 2 for the tutorial. Both mode-zero timing windows are restored.
The sound and controller owners remain scene-local.

10164A10 selects the stage side and effect package via 10164B80 and
10164BA8. The controller holds 37 parsed timelines and 844 independent
slot states. Each timeline comes from the mounted package, with side
colors and package 101 or 102 selected before lookup. The default
tutorial loads 101. No alternate package is substituted if 102 is absent.

verify_original_tutorial_movies.py takes the pinned DLL and the native
pool test executable. It compares 74 ordered requests across two settings
at 10067130 and checks both original capacity totals. Allocation and
per-instance virtual calls are intercepted. OriginalResidentTests --inspect
parses all default timelines. This does not verify rendering, per-instance
priority commands or live note animation. Next constructor is 10153C00.

### Tutorial display manager

10153C00 constructs the 0xB0 owner at game +58 through 101533B0.
The shared display base includes the list at +44 with its proxy and
sentinel. 10153E80 passes six 20-byte descriptors to 10066D20.
An isolated trace stopped at that call with package 34 gmbase_00
and gmparts at layers 76 and 21, then package 53 top_obj, switch_obj,
just_reflec and skip_bt at layer 24. All use creation option 1.
Only the first two are initially visible. BM2D parses the six exports
from mounted packages and retains their timelines until scene release.

The +A8 button uses movie six, owner zero, skip_bt and touch. Display
children at +64, +68, +6C and +70 use 1028E89C, 1028E494, 1028E6D4
and 1028E664 respectively. 1014F0E0 receives the selected chart side.
OriginalProcessesTests inspects the live button, side panel and list
links, and injects binding failure and fourth-child allocation failure.
OriginalResidentTests --inspect exercises all six actual exports.
The next child constructor is 1014CED0. Per-frame drawing, interactive
skip behavior and tutorial completion have not been verified.

### Tutorial display children and ready layer

10154051 through 101543D1 constructs all ten children before the first
virtual initializer. For stage type zero the final six entries at +74
through +88 use 1014CED0, 10152490, 10150190, the inline constructor
at 10154289, 10150DF0 and the inline constructor at 10154384.
1014CED0 embeds eight 0xD8 records, a 0xB4 caption, seven 0x4BC font
records and two 0x53C extended records in 0x33B4 bytes. CRT initializers
10184290 and 10188090 supply opaque black and white respectively.

verify_original_tutorial_children.py takes the pinned DLL and the host
process test executable. It runs the original constructors with zeroed
allocations and isolated array iteration. For tutorial side zero, 3,738
32-bit words match, including zero-filled fields. The list proxy and
sentinel addresses are excluded. This comparison covers initial state
only. OriginalProcessesTests also injects failure after all ten children
exist and checks teardown. OriginalResidentTests --inspect parses the
package 34 ready export at layer 24.

1014BC20 attaches the hidden ready movie and callback 1014BB40 to
child zero. Its priority command and frame updates remain open. The
next virtual initializer is 10150750 for child one.

### Tutorial damage, combo and judgment lines

10150750 creates two hidden package 34 damage timelines at layer 70.
The two 0xD8 attachments use damage_eff with the selected chart color
and its opposite from 1037434C. The native scene retains additive blend
metadata. Stage +424 feeds damage +74 and combo +8C. 1014EC50 creates
19 hidden package 36 movies, including two independent sets of five
line colors. The first eight and the earlier ready movie retain priority
0x80000001. 1014F640 binds both normal lines and backgrounds through
drawStageJudgmentGraphics, without top chips, and sets callback 1014F480.

verify_original_tutorial_children.py compares all 21 movie requests
at 10066D20 and the preceding constructor state. OriginalProcessesTests
checks both color orders across the normal and constructor dump routes,
plus rollback when line binding fails. OriginalResidentTests --inspect
checks actual movie exports and texture names. These checks do not
establish on-screen blending, priority or animation timing. The next
child initializer is 1014C440.

### Tutorial stage frame

1014C440 selects package 92..97 from stage +3EC (out of range selects
92). Scene 27 supplies mode 6 and difficulty zero. The frame begins at
(-15,0) on layer 22. Hidden danger and danger_eff use package 34 at 77
and 78. The small portrait atlas is loaded separately by 100B27A0.
BM2D opens /data/graphics_rb6/characard_s_00.ifs through AVS on first
frame binding and caches the unmodified atlas for the graphics lifetime.
This is lazy acquisition, not a verified match for the original load time.

Eight 0xD8 attachments begin at +9C. The two portraits use table
101AE930 (stride 36), center alignment, layer 23 and 144 by 94 masks.
Area strings use 10246FBC. Name, shop and title come from the two
stage records. The six ordinary labels, two extended labels and the
two title records receive UTF-16 text converted from the original CP932
bytes. The mode-six title comes from 10282768 or 10282778. The embedded
caption at +75C owns a separate style 15 label. The frame callback is
1014C2A0 and +33B0 mirrors stage +434.

A local isolated trace through 1014C8B0 intercepted movie creation,
position, part binding and formatting. Both sides selected round 06,
difficulty B, opposite player and orb colors and portrait masks at
(14,1245) and (609,1245). Characters 0 and 8 yielded Y offsets 37 and
-10. OriginalProcessesTests checks those fields and caption rollback.
OriginalResidentTests --inspect checks the mounted atlas, movies and
Japanese strings. Full Windows host tests passed. Frame rendering,
caption animation and Apple font layout are not established by these
tests. Next initializer is 10152210.

### Tutorial background and top chips

10152210 maps stage +3F4 values 0..2 to packages 98..100, falling back
to 98. gmbg_00 and gmbg_01 use level 79, center alignment and priority
0x80000001. Only the first starts visible. Stage +3FC supplies the level.
100290F0(80,1) owns one 120-byte primitive. Native BM2D reserves slot 8
for this layer and grows the table to 16 entries, preserving the eight
progress and temporary slots. This slot choice is a native convention.
The controller receives callback 10151EF0.

10150260 selects paired chips at X 128 and 640. Layout 2 or 3 also
enables X 384 in the tutorial. Stage +414 can suppress opponent slots.
10150200 and 1014FEC0 initialize each enabled chip with line_top_eff,
top_assist and three sprites. Local assist requires +418 zero. The
1014F930 callback and interleaved chip records remain scene-owned.

An isolated run to 10150395 checked all six slot flags for ten layout
and suppression combinations. OriginalProcessesTests covers partial
chip creation and primitive failure. OriginalResidentTests --inspect
parses package 98 and four default chips and checks progress handles
across growth, independent release and final primitive accounting.
StageGraphicTests covers the shared sprite calculations. Alternate
background packages, live drawing and assist animation remain unverified.
The next child initializer is 10152E60.

### Tutorial score, gauges and shutter

10152E60 hides the eight base score placeholders, assigns the two
side-colored score parts and reads the integral tutorial maxima at
battle +48 and +4C. 10150ED0 imports stage +434 and +404. Its list
contains four movie attachments, one clear gauge, ten JR slots, 25
judgment labels and digits, and five achievement-rate parts. 10151311
uses the game base as the clear gauge parent. Its child frame limit
comes from the mounted cl_gauge export. 10150530 creates the hidden
shutter. After all ten initializers, 101543DF creates the 512-entry
pointer array. Partial cleanup handles each owned path and list node.

verify_original_tutorial_gauges.py takes the pinned DLL and the native
process test executable. It compares 45 ordered attachment requests
for side one with four chips, white rate digits and initial zero score.
The oracle intercepts allocation, list calls, formatting, movie services
and zero-score float conversion. It does not establish nonzero rounding,
animated gauge values or pixel parity. OriginalResidentTests --inspect
checks mounted score and gauge exports and initial textures. Process
tests inject empty clear-gauge, partial JR and digit failures. Next
display allocation is 1015444C.

### Tutorial display pools

1015444C allocates the +90 owner. 10148840 initializes 5 x 10 x 2
inactive children, each with its own list. The +94 owner uses 10147FB0
to populate both sides of indices 0..8, 16..24 and 28..34. 10148150
inverts the side argument for 100A53C0 and snaps wall X to the field
edge. OriginalProcessesTests checks the sparse table, defaults and
rollback during both pools. verify_original_tutorial_children.py runs
100A4C90 and 10148150 and compares all 50 coordinate pairs.
The +9C owner starts with six slots. Initialization at 100069C0 and
per-frame use remain open.

### Tutorial effects and stage manager

100069C0 creates six 0x12C children. Each 1015CF30 call owns two
inactive 0x78 panels and a 10005AC0 array of 32 particles. 1015C870
selects eff_just_red_00 and 1015C720 hides it. BM2D retains 192
scene-local sprite records. The [particle update](GAME_PRESENTATION.md#particle-emission-and-release)
now publishes the active subset, including detached fades. 101483C0 allocates both sides of six lanes
and 101484D0 selects their coordinates using laneX and laneY.
10157DF0 initializes 640 records at +28 with stride 40 and five
zero counters. 10157EA0 selects scale from stage +400 and 102924C8.

Process tests inspect all lane records and manager defaults and inject
spark, lane and note-owner failures. Resident inspection checks the
mounted texture and sprite capacity. Rendering and animation remain
unverified. Next call is 10005DC0 for the 256-slot note pool.

### Tutorial note pool

10005DC0 constructs 256 slots. Each 1015ADA0 / 1015B7B0 pair allocates
a motion record (100A4080), a display controller (101563C0) and five
inactive panels in field order +2C, +30, +34, +24, +28. The controller
reads stage +408 and the note reads +414. Each note binds 1015B3F0.
The ready flag at pool +464 follows the last slot. Cleanup accepts
partial construction, including a failed display part allocation.

verify_original_tutorial_notes.py takes the pinned module and process
test executable. One isolated zero-stage constructor trace supplies the
expected initial record for each native slot. The comparison covers
87,808 non-pointer words across 256 slots, excluding list addresses.
It checks linked owners for presence only. Active note updates and
rendering remain open. The next pool starts at 10005FA0.

### Remaining tutorial object pools and return to the scene

10157EA0 calls 10005FA0 for 128 inactive panels, 100061D0 for 34
long objects and 100063B0 for 32 switch objects. 1015C540 creates two
subpanels and three sprites per long object. 101574C0 creates 49
subpanels and one tail sprite per switch object. The initial artwork
and sprite parameters are retained by BM2D. A 162-entry queue and
200 reserve panels (10006620) precede the stage +408 option copy.
The existing display service records mode 12 and the clock start.
1013AD50 binds tutorial_end_bt to movie three and disables it before
installing callback 1013AC80.

Process tests cover counts, ordering, partial allocation failure and
sprite creation failure. Resident inspection checks the initial texture
names. Display service timing, active sprites and button response still
need frame comparisons. The next call is 1015E530 from 1013AC40.

### Tutorial activation and combo line placement

1015E530 enters 10160E00. Reset the clock to -150, clear the sheet
cursor and per-object flags (10149790), and halt only music stream zero
(100522F0). 10165010 preserves life and stage parameters, copies the
displayed gauges and rebuilds both CPU sequences in shared stream order.
101538D0 starts with ready, damage, combo and normal line resets.

1014A130 walks the prepared objects backwards, including hold and switch
durations. 1014F220 places up to five lines per side with alignment 3,2,
opponent rotation pi and unused positions (-100,0). Tests cover selective
stream stop, score and RNG reset, a long-note tie, unused positions and
the mounted tutorial chart. The [award panel](GAME_PRESENTATION.md#full-combo-and-excellent)
uses these anchors during the mounted guest stage.

### Initial tutorial activation

101538D0 resets the frame (1014C370), background, top chips, score,
gauge parts, shutter and skip button before dispatching phase zero.
1015E530 performs two display passes around the 10157810 pool reset.
The native path assumes newly constructed, inactive slots. An isolated
run of 101591D0 on a fresh note and its linked records changed only
note +11C to 40. This optimization does not cover reuse of live slots.
Long sprites are hidden, the queue cleared and 10160800 scheduled.
The game reads stage +43C, +434 and +11C before the second display pass.

Process tests check callback order, both title flags, phase transitions
and cleanup at the phase-three update boundary. Resident inspection
exercises the mounted display graph. The first 100BE130 update and
on-screen output remain unverified.

### First tutorial pre-roll callback

100BE130 enters 1013AEF0. Before the timing trigger, the end button
is disabled and opacity is zero. 1015E120 and 10160510 dispatch the
pending 10160800 callback through 10008D60. The initial mode-six
branch acquires movies 5, 9, 6 and 10 at (0,1360) on paired slots
0, 3, 4 and 7, then 101535F0 seeks the ready export to start.

Process tests check the four slot bindings, queue occupancy and movie
state. Resident inspection resolves the mounted ready label. This
covers only the first pre-roll dispatch. Completion polling at 1013AE70,
subsequent clock and input updates and screen output remain open.

### First display update inside pre-roll

Correction to the previous boundary: 10160D14 calls 10153D20 before
10160800 returns. 1013AE70 is later in the caller. The pending methods
for ready, normal lines and top chips commit through 10008D60. The
ready movie seeks frame zero after the start label. The line and top
ramps advance to 2. The caption counter increments through 10129020.
10151EF0 samples the first background step at (384,680) before
10152120 advances the ramp again. The ordinary mode-six frame has
no danger threshold. The [life warning](GAME_PRESENTATION.md#life-warning)
uses the selected life gauge for the other modes.

Process tests verify the callback order, ramps and caption state.
Mounted inspection exercises the timeline changes. No completed
frame or pixel parity is claimed. The active score child next invokes
10152600. The subsequent gauge, queue and completion calls remain open.

### First tutorial score and gauge update

10152E10 calls 10152600 even with the tutorial score hidden. It copies
both displayed scores, combos and miss counts before checking +15.
10150BF0 copies five local judgment counts, selects performanceScore(0)
for mode zero, and splits each displayed JR meter into five 100-unit
targets. The 10065BB0 interval and step apply to attached JR slots.
10073E30 skips interpolation when its named placement is absent.

Mounted inspection checks the frame-zero attachment mask 0x21F:
four parent movies and slot zero on each side. The dispatcher fixture
uses nonzero scores, combo, misses and asymmetric meters to check target
selection and interpolation. Only the initial exported placements and
translation are resolved here. Later display-list changes, full transform
composition and visible score drawing remain unverified. The next call
is the skip button update at 10153E0F, before queue processing.

### Tutorial pre-roll through phase zero

10153E0F updates the parentless skip button through the hidden branch
of 1005DB70. 10006BC0 sorts live effect references before 10148940
tests movie completion and returns finished slots. 10153840 removes
inactive entries. The [live judgment path](GAME_PRESENTATION.md#judgment-text-and-hit-effects)
now uses this queue for the grade and impact actors. Native tokens give
deterministic allocation order. 1013AE70 and 1007C390 use the offline
network flag at +3274. Live session polling and the exit transition
are still separate unimplemented paths.

10160800 queues substate one at age 30 and 10168BC0 starts a 40-tick
transition. The dispatcher tests exercise 74 pre-roll updates, queue
release, the hidden prompts, offline polling and an early finish.
The next phase change is 1015EB20. Tutorial exit at 100BE13E and the
timing trigger at 1013ACE0 are not yet implemented.

BM2D submits visible tutorial timelines and the four pre-roll effects
through BootFrame. Rotated rectangular masks clip projected geometry
with reciprocal-W texture interpolation. Mounted inspection separately
samples 74 frames, verifies nonempty commands, UV bounds and finite
coordinates, and checks one submission per update. This does not test
device pixels or prove the complete scene: dynamic labels, portraits,
standalone sprite submission and later-frame gauge placements remain
incomplete. No device or live network verification was performed.

### Tutorial ready phase and play transition

1015EB20 schedules the two callbacks and notifies the display children.
1015EF50 selects multi-touch with distance 70, clears the preceding
sample and disables the menu ripple path. 1014BDB0 restarts ready,
requests effect 131 at frame index 10, then hides the movie at its last
frame. 1015EAAE requests phase two on the following update boundary.
10163B00 restores the selected level for each group of five variants
and its extra variant. Repeated entries are intentional. 1015FC60
resets the sound request fields before 1015FAA0.

The process fixture advances through 74 pre-roll and 131 ready updates,
checks one cue and twelve ordered volume writes. Mounted inspection
checks all 131 ready indices and 205 nonempty frame submissions.
Sound tests cover selected and unselected variants with no retrigger.
The isolated dispatcher does not install the physical touch owner.
Device contact continuity, per-frame pixel parity and audible music
start remain unverified. Next boundary is 1015FAA0.

### Scene 27 playback and exit

The tutorial now runs beyond 1015FAA0. It uses the prepared chart,
the two existing player and CPU records, battle parameters and the
application RNG. StageSession accepts one already-associated contact
snapshot per logic tick. It does not seed another opponent or run
another nearest-contact search. The original stage mode selects mode
six scoring. The scene owns completion even after all actors drain.

| Original call | Native behavior |
| --- | --- |
| 1013AD50 and 1007C390 | Clear the prior completion bit and session counter on entry, poll the local session on update. |
| 1015FAA0 and 10053320 | Start stream zero at the sheet timing threshold once, centered, and select display mode 14 or 13 at half the initial BPM. |
| 10051960 and 1013A9C0 | Read the front stream sample cursor in milliseconds and seek the movie when the error reaches two ticks. The logic clock remains monotonic. |
| 1013ACE0, 1013AC80 and 1013AEF0 | Start the tutorial and end-button movies, ramp opacity over 15 ticks, test the prior press, and switch local control at auto_off. |
| 1015FC60, 10160620 and 1015DF70 | Advance active notes, dispatch judgments, launch initial objects, and publish the presentation snapshot. The live path uses the existing StageSession actor pool. |
| 10158910, 1015E7C0 and 10163CE0 | Drain local and chart-timed rival cues through shared lanes, then update the held-note loop. |
| 100BE130 and 100BE230 | Stop scene voices, request the original dummy bank, prepare the capture transition and submit the return destination. Clean up the session and resume the menu loop. |

BM2D resolves the tutorial, notes and long-object textures through
mounted packages. It shares the scene movie pool with the note presenter.
The field uses the original line assets, portrait atlas and clipping
rectangles. Player text anchors and the mode-six caption come from exported
placements. The end button takes its hit area from the current tutorial
display list. The inactive button cannot claim an early press.

#### Verification

On Windows, after building the host tests, run the following with the
original library root in RBIOS_GAME_ROOT. The private asset path is not
embedded in the project.

```powershell
.build/rboriginalresident.exe --tutorial $env:RBIOS_GAME_ROOT
```

The isolated dispatcher enters scene 27 directly. It uses the mounted
original resources, the GDI comparison font device, an in-memory graphics
recorder, a 735-frame stereo pull per tick and a local completion provider.
The test injects contacts into cabinet frames after auto_off. It does not
exercise UIKit, network services, a physical cabinet or the preceding
Release boot path.

- The export contains 6905 frames and auto_off is at 4368. The test
  completed 7055 play ticks including the 150-tick lead-in, and submitted
  7260 nonempty frames including pre-roll and ready.
- First note creation occurred at tick 542. The run created 70 chart
  objects and processed 186 judgments. Eleven injected ordinary-note
  presses after the handover received grade zero. The independent
  no-input run recorded local misses.
- The stream cursor reached 115066 ms. The fixture counted 41 cue
  requests and two matched hold starts and stops. Separate tests cover
  loop wrapping, selective stream stop, failed playback, early and valid
  end-button presses, and a delayed audio cursor.
- Stage resources returned to baseline except for the active font atlas.
  Final graphics shutdown released that atlas. Both 2309-chart side runs
  with two input modes matched the previous native logs for 9236 runs.

This is a host integration result. Pixel parity, evolving gauge masks,
all original special effects, physical audio latency, frame pacing and
device touch accuracy remain unverified. Full Release entry, later
stages and online validation remain open.

### Mode overlay and entry after the tutorial

1012D560 receives layer 22 and the CRT color at 12484424 (opaque
black), allocates one 120-byte primitive, and calls 1012D4C0 to hide
the overlay. Mode and tutorial ownership are mutually exclusive.
100B9AA0 resolves the information icons and new marks. For a guest,
the parameter map starts empty. Seen pages update the volatile guest
parameters at 9 and 68. Loading a remote player map remains open. 100BA82E only clears a provisional default
character when starter one or two has already been acquired.

100B9590 dispatches 100BB240. The first update disables seven buttons,
clears the completion latch and starts the 40-tick transition. At zero,
sound slot 92 is requested once and 100BB1A0 is queued. BM2D uses
the original mode, button, information and character packages. The
normal and shop variants both submit the entry sequence. The following
sections cover unlock collection, mode selection and information pages.
The transition into a playable song list remains open.

verify_original_mode_entry.py takes the pinned DLL and the host process
test executable. The isolated trace runs 1000DEC0, 100BB240, the overlay
constructor and its initial visibility method. It compares 41 callback
states, seven button flags, transition counters, the cue count and
overlay fields. The allocator, audio call and user layer factory are
intercepted. The native resource fixture runs 41 draws for each variant,
checks uploaded texture handles and verifies teardown. These checks are
separate from scene 27 and do not demonstrate Release boot or pixel parity.

### Mode unlock collection and offline selection

Scene 23 calls 100BA880 once when the entry timer has drained. The native
implementation keeps the game data in memory. It makes no AVS file writes
and does not construct a player identity.

| Entry | Restored operation |
| --- | --- |
| 10086550 and 100A7700 | Visit pending 16-byte announcement records by group and serial, check the category or item restriction, clear +12 and set +13 on acceptance. |
| 1008B1B0 and 1008B170 | Decode item_ctrl/data into the volatile auxiliary list. An empty update leaves the last list in place. Ignore card_only grants on a guest. The live service feed remains open. |
| 100A7670 and 100A7570 | Apply each batch after collection. Update song charts and last song selection, merge item masks, and use signed maximum for group 13. |
| 10085E90 and 1008C790 | Mark changed 24-byte items and update their timestamp only when the parameter changes. Check each chart against its level and override. |
| 1012DD40 and 1012D8E0 | Apply automatic title placement and deduplicate the display list by group and ID. Each 20-byte notice carries group, ID, parameter, extra value and flags. |
| 100BAD15 | For count 5 and multiples of 10, advance key 38 by up to eight using the tagged rows at 10365078. |
| 100BB1A0 and 100BB090 | Empty lists advance to local acknowledgement. A nonempty list enters the unlock panel at 1012FE70. 1012EF40 selects its movie and binds the current record. The parent waits for +0x125 before resuming. |
| 100BAE10 and 100B93F0 | Gate seven controls on menu state, branch flags and countdown. Consume presses on the following callback and apply the timer default. |
| 1007C1D0 and 1007C240 | Local mode stores the chosen value and consumes the completion latch. The network path with a live peer remains unavailable. |
| 100B98F0 | Disable controls, submit the local mode event, stop prior audio, request confirmation and voice cues, then return after age 60 with a capture transition. |

| Selection | Return argument | Voice slot |
| --- | --- | --- |
| Normal | 8 | 97 |
| Shop | 7 | 100 |
| Reflesia | 10 | 98 |
| Class | 9 | 99 |

The mode information branch at 10139FD0 returns to selection when
the panel finishes. The return arguments alone do not validate the
subsequent scene owners. No live matching, server acknowledgement,
payment or account writes are exercised by the tests.

#### Verification

- verify_original_mode_unlocks.py runs the pinned 100BA880 code with
  isolated storage, clock and vector helpers. Five snapshots compare
  345 fields covering both batches, item ownership, title placement,
  announcement flags, selected charts and parameter 38.
- verify_original_mode_entry.py checks 41 initial callbacks, then 344
  updates across four local selections and timeout. The second trace
  uses an empty unlock list, intercepted POS and sound calls, and
  controlled press edges. It verifies callback changes, counters and
  button flags. Original branch destinations and voice IDs are checked
  separately in the oracle.
- On Windows the optional --tutorial inspection reuses the mounted
  resources and game data after scene 27 retires. It admits scene 23
  separately with a loopback-only network owner, a menu fixture and an
  in-memory event recorder. The three visible button centers are derived
  from AFP placements. Each selection submits 110 frames and releases
  the mode layer. These are isolated dispatcher roots, not a Release
  boot-to-selection test.

### Mode reward playback

Scene 23 runs the nonempty child from 100BB1A0 after collecting the
20-byte rows at +0x110. Each row contains the group, index, parameter,
linked difficulty mask and flags. The range ends at +0x114, the cursor
is at +0x11c and +0x120 counts rows presented. +0x124 marks closing and
+0x125 reports completion to the parent on its next update.

| Original code | Native behavior |
| --- | --- |
| 1012D990 and 10008D60 | Commit the pending callback and substate, dispatch, advance both counters and latch an unclaimed down edge in +0x132. |
| 1012FE70, 1012FC70 and 1012FD60 | The first row accepts the prior press from age 80 and expires at 340. Later rows use 40 and 300. Cue 202 starts a presentation. Reusing slots 0 through 2 selects the change label. |
| 1012D7B0 and 1012EF40 | Eight layouts use package 13 with the localized fallback. Bind song, character, equipment, title, stamp, clothing, cover or return-count parts in the AFP display list. |
| 1012DC60 and 100891E0 | The item_set_bt placement supplies the affine touch area. Equipping once consumes the press, disables the control and requests cue 206. Groups 1 through 5 update volatile player configuration at +0x88, +0x54, +0x8c, +0x90 and +0x94 respectively. |
| 1012DAC0 and 1012DBE0 | The last cover waits for player eight, starts reflesia_open_02 and gives the reveal its own skip and expiry interval. Cue 195 accompanies the main out label. Only the main movie end retires the panel. |

The character table starts at 101AE91C with 36-byte records. Item
icons use +16 of the 24-byte records at 1024F778. The title templates
at 10279D78 and 10279E30 contain CP932 text and RGBA color runs. The
catalog at 101B4198 supplies song names, artists and jacket keys.
1008E130 selects the fourth jacket for an isolated white difficulty.
The native adapter reads the requested IFS through the mounted file
system. Row 9 belongs to the resident bank. Scene teardown releases
the scene texture handles. No player archive or account writes occur.

#### Verification and differences

- The playback trace in verify_original_unlock_panel.py executes the
  original dispatcher, method changes, record indexing, slot selection,
  equip and exit logic for 188 updates. It compares counters, pending
  methods, cursor, flags and cue counts with --unlock-playback. It
  substitutes the AFP controls, resource attachment, sound output,
  input and equipment sink. It checks the exact request to 100891E0.
- The process fixture also exercises the first-row timeout followed
  by the last cover and a second timeout without a touch. The font
  fixture checks color changes and restoration inside a centered line.
- The --tutorial inspection includes 18 fixture notices spanning all
  15 groups, both character exports, the original 4k02 jacket, button
  geometry, cover playback, exit and release. It uses the mounted data
  with a host rendering device. It does not establish pixel parity,
  every catalog jacket, live card grants or iPad touch latency.
- The global jacket manager, text fitting, exact submovie transforms,
  sound timing on a device and transitions between every pair of
  announcements still require original runtime captures. Release
  hardware admission remains independent of the fixture.

### Mode information pages

100BAE10 accepts a thumbnail press at 100BAF4C. Scene 23 transfers
control to the child at +0x11c and waits in substate 2. This path
leaves the mode choice unsubmitted. The child can also receive the
parent's final countdown request at +0xcc.

| Original code | State and side effects |
| --- | --- |
| 10139FD0 and 10139E30 | Validate the page against +0xc0 and the 83 rows at 1027C3B8, set +0xc4, clear +0xcc and +0xcd and bind the selected image. An unavailable page sets +0xcd immediately. All voice counts at row +8 are zero in the pinned module. |
| 10139060 and 10008D60 | Dispatch the pending method and substate, then sample the close and thumbnail controls. The five hit regions come from the original AFP transforms. |
| 10139C00 | Request slot 214, wait for a close or page change and ignore the current page. A new selection requests slot 217, sets +0xce and plays start. At change, 10138EE0 selects the new image and 10139B50 marks it seen. |
| 100AB090 and 100AB110 | Update and read the guest bitsets at parameters 9 and 68. IDs above 82 are ignored. No new player data is stored on disk. |
| 10139350 | Send the out label and request slot 215. Set +0xcd when the parent movie reaches its last frame. The selection owner resumes on the next callback. |

Package 17 supplies mode_info, four mode_info_s_icon instances and
bt_close with the regional fallback. Rows 15 and 16 supply the
thumbnail and large textures. The thumbnail centers are 178 units
apart. Seen markers disappear in both the child and the main layer.

#### Verification and differences

- verify_original_mode_entry.py compares 40 updates with --mode-info.
  The pinned dispatcher, selection, page switch and exit branches run
  against controlled AFP, sound, button and guest-parameter services.
  The trace checks methods, counters, slot selection, flags, cue order
  and the two visited page IDs. A separate native fixture exercises
  forced close in the final countdown.
- --tutorial submits 94 frames with mounted original images. It checks
  the close and two thumbnail areas, the frame-four image change, the
  twelve-frame exit and teardown. The guest parameter tests cover the
  32-bit and 64-bit boundaries, repeated reads and the upper limit.
- Button highlight timing, sound mixing on hardware, remote player
  parameters and pixel parity need further comparison. These checks
  exercise isolated scene 23. They do not bypass the normal device
  check or establish entry into the destination scenes.

### Battle flow and music selection loading

The normal path returns 8 and the shop path returns 7 from scene 23.
Both are level-4 owners with 56-byte records. The initial zero argument
does not mean that the application should dispatch scene 25 directly.

| Flow | Factory | Tag | Attach | Exit |
| --- | --- | --- | --- | --- |
| 7 CLocalBattleModeFlow | 10001600 | 1028CFB4 | 10178970 | 10178990 resets the existing offline session |
| 8 COnlineBattleModeFlow | 10001680 | 1028D01C | 10170620 | 101705A0 returns without a network call |

100ED0E0 reassigns session levels through 1008D5E0, clears the round
and six opponent slots and copies 70 words to 1247C580. The new layout
includes the embedded configuration at +0x18, second block at +0x98 and
three filter groups at +0xf8. The mode is mirrored at stageResult
+0x29c0. Unassigned padding is zero in the native owner.

1006ABF0 advances +44 on the first update. The next update invokes
1006AC90, stores the first selection at +48, calls the preparation
method and posts the child request. 100ED060 returns 25 in both modes.
On resume, a nonzero argument overrides 100ECFC0. The ordinary sequence
is 25, 35, 37 and 26. The continuation byte at stage +297 controls
the next round. 100ECF40 increments the round modulo five and the stage
cursor modulo six. The local and online continuation decisions differ
at 10178930 and 101705B0. Only the first child is admitted in this
increment. The special battle setup at 100ED1C9 remains open.

#### CMusicSelect2Scene

| Entry | Recovered behavior |
| --- | --- |
| 100019E0 and 100E3220 | Allocate 544 bytes with tag 1029090C. Initialize the callback state, component list, embedded button, 30 filter bytes and empty tree with an independent sentinel. |
| 100E5680 and 100AA4D0 | Request menu 2, select background package 3 and set the first-play timer to 1200 ticks when applicable. Evaluate the 348 records at 10365074 with the AVS UTC month, account seed and parameter 38. The shuffle uses its own generator. |
| 100E41E0 | Snapshot the two player configuration blocks, decode the filter bits, read the live song and difficulty and derive the stage type at 100AF850. Allocate 19 child owners and their list, vector and button dependencies. |
| 100E4655 and 100B2880 | Request 21 registered packages in order. Reuse the resident menu and mount the fifteen small jacket banks once per graphics lifetime. Scene packages and the jacket cache have separate lifetimes. |
| 10120390 and 100ADEB0 | Build 945 song flags and 3780 difficulty flags using the catalog ID, category and level overrides, record state, stage restrictions and the 7 by 3 limits at 102924E0. |
| 100E7380 and 1010CE60 | Bind the first eight song-list and three matching exports from packages 42 and 44. Resolve the main marker and attach the match close button. |

The dispatcher allocates the child graph before starting the AVS task
so the host allocation registry stays on one thread. The task loads
mounted images. The dispatcher publishes chart eligibility after the
task completes. The original worker performs these operations together.
A missing package is reported at the failed row. The original row loop
breaks and continues into jacket handling. The native reader uses its
existing synchronous mount inside the task for the jacket banks.

#### Evidence and limits

Run `python tools/verify_original_battle_flow.py <reflecbeat.dll> <rboriginalgamedata> <rboriginalprocesses>`
with the original PE and portable test executables. The oracle runs the
pinned callbacks in isolated memory. Three controlled entries cover
normal, local and alternate cabinet state, different months and rounds.
It compares the selection constructor after the common 44-byte prefix,
the 280-byte setup before and after applying configuration, selection
flags, chart availability, 54 worker allocations including normalized
pointer targets and offsets, and the 21 image requests in order. It
substitutes common process attachment, AVS calls, heap, player parameter
access, vector reservation and image providers. The session level call
is checked separately by verify_original_guest_session.py.

The portable process tests include allocation, row-load and jacket-load
failure. The optional --tutorial test starts separate roots for 7 and 8
with the mounted original data, the existing AVS tasks, guest data and
a loopback-only driver. Both reach the AFP binding and clean up. These
roots do not exercise admission from the live cabinet boot.

The shared pool under 10120910 and the initial folder are covered
below. The remaining display-list attachments, scrolling, difficulty
input and subsequent play scenes remain open. The live ancillary owners at 12477E7C and
12477DDC are not bound. Neither local mode nor the named online flow
claims a real server connection or a successful hardware check.

### Music panel pool and initial folder

The scene 25 path under 100E7380 now enters 10120910. In the pinned
build the shared view pool has 60 entries. The folder owns a separate
array of 3780 chart records. A view can be recycled without moving the
chart records.

| Original code | Native state |
| --- | --- |
| 10125EF0, 10009160 and 10009240 | Allocate a four-byte count followed by sixty 204-byte CMusicPanelView instances. Construct the lists before attaching the movies. The head points at the first record and +200 links to the next. |
| 1011EC40 and 1011DA20 | Bind six package 42 exports, eight image parts, two style-13 captions and one button per view. 1036C9B8 supplies the four button rectangle fields. Register the mjs part in the small jacket list. |
| 101237A0 | Bind two package 44 clear-mark movies, the card_clear composition and a static mark. Each panel has eleven registered child components. |
| 10125CC0, 10125A60 and 10125BB0 | Construct the 0x99c24-byte folder with 3780 records of 124 bytes at +9072. Bind card_all from package 42 and read the grid from card_00, card_01 and card_03. |
| 10124650, 1011DE50 and 10125E00 | Rebuild the free list and detach view assignments on reset. Release the pool with the last folder, including partial allocation failures. |
| 1011F940 and 10120910 | Copy the two played flags from the four banks of 945 music records into song-major order. The guest has an empty rival list. Populated rival data at 10082660 is still unbound. |
| 101200F0, 1011FAA0 and 1011FCC0 | Fill 43 masks at catalog +9, each with 945 rows of four bytes. The summary beginning at +192804 counts matching entries. Apply group bits, series, My List, level overrides, clear flags and the selected score bank. |
| 10120630, 1011F740, 1011F430 and 1011F620 | Build the initial category 34 list without a play filter. Resolve chart fallback, clear state, achievement rate, miss count, title and artist sort groups, release age and series. |
| 10125480, 10123E80 and 10123DC0 | Sort mode 7 uses group, music alias order, descending song ID and then difficulty. Write the sorted position to +32 of each chart record. |
| 10124720, 10125180 and 10124C10 | Fill the three-row grid and group ranges, aggregate grades and miss counts and find the initial selected index. |

The native button rectangle is copied from the four fields 18, 22, 308,
140. The mounted AFP placements yield a horizontal step of 328, vertical
step of 154 and origin (-4,774). The 480 instances share parsed timelines
and retain independent playback and visibility state. The grid is the
481st movie. Native folder links use offsets from the start of the
folder to avoid truncating the original 32-bit references. The song
field stores the one-based catalog index.

#### Verification and remaining differences

- `python tools/verify_original_music_panels.py <reflecbeat.dll> <rboriginalprocesses>`
  compares the complete normalized contents of 1983 allocations, including
  the folder. The original module runs its own constructors, free-list
  linking and re-entry guard. The fixture supplies memory, movie handles,
  string helpers, the space advance and three marker positions. The host
  integration separately reads those positions from the mounted AFP.
- `python tools/verify_original_music_folders.py <reflecbeat.dll> <rboriginalgamedata>`
  executes the original category loops, score and level helpers, CRT
  sort, grouping and index lookup. It supplies a clock and memory clear
  and isolates the previously tested view reset. The four deterministic
  cases compare the normalized catalog and folder buffers, including
  every mask and grid entry. Three cases each have 611 entries and the
  last has none. The counts belong to the controlled record inputs.
- The process tests inject allocation failure inside the panel bindings
  and at folder creation. They check that the task, scene children,
  proxies and sentinels are released. The guest resource inspection
  follows both flows 7 and 8 and verifies that the sorted references
  resolve back to their category masks.
- CMusicInfo +56 at 10121930 is covered below. Live
  panel assignment, scrolling, track preview, input and transition
  into gameplay remain open. No replacement list is shown. The native
  integration uses a single folder owner for this first visit. Additional
  concurrent folders, other sorts, rival service data, original display
  capture and iPad behavior have not been verified.

### Music information, detail score and friends

The first folder build returns to 100E7380 before input polling. The
music information, detail score, friend list and player window owners
are at scene offsets +188, +192, +196 and +200. All four are allocated
by the load worker path before their binding callbacks run. The
recommendation owner is at +248.

| Entry | Behavior |
| --- | --- |
| 10121930 and 10121260 | Bind nine package 42 exports at levels 54 and 55. The main_decide_bt_cmp instance belongs to main_decide_bt. Four main_dif instances use distinct title and base replacements. Each resolves its own main_dif_select_eff child. |
| 100741F0 and 10066550 | Resolve the eight named attachments before suppressing the original markers. Preserve the placement origin, affine matrix and opacity. The two movie buttons, jacket and four difficulty buttons retain seven independent hit regions. |
| 101294D0 and 10074C30 | The title and artist use two style-14 captions at level 54. The BPM display has separate single-value and range markers and four scroll-number owners. |
| 10122F60 | Bind detail_score at level 45. The initial hidden score component has four number groups for score, miss count and skill, plus the achievement rate and two Just Collection groups. Fractional digits use the alternate glyph family. |
| 10113130 and 10112ED0 | Read the current player first, then at most seven active friends from 28 in-memory rows. The empty-name fallback comes from 10240704. The current session parameter selects the ordering. |
| 10113670, 10113D80 and 10112DD0 | Read the friend_card placement, construct the scroll hit region and eight independent card owners. Each has three movie exports, three digit groups, a portrait, a label and a button. The 165-unit horizontal spacing wraps at 1320. |
| 1011B120 | Initialize the player information callback at level 29. |
| 10084700 and 10084660 | Read two five-entry recommendation ranges from the pickUpFriend owner. Store owner-relative offsets in the two vectors at +236 and +260. Empty input produces empty lists. |

#### Verification and differences

- The --music-info comparison in verify_original_music_panels.py runs
  the pinned constructors and callback bodies for the information,
  score and friend components. It checks ten movie descriptors against
  the native table and compares 347 normalized blocks, including the
  attachment list nodes, button records, glyph families, nested vector
  references and the guest row. It uses an isolated guest, controlled
  clock, hidden parent, unit space advance and substituted AFP services.
  The oracle also checks the original texture requests. It does not
  render the original Windows frame.
- The --tutorial resource inspection takes both battle paths through
  the new callbacks. It loads original AFP exports, verifies texture
  replacements and derives the hit regions from the transforms. It
  tests an unclaimed and a claimed point at each of the seven centers.
  The friend marker yields (289,57) and height 310. These checks use
  the host rendering device. They do not measure actual touch latency.
- The process fixture injects allocation failures in the information,
  score and friend graphs. It checks cleanup, AVS task return and tied
  friend ordering. The data fixture checks fallback, row filtering,
  the eight-entry cap and malformed names.
- The following section covers the recommendation and sort window
  setup. Static hit testing precedes the live selection callbacks.
  The normal Release device gate and online verification are separate.

### Recommendation, sorting and shop window setup

The scene 25 binding callback at 100E7380 continues through the
recommendation, sort, genre and shop owners. It then initializes the
rival wait panel and the horizontal music scrollbar. All routing
remains inside the original process dispatcher. Building these owners
does not yet enter the live selection loop.

| Entry | Recovered behavior |
| --- | --- |
| 10084700, 10084660 and 10111800 | Snapshot the two ranges of five 36-byte records. Skip empty entries without changing offsets or source order. Reconcile existing friends against the 28 player rows, keep data in memory and reject unterminated names. |
| 1011199D and 10111A2F | Bind six base movies and ten friend_bt movies from package 76. Create the two nested button compositions, base, title, empty-state images and individual button records. |
| 1012BD60, 1012C410 and 1012C630 | Construct two five-slot lists and their scroll indicators. The shared clipping rectangle is (48,456,672,418). Cards are spaced 176 units apart. Groups with at most three entries are centered. Groups of four or five use scroll extents of 52 and 228 respectively. |
| 10112323 through 10112836 | Select card backgrounds, class images, skill digits and small portraits. Attach CP932 name captions. A linked candidate changes to the linked-state button texture and cannot claim the touch. |
| 101101A0 and 1010F500 | Create the eight sort jump instances, fifteen initially disabled hit targets and eight sort choices. Bind the level-41 dimming primitive and full-screen touch mask. |
| 10110690 and 10123B60 | Initialize the dormant narrow-down callback and the six genre button owners. The PE order at 10279464 is 0, 2, 3, 4, 5, 6. |
| 1011A060 and 10121930 | Reuse the music information binder with the shop_decide parent at level 29. This parent is initially hidden, with no markers on frame zero. The mounted test reads geometry at the loop label without advancing live playback. |
| 1010D690, 1011CD20 and 1011CA00 | Create the nine hidden match/wait instances and two compositions. Resolve the range using the registration points from music, bind the 730 by 20 scrollbar at (19,764), then disable its initial press target. |
| 100E78EB and 1010B030 | Restore the normal menu touch mode when the touch owner is present and set the chat owner level to 20. |

#### Validation and differences

- `python tools/verify_original_music_panels.py <reflecbeat.dll> <rboriginalprocesses>`
  compares two isolated windows traces. The empty case checks 181
  live allocations. The second checks 204 with five and two entries,
  a gap in the second source range and one existing friend. The
  comparison normalizes references and excludes retired temporary
  buffers. It exercises the original allocation, list, scroll, sort,
  genre, shop, rival wait and scrollbar callbacks. The fixture provides
  isolated AFP handles, marker geometry, primitive services, memory,
  time and font metrics. It intercepts formatted text output.
- The mounted --tutorial inspection tests empty guest records and
  synthetic display rows without login or account writes. It checks
  the linked button, clip edges, name formatting, the two shop and
  normal control layouts, layer ownership and cleanup. No service
  success is simulated.
- Failure cases exercise partial recommendation construction, a refused
  sort primitive and shop child allocation. The host checks verify
  task and allocation counts after unwind.
- The native recommendation vectors reserve their final capacities
  directly. The initial touch areas use the opened window pose. Timing
  of live list scrolling, transitions and network-backed data remains
  unverified. The following section covers the memory composition
  at 100E7944 and initial song choice. The playable menu, preview and
  downstream gameplay sequence still require integration.

### Music memory windows and initial song choice

The scene 25 setup path now continues from 100E790F through the end of
100E7380. The first operation in 100E8050 after binding is 100E3CD0.
It resolves the initial chart and updates the friend entries. The saved
folder and the entry callback are described in the next section.

| Original code | Recovered behavior |
| --- | --- |
| 100E7944 through 100E7C29 | Attach music_memory_stone and the four filter, friend and memory controls. Each starts with its input flag cleared. The friend label reflects the saved sort. The embedded list hit rectangle starts at (0,795) and spans 768 by 450. |
| 100E7C6E, 10115150 and 10114410 | Allocate the 1024-entry user primitive layer at priority 32 and attach the customization owner at 33 with an empty list and three vectors. |
| 10106A30 and 10105DE0 | Bind the six package 82 exports, including goast_close_bt_cmp. Memory availability comes from the live account, service and phase gate. Phases 19 through 21 use the event window only while either page has a remaining chart. |
| 101054F0 and 101060B0 | Read the page and two completion masks from parameters 57 through 59. The two tables at 10275448 and 102754A8 supply the song and difficulty. Twelve cards use four columns and nine use three columns. Card offsets use 135 by 130 steps. Cleared cards show the completion image and disable their hit targets. |
| 1012D560 and 1011C7B0 | Attach the priority-28 plate and the three option movies. Local battle mode disables the second option through the independent control flag. |
| 100E35B0 and 1007DBC0 | Dispatch the game network session by mode. The offline branch clears session and receive state and queries cached EA3 forwarding fields. The local branch consumes its two provisional random draws. All paths use the application random stream for the seed and the side decision. |
| 10120E60 and 10124E60 | Synchronize the level display flag across the current information owner and the 60 views before publishing the initial 100E71B0 callback. |
| 100E3CD0 and 10113330 | Preserve a valid song and difficulty. On a missing song, try the common default, 852 and 111. If necessary scan the four charts or fall back to 111 at difficulty zero. Preserve state 2 when applying the final record override. Write both session and scene choices, then refresh the local entry in the friend ordering. |

#### Verification

Run `python tools/verify_original_music_memory.py <reflecbeat.dll> <rboriginalprocesses> <rboriginalgamenetwork> <rboriginalgamedata>`
on the local comparison host. All pointers in compared graphs use
one-based block references and relative offsets. The probe reads only
the pinned game module and runs the following isolated checks.

- 555 records cover memory disabled, normal memory in local mode and
  event memory with partially completed pages. The comparison includes
  control records, numeric difficulty keys, display-list links and the
  conditional graph. The fixture substitutes common attachment, heap,
  string operations, AFP handles, parameter storage and primitive creation.
- 96 session records cover three modes, four side settings, four seeds
  and two entries per case. Each comparison includes the four random
  stream words. Facility reads, empty container teardown and receive
  manager allocation are isolated. No network traffic is generated.
- Six initial song cases compare both choice fields and the final
  fallback record. The original friend-update call is intercepted to
  check the arguments against the scene and session owners.
- The mounted --tutorial inspection includes the normal guest path and
  an injected event binding on the second isolated battle root. It
  checks original small-jacket lookup, the 21 chart bindings, disabled
  controls, hit areas, primitive byte counts and cleanup. Event activation
  on a real authenticated session has not been exercised.

The native offline receive manager retains its preallocated empty
queue owners and mutexes across a reset. Live peer state is unsupported.
The fixture supplies the event gate and performs no login or payment.
The following section covers the transition out of setup.

### Saved folder and selection entry

The scene 25 initialization path now completes 100E8050 and reaches
100E3640 in phase 3. The first frame runs 100E3540 before the
component update boundary described below. The initial bindings do
not yet provide an interactive song picker or a stage handoff.

| Original code | State and ownership |
| --- | --- |
| 100E3160, 101258B0 and 10120840 | Apply the saved song, difficulty, sort and category. A first visit on stage zero selects category 34. Refresh outgoing single-chart records before rebuilding. Fall back to 34 if the requested list is empty. |
| 10125A60, 10125480 and 10123DC0 | Preserve the unused tail of the first section table, clear the jump table and rebuild the index over 3,780 logical records. Select one of eight comparisons using the two text keys, score, play history, skill or group fields and the corresponding tie breaks. |
| 101241E0, 10124A70 and 10125790 | Place the selected three-row column according to circular, bounded or fixed-width scrolling. Retain the relative byte offsets into the 0x99C24 owner and reset the 60 shared views. |
| 100AC9D0 and 10122570 | Update the category image, enqueue the large jacket and bind single or range BPM. The selected information owner uses fields +20 and +24 and the component at +100. Table 101B4198 supplies the signed tempo pair and the text versus image selectors. |
| 10128EA0, 10128DC0, 10120E60 and 10121030 | Populate the two caption owners, apply difficulty colors and choose original text visibility. Use level or table 102427C0 to initialize four number targets. Apply difficulty layer order and hide unavailable controls. |
| 100E8050 and 100E2870 | Copy the 692-byte table from folder +8380 to jump +168. Queue 1010FF40, set display mode 7 at 140 BPM and close the input gate on scroll, selection, friend, jump and option controls. |
| 1000DEC0, 100E71B0, 10125F80 and 1011CB10 | Run entry state zero. Queue the next state, pass movie one to folder command zero, queue 1011CC60 and initialize the 40-frame transition. Offset the scrollbar marker or move it off-screen for zero extent. |

The restored catalog is compared as a complete 0x2F3F4-byte owner and
the folder as a complete 0x99C24-byte owner after pointer normalization.
Run tools/verify_original_music_folders.py with the module and host data
executable for four initial and twelve saved cases. The optional
--matrix pass matched the original on all 344 combinations of 43 category
requests and eight sorts. Empty categories exercise the fallback and
need not yield distinct lists.

tools/verify_original_music_memory.py also compares 72 selection records
across three fixtures. The original code runs with controlled resource,
clock, eligibility, caption and movie services. The comparison covers
image keys, number targets, tempo layout, jump data and initial entry
counters. Separate mounted runs cover flows 7 and 8 with real packages.
They verify acquisition and cleanup without capturing a live menu frame.

### Music session polling and initial match list

100E3540 now runs after the scrollbar update and before the scene's
component list. The scene stores the completion latch at +504 and
the cancellation request at +505. The first call also consumes the
forced refresh at +460.

| Original code | Native coverage |
| --- | --- |
| 1007CC00, 1007AB60 and 100A0ED0 | In normal mode set session +4 to state 1, clear the result at +24 and capture the grade group and account option. Cancellation uses the 1007AC80 flags and writes result 3. |
| 100A0F10, 100A13A0 and 1009ABD0 | Count eligible entries across 28 profile rows at +308 with stride 128. The offline service cannot admit a request. Enter state 2 and wait until the counter exceeds 360. No identifiers are retained for a retry. |
| 1007CA30 and 1007C100 | Increment session +32 and reset the absent connection. Local mode waits while +12904 is zero. Mode 2 takes the immediate completion branch of 100E3540. |
| 100E26D0 | Clear the count, 128 records of 100 bytes, 128 indices and the 0x3B10 lookup area. The matching window at scene +240 receives the list at +120. The native 0x6F14-byte owner is released with the selection graph. |

tools/verify_original_music_memory.py compares 2,960 poll records across
four 740-frame runs. The original module executes against a closed
admission method, empty peer map and controlled memory services. The
first refresh starts with a dirty table and must clear it. Retry calls
occurred on zero-based frames 0, 362 and 724. A second normal run
cancelled at frame 23. The other runs cover a missing local peer and
mode 2. An additional original-only probe injected a local acknowledgement
at frame 42 and observed the completion latch after 43 polls.

A separate original-only probe dispatched 1000DEC0 and 100E71B0 for
41 calls under a controlled transition countdown. On zero-based frame
40, 100E2580 chose 100E6FA0 at stage zero with no card or at most one
prior play. An established card at stage zero and the later-stage guest
both queued 100E5B80. Preview requests were checked with the sound
manager absent. The probe tests the branch and counters only.

The following section covers the component list in 100E3640 and the
draw pass. These checks issued no network requests.

### Music entry update and draw

A native phase 3 frame now reaches 100E46D0 through the scene draw
gate. The mounted regression starts at battle roots 7 and 8 and sends
the resulting labels and sprites through the same BM2D frame composer
as the Release dispatcher. The default application root remains boot.

| Original code | Native behavior |
| --- | --- |
| 1000DEC0 and 100E71B0 | Commit pending method and state separately, reset the corresponding clocks, queue the next state and start the 40-frame transition. In state 2 snapshot the style, issue cue 23318 and check the preview request. When the countdown expires, 100E2580 selects the guide or the main input callback. |
| 100E3640, 10166A40 and 10008D60 | Visit the registered owners in link order. Advance the active entry methods and number controllers. Preserve the dormant windows and close the card input gate during entry. |
| 10113030, 10113B10, 101139B0 and 10112DD0 | Refresh the sorted friend records, portrait and score or skill digits. Integrate the position and wrap the eight slots on a 1,320-unit track. |
| 1011CC60, 1011CBF0, 1010FF40 and 1010FAB0 | Queue the scrollbar input method. Resolve AFP jump markers using the current sort, populate the group buttons and apply the active section mask. |
| 10125A30, 10126400 and 10125980 | Read the card_all change label and playback sequence. Hide the nine template markers. At the return to normal, clear the 0xB220 motion table and retire command zero. Apply the clamped impulse, 0.95 damping, unit dead zone and original folder bounds. |
| 10125170, 10124FE0 and 101242B0 | Traverse columns -1 to 3 with three rows each. Use a minimum modulus of five. Read the sorted byte offsets at +492912, assign views at +538512 and record the current visibility map at +3884. |
| 10124480, 10124EE0, 1011E1C0 and 10124B60 | Bind a view once per new column, set the selected marker from both song and difficulty, derive its button rectangle, then retire departed columns and publish the map at +84. A released view returns to the front of the free list. |
| 100E46D0, 1011E6C0 and 1011DF70 | Submit the original music, card, friend, main, number and jump layers in priority order. Resolve the original large and small jacket banks, dynamic number textures, text markers and selection effects. |

The isolated comparison in tools/verify_original_music_entry.py drives
the real original method dispatcher, movement, inertia and column
allocator at 41 ticks each for a stationary grid, directional impulses
and an empty list. It checks 123 frame records including the method and
state clocks, transition time, exact float bits, view slot order, song,
difficulty, position and selection. View virtual calls, the countdown
and the observed AFP frame sequence are controlled in the reference.
The impulse case supplies folder deltas directly. It does not model a
finger gesture.

The mounted --tutorial runs independently require nonempty text and
more than 50 submitted sprites for each of the 41 entry frames per
battle root. The guest reaches 100E6FA0 and the alternate fixture
reaches 100E5B80. The next section on genre and picker input describes
the interactive frames and current stop points. Sprite submission
alone does not establish visual or audio equivalence.

### Selection captions and layer priorities

The native font pass uses the original AFP marker bounds for both the
main information area and the recycled card views. 10129060 measures
the CP932 string with the selected font. A string that fits keeps its
unit scale. A string up to twice the marker width contracts horizontally.
Longer strings repeat with four spaces and start moving one pixel per
tick after the 120-tick pause in 10129020. Each card assignment resets
its caption clock. Clipped glyph quads interpolate the source U coordinate
at both horizontal edges. Regular boot labels retain their original layout.

10121930 attaches main_dif_select_eff through 10029C10. The replacement
inherits blend 8 from its named parent. 1011EC40 gives the shadow level
61, between the selection effect and the level 60 difficulty base. The
level 59 card contents draw above the base. 1011E6C0 and 1011DAF0 select
the 80-tick base animation only when both score fields at +40 and +44
reach 10,000. The position_point sprite uses the marker recovered during
1011CD20 with the offset supplied by 1011CB10.

The host font tests check compression, the pause boundary, the first
two scrolling offsets and partial glyph UVs. An isolated host inspection
rasterized the final entry frame from the mounted BM2D sprites and font
atlas. It exposed and confirmed fixes for caption overflow, the opaque
difficulty effect, the misplaced card shadow and the missing scrollbar
point. The image covers only the submitted scene layers. It does not
include the full cabinet background or prove Metal or device parity.

### Genre guide and music picker input

The scene dispatches a pending method at +112 and substate at +124
on the next tick. The method, substate and overall animation clocks
have independent lifetimes. The loop samples controls after dispatch,
so a release inside a button becomes visible to the handler on the
next update.

| Original code | State and effects |
| --- | --- |
| 100E6FA0, 10123A00 and 10123950 | Start the original genre_select timeline and follow the six animated markers. Map their indices through 10279464 to groups 0, 2, 3, 4, 5 and 6. A timer expiration chooses group zero. |
| 101246C0 and 100E68D0 | Resolve the first sorted record in the requested section. Select the requested chart or fall back toward BASIC when the chart is unavailable. Update the catalog, selected index, jacket, captions, tempo, difficulty numbers and friend scores. |
| 101238C0, 10123910 and 100298F0 | Close the six input gates. After the hold, seek the out label. At the last frame, reset the menu to 4,200 or 5,940 ticks and queue 100E29A0. |
| 10125F80 and 10126400 | Command 3 centers a chart, 5 targets a jump group and 7 accepts the scrollbar position. Use the folder bounds and shortest circular displacement, a sine ease over 40 ticks and the original subpixel completion test. |
| 100E29A0, 100E2870 and 100E2A00 | Wait for movement to finish. Restore the independent control gates. A card change temporarily disables input and then returns to the previous method. |
| 1005EE10 and 1005EDB0 | Handle down and release activation modes, pointer capture, leaving the active rectangle and contact cancellation. Preserve the per-button double press clock. |
| 100E5B80, 100E5940 and 100E2EB0 | Route confirmation and timeout before the other actions. Read the previous button events for chart selection, jump and friend controls. The embedded swipe area drives the song grid. |
| 10120800, 10125980 and 10119C30 | Move directly during drag and clear inertia. Transfer the last displacement on release. Apply the separate friend strip motion. |
| 100E2940, 100E65C0 and 101258B0 | Reapply the level or skill flag. Refresh chart records and section summaries while retaining active view assignments. Difficulty-dependent resort and filter transitions still need the separate 100E6540 rebuild path. |
| 100E61F0 | Store the normal, timeout or peer completion reason at 1247C674. Select the next entry from the battle mode and current session flags. The active chart still belongs to the scene at this point. |

tools/verify_original_music_guide.py compares 461 frames from six
choices and a timeout. The original method dispatcher, genre routing,
group lookup, movement and floating-point positions run in the pinned
module. The test controls the event returned by a button, movie end,
display timer and selected-song binding. It compares the native and
original counters, next method, song, motion command, duration and
exact float bits. The native fixture also cancels a contact outside the
button before making a valid selection.

The two mounted runs each submit 156 frames, with 68 guide frames
and 39 main input frames. They inject contacts through the existing
cabinet input frame, use the actual AFP hit regions, drag the grid,
toggle the number display, select another visible chart and press
decide. Flow 8 reaches 100E4E60. Flow 7 reaches 100E6120. The checks
verify the selected chart and reason, task and memory cleanup and
the absence of additional mounts. They use no external transport.

The offline confirmation paths continue into the VS scene described
below. The filter, sort, options, customization, jacket and
memory window actions do not yet run their full subcontrollers.
The preview channel is covered below. Specialized effect paths, complete
active session handling, live stage handoff and physical touch timing
remain open.
The normal Release boot still requires original device handling.
These tests use isolated battle roots.

### Selection preview and replacement

| Original code | Native state and timing |
| --- | --- |
| 100E71B0 and 100E68D0 | The entry preference or a song change supplies a new pending row at the preview owner in scene +224. A difficulty-only switch keeps the current song. The native owner stores one-based row references. |
| 1011D4C0 | Wait for outstanding music work, stop the previous preview, then count eight state-2 updates before queuing a new request. The 600-tick timer expires the remembered song. |
| 1008DA90 and 1006ADF0 | Use the catalog stem at row +517 independently of the license flag. Open the original _pre.2dx path only through the mounted AVS filesystem. |
| 10169D00, 1006BCE0 and 1006BEB0 | Consume the deferred request at frame completion. The music worker decodes the original bank in memory. Recheck cancellation, replacement and the decode result before starting stream zero at pan 50. |
| 1011D450 and 100522F0 | Retire the scene request and stop stream zero. A worker finishing after the scene is retired has no remaining start request. |

tools/verify_original_music_previews.py compares 844 original and native
ticks in five cases with a controlled worker. The cases include ordinary
playback, two changes during a busy load, failed decode, expiry with
reselection and a disabled preview. The reference traces include owner
fields, current and loading row, request count and starts. A missing
file and cancellation during loading have separate native tests.

The mounted battle tests use the real AVS task instead of the controlled
worker. They wait for completion only in the test harness, then check
the selected preview, stream cursor and cleanup in both battle modes.
No audio data is stored by the verification scripts. Device output
latency and audible transition timing have not been measured.

### Offline confirmation and stage handoff

The selection dispatcher now returns through 10068190 to the suspended
battle flow. It calls the original stage-selection rule to request scene
35. The fixture starts the battle at 7 or 8 and observes the real
selection teardown, resume message and VS allocation in that order.

| Original code | Native behavior |
| --- | --- |
| 100E4E60 and 100A21E0 | Read the service status at publication +4. The offline poll supplies status 5. A nonzero status queues 100E49B0. Status zero requires the live matching display and remains an explicit boundary. |
| 100E6120, 1007C510 and 1007CA30 | With a missing peer, copy the current counter at session +32 to +12904. The next poll increments +32, resets the absent connection and sets +13368. The callback consumes this result on the next frame. |
| 100E4A90 and 100E49B0 | The local branch sets +32 to 3600, +44 to 1800 and +20 to zero, then takes state 3 and posts the single_local event to the existing local POS sink. Clear the remote-player flag and queue 100E3BD0. |
| 100E3BD0 and 100793C0 | Retire the preview, set render bytes +741 and +742, queue a 40-tick outgoing transition and apply display modes 16 and 15. Pack the 15, 8 and 7 filter bits into separate 16-bit groups. Copy 128 and 92 bytes to the in-memory player configuration. |
| 100E3A50 and 1007FFD0 | Resolve the six-row stage index and reset the 1,780-byte slot. Copy the session mode, stage type, song, both chart slots, network side, confirmation reason and filter parameters. Preserve the existing vector owner and stage index. |
| 10080790 and 1007FD90 | Fill the human player and four ordered rank records. Select scores, misses and clears from the requested score set. Include the preceding stage result when applicable. |
| 1015D4C0 and 10080AE0 | Choose the opponent from grade, stage type, difficulty, both score records and the application random stream. Read the 24-byte table entries at 10284FD0. Use the original regional text and equipment draws. Both players receive the live 92-byte option window. |
| 10002050, 100B6A70 and 100B69E0 | Construct the 0x1B8-byte CVsScene with two callback owners and the component list at +216. The VS sequence starts with its draw gate closed. |
| 100B7E50 and 100B7EA0 | The AVS task requests rows 38, 39, 10, 11 and 68 in order. The foreground callback reads the stage options and flags, installs the sixteen movie players at +248 and applies the skip and color parameters. |

tools/verify_original_battle_stages.py exercises 512 synthetic exit
cases with the pinned module and the native game data executable.
It compares the entire stage slot, 232-byte configuration owner,
280-byte battle setup and all four final random words. The original
instructions execute the filter conversion, stage reset, score history,
rank sort, opponent selection and equipment draws. Clock, area, string
services, empty-vector storage, display callbacks and mailbox submission
are controlled. The matrix covers both sides, all chart slots, stage
index fallback and CPU indices 1 through 15. The tutorial comparison
independently checks its 640 player bytes and RNG state.

The mounted regression observes the normal route on song 700 and
the local route on song 662. It checks the scene methods, stage fields,
timer and local event, ordered resource requests and both scene cleanup
paths. The fixture uses an empty interface table and calls pollOffline
as the main loop does. It sends no external requests.

The next section covers the VS composition after 100B83A0.
The active service and remote-player paths remain open. The native display
adapter tracks the two mode changes and scene transition. The transient
color fade inside the original display controller has no exact device
comparison. Configuration updates are in memory only. Release boot,
physical touch, the complete stage and result cycle remain separate
acceptance requirements.

### Guest VS screen and stage admission

The two mounted battle roots now continue through scene 35, return to
the original battle dispatcher and enter CStageScene (37). The menu,
characters, animations, buttons and original labels use the mounted
packages and BM2D draw pass. There is no alternate screen controller.

| Original code | Native behavior and representation |
| --- | --- |
| 100B7EA0 and 100B83A0 | Install the six compositions at +256, five movie buttons at +280, three color controls at +300, eleven image slots at +312, captions at +356 and +360 and the GOOD OFF label at +364. The controls use the original marker transforms. |
| 100F5720 | Read the two stage player records and bind the player and rival panels at +372 and +376. Load the small portraits, five equipment parts, grade and class, area, shop, title and names. The appearance and label data remain session-scoped. |
| 10102FB0, 10102910 and 10102A00 | Build the symbol stamp list at +368 from the enabled group-eight entries, with the configured ten-slot preference order. The two rows use a 130-unit stride and the original 720 by 274 clip area. The guest path plays local stamp feedback only. |
| 100B66E0 and 1000DEC0 | Advance the two callback owners at +72 and +144 separately. Both honor pending method and state changes and reset their respective counters on dispatch. |
| 100B7280 and 100B6C30 | Start variation 8 of slot 189, enter via the 40-tick transition, open the 720-tick option timer and apply speed, color, Just Collection and GOOD OFF state. The skip control depends on the second clock reaching 100B6640. |
| 100B7950, 1008FE30 and 100B7340 | The guest first looks for an earlier matching chart. Otherwise initialize the two four-byte note arrays with the original 7FFF, 00, 06 cells and the chart's count. Guest status 4 is the explicit no-request path. No server result is generated. |
| 1008FDB0 and 100B6880 | Resolve side choice and store the two note counts at stage +1656 and +1660. The player options update the current in-memory stage and configuration. Picking random color consumes the application RNG only when the color changes. |
| 100B6990 | Begin a new outgoing transition at age 30. Return with argument zero through the existing process router. Retire the scene's graphics, task and component graph on pop. |
| 10002130, 10160F80 and 100E1880 | Create the 76-byte stage scene, issue four option-dependent and ten common resource requests on its AVS worker, then allocate the offline 228-byte CStageMain. Preserve duplicate requests for shared skins. |

tools/verify_original_versus.py compares 899 frame records with the
pinned module. The checks cover both callback addresses, pending
changes, ages, option values, collection states and transition fields.
The PE runs original controller methods against controlled input
edges, rendering services, an empty peer slot and a simulated display
countdown. The native trace uses the original mounted assets with
injected contacts. The reference validates the two 17-cell fixture
buffers separately. It does not compare frame pixels or the original
graphics driver.

The ordinary guest run has no unlocked stamps. A trace-only branch
passes twelve real icon indices to the renderer to check list bounds,
selection and the local speech bubble. It changes no item records.
The two routes submit 102 and 797 VS frames respectively, then load
all 14 stage resources. The native data tests also cover repeat chart
buffer independence, invalid counts, fallback counts and option storage.

Live collection, remote opponents, filtered data, full stamp and rank
variants and physical device parity remain unverified.

## Offline guest stage playback

Both guest battle routes start at their existing process roots in the
mounted test. Selection and VS still own the stage choice. No separate
song picker, persistent player record or alternative Release entry is used.

| Original call | Native behavior and data |
| --- | --- |
| 10161100, 10160D40 | Read the current 1,780-byte stage row. Bind the two callback owners at +4 and +8 of CStageMain. Retain the settings from stage +1044 and +1052 at +208 and +212. |
| 100A4C90, 100A4A60, 1014F640, 1014F8A0 | Stage +1060 scales the 124 and 894 unit distances. Only the lane shift saturates at 140. Use the resulting field for routes, contacts, lines, top chips, combo positions and effects. |
| 1007FB80, 1007FC00, 1014B650 | Honor the names at stage +298 and +558 first. Otherwise use the 556-byte catalog row with chart stem +485, audio stem +517 and suffix table +549. Load stream zero and parse the PLY through AVS. Keep chart timing +464 separate from the window selector. |
| 1008FE30, 101650E0, 10164630, 1015DE90 | Allocate a recording owner separately from the two existing note buffers. Initialize players and CPU permutations in player order. Read the three independent 144-byte rule row overrides at +44, +76 and +60. Each nonpositive value falls back to its own side of the 52-byte metadata row. The local streak starts at stage +1652. |
| 101554C0, 100A48C0, 1016ACA0 | Seed the route state, copy the stage scales and gauges, and select both timing tables using stage +40. GOOD OFF comes from configuration +224. |
| 10153C00, 10157DF0, 10157EA0, 10160E00 | Bind the 37 movie descriptors and the stage panel. Reset the object pools, callback state, score and stream before starting the display. The tutorial and guest share the stage implementation with separate charts and options. |
| 10160800, 1015EF50, 1015FC60 | Advance the first-play prompt, ready movie and live session. Use 60 Hz logic from tick -150, the current app RNG, stage timing and cabinet contacts. BM2D submits the original frame, sprites, note movies, score and achievement digits. |
| 1015EA10, 1015EA80, 1015FB80 | A stage meeting the launch, time, combo and peer conditions requests phase 4. A nonzero +177 requests phase 3 first. That callback retires both players, stops stream zero and sets +176 at age 120. |

The host command below requires the supplied read-only root and a built
data test executable. The PE runs only in the external verification tool.

```text
python tools/verify_original_stage_inputs.py <root> <rboriginalgamedata>
```

The reference compares 2,309 distinct chart paths and their bank paths,
9,236 player metadata records and 4,618 pairs of timing tables and field
configurations. The probe varies both sides, all 21 speeds, GOOD OFF,
positive overrides and zero and negative fallbacks. It allows unequal
counts in the actor probe so that special charts can be inspected outside
the admission rules of a particular mode. Eight separate PE exit cases
exercise the pending phase, timeout and retirement flags.

| Mounted guest | Song | Live ticks | Created objects | Processed judgments | Injected contacts graded JUST |
| --- | --- | --- | --- | --- | --- |
| Normal | 700 | 6,007 | 272 | 428 | 117 of 117 |
| Local | 662 | 7,145 | 268 | 380 | No input |

The ordinary runs drain directly. The VS trace fixture raises the
retirement flag on the last local tick. The separate
[early retirement route](GAME_PRESENTATION.md#early-stage-retirement)
exhausts a life gauge through misses and checks active notes across
121 shutter updates. All three paths release the session on unwind. These are host
checks with the original mounted assets and controlled contacts. The
separate 9,236 StageSession runs compare to the saved native baseline.
Neither check establishes end-to-end parity with a physical cabinet.

Live play now checks the [original result conditions](GAME_PRESENTATION.md#stage-admission-to-results).
The [clock correction](STAGE_CLOCK.md) uses the live sound cursor. Remaining effects, physical Metal timing and touch verification are still open. The production cabinet check remains
independent of the isolated stage fixtures.

## Guest stage result records

The first call in 10161BF0 now reads the stage actors before the scene
releases them. These owners are part of the session in RAM. No player
file, history, queued upload or outbound request is created.

| Original call | Restored data and behavior |
| --- | --- |
| 1015F8C0 and 1008FAD0 | Record only scored local events. Each four-byte cell contains the chart object ID, the nonnegative cursor from note +417 and the grade code. Misses distinguish reason 4. A full array ignores subsequent events. |
| 10160620 and 1008FA90 | A Just Reflec by the local player updates the initiating head. The opposite object uses the signed group at sheet +12, expanded from PLY +10 by 1014A230. A separate gauge test at 10154B90 requests retirement when the selected life gauge runs out. |
| 1015FD60 | Write the two 84-byte results from stage +1460, the mode at +36, the AVS time in seconds at +52 and five rounded gauges from +1732. Keep the raw achievement calculation separate from player rate overrides. Score and combo use the display caps. |
| 10164F10 and 1015F270 | Compare raw scores for the winner. Write the pass or failure code from the performance threshold or the selected gauge. Preserve the distinct round-four failure and tie codes. |
| 1008F820, 100900A0 and 1008FD10 | Correct the two object pairs for song 896 difficulty 2. Merge sorted object and cursor pairs into the selected side. Retain previous head upgrades and replace a mismatched or overfull collection. |
| 1008FDB0, 10087B80 and 1008E6D0 | Count head codes 0 and 1. Honor the existing ghost flag. Copy a 60-byte header and the cells within a 20,480-byte payload limit, using the original 20,500 and 20,488 byte slot strides. |

The standalone instruction comparison uses a fixed clock and synthetic
actors. It checks the entire stage row, recording header and six cells per
trial. The comparison leaves ghost export and incoming collection links
disabled. Separate C++ tests cover merge, overflow replacement, invalid
bounds, per-side isolation, sorting and ghost export.

```text
python tools/verify_original_stage_results.py <module> <rboriginalgamedata>
```

All 256 trials matched the original, including 512 player summaries and
1,536 recording cells. The two mounted tests ran with ordinary guest
data and checked the collection payload against the resulting note array.

| Guest | Score | Rival | Achievement | Recorded | Collection hits | Clear type | Result code |
| --- | --- | --- | --- | --- | --- | --- | --- |
| Normal | 709 | 572 | 78.52% | 214 | 117 | 3 | 0 |
| Local | 0 | 518 | 0% | 190 | 0 | 2 | 2 |

The mounted values above describe native runs. An original cabinet
trace covering the same contacts is still needed.

## Guest session record update

The second call in 10161BF0 updates the in-memory MusicRecord and
ShopScore owners. The original two index formulas have different orders.
No independent ranking, account or score store is used.

| Original call | Restored data and behavior |
| --- | --- |
| 1015F3E0 and 1008BF80 | Resolve the 148-byte record at song + 945 times difficulty. Increment the play counter and set the AVS time. Compare score, combo, clear, miss count, medal and achievement fields independently. Only qualifying improvements update the corresponding time and status fields. |
| 1008E000 | Use the selected side's total minus extra events as the divisor. Keep the best collection rate per side at offsets 40 and 44. |
| 10081060 | Index the 1,044-byte shop group by four times song plus difficulty. Keep twenty fixed 48-byte records. Update an existing entry by player ID. Reject weaker scores and replace the last ranked entry only if the new score is higher. |
| 10080E30 | Order references by descending signed score, ascending unsigned stage timestamp and descending signed ID. Rewrite the ranks of occupied slots after sorting. |

The following host comparison executes the original record update with
a controlled clock and a bounded name copy. It uses wholly synthetic guest
entries. It checks every byte of the music record and the populated shop
slots and reference order over 128 updates, including equal scores and
replacement at capacity. The shop comparison excludes padding, unused
slots and previous-rank bytes that the caller leaves undefined for new
entries. The native side uses the 10080E80 empty-rank value of -1 in
that case. Additional C++ checks cover previous rank on repeat, lower
score rejection and per-side collection progress.

```text
python tools/verify_original_stage_records.py <module> <rboriginalgamedata>
```

Network play, card-backed records and cabinet parity are unverified.

## Guest stage counters

The third call from 10161BF0 runs 101615B0 on the live offline actors.
The guest page is the same in-memory array used by the stage prompt
and selection callbacks. 10084D10 resolves key zero. 100AB290 treats
the next value as a signed word and clamps nonpositive values to zero.

| Parameter indices | Offline source |
| --- | --- |
| 0, 15, 28 | Medal bits 1, 2 and 16 from 101647C0. |
| 13, 14 | Normal stage with outcome zero, including its gauge-one variant. |
| 16, 17, 27 | Stage settings +1028 and +1016. |
| 19 through 25 | Seven achievement bands from 100AF570. |
| 29 | Band five with the 1008DED0 difficulty level at least 13. |
| 30 | Series five within the first two 30-day intervals. 10064ED0 uses catalog +472 and region-adjusted seconds. |
| 31 through 34 | Local chart difficulty from the current stage. |

The guest-only implementation rejects an active profile map, a network
match or a flagged opponent before modifying the counters.

```text
python tools/verify_original_stage_counters.py <module> <rboriginalgamedata>
```

The comparison executes the original progression, medal, chart level,
grade, date and counter routines. The only supplied services are the
key-zero guest page and AVS time. All 256 words matched after each of
224 updates. The cases exercised all 21 counters above and retained the
fixture's existing title limit.

## Stage awards and result handoff

The last data call in 10161BF0 now runs the guest path of 10160590.
The result owner retains an ordered vector for each of its six stages.
Each native entry carries the group, item ID and grant parameters. Every
request in this path has original status 2. The native list replaces the
x86 vector at stage +1752. Its contents survive the stage actor cleanup.

| Original call | Restored behavior |
| --- | --- |
| 100AE300 | Mark a valid chart as seen while preserving ownership. Respect catalog and per-song category and level overrides. |
| 100AEDF0 | Resolve both collection rates independently in round four before granting the full mask for song 864. |
| 100AEC40 | Check the previous and current song and phase before offering song 901. |
| 100AE8A0 | Apply nine song, phase and difficulty conditions after a normal clear. |
| 100A7AC0 and 100A7990 | Check access to the song, both collection rates, character selection and the character record using the tables at 101B30D8 and 101B3118. |
| 100A78D0 and 100ADC40 | Count each qualifying song once across all difficulties. Read the four thresholds at 101B3088. |
| 100A7670 and 100A7570 | Apply the complete list using the item and chart grant code shared with mode entry. Keep the resulting state in memory. |
| 1006BA30 and 1015E9C0 | Synchronously restore sounddummy.2dx, set the result-ready flag and issue the 40-tick outgoing transition. |
| 100E1690 and 10068190 | Observe CStageMain +105 on the next update. Return zero through the process mailbox and release the stage before the parent requests its next child. |

```text
python tools/verify_original_stage_awards.py <module> <rboriginalgamedata>
```

The isolated original selectors ran in order for 125 cases. All 83
requests matched the native list in order. The PE test captures the
vector insertions at 100087B0 before application. The native side also
checks the resulting chart state, item ownership and notification bits.
This comparison does not cover the original vector allocator.

The two mounted guest fixtures each restored the real dummy bank, retired
the live actors and stage resources, resumed their battle root and
requested scene 26. The harness registers the original scene 26
factory from the table at 1036C570. Neither mounted fixture changes the
default Release boot or hardware checks.

## Result scene admission

The battle parent enters scene 26 only after its existing 100ED331
continuation check. The scene uses the shared AVS task and the original
layer-four process route.

| Original call | Restored behavior |
| --- | --- |
| 10001BD0 and 100C1290 | Create the 400-byte CStageResultScene with tag 10291F24. Initialize the callback at +72 and the component list at +144, including its proxy and sentinel. Retain the default 8 at +364 and the -1 fields at +368 and +372. |
| 100C1B00 | Request 40, 41, 38, 39, 10, 75, 59, 60 and 61 in order. Independently request 66, or 67 for a type-two stage. |
| 1012FE20 | Request 9, 13, 14, 10 and 62. The repeated entry is deliberate. A zero return stops only this loop. |
| 100FDE60 and 100FDDE0 | Read phase +52 and the seven key-zero words 61 through 67. Select 80 and 81 when the phase is at least two and any of these words is below ten. Otherwise request 78 and 79. |

The stage award verifier also runs the original worker with controlled
package replies and the existing guest page. All 108 resource sequences
matched. Cases include both phase branches, three stage types, success
and failure at each request position. Testing the type-two package choice
does not enable a network match.

Both mounted guest routes issued all seventeen requests, joined the
worker, checked the constructor fields and released the scene on unwind.
## Result skill and score totals

The first part of 100C3070 transfers the stage result, round, type,
character and opponent flags into the 400-byte scene. 1008C840 scans
the catalog and applies the per-chart eligibility rules. 1008DF30 and
1008C5B0 use the side-zero chart counts and best score and combo to
write tenths at record +144. The two unsorted lists at MusicRecord
+559444 and +559684 hold 20 series-five entries and 30 other entries.
100AD0E0 adds their floats in slot order. 100AD020 limits the result
tier to ten. 100AD390 and 10086DE0 update the overall score and four
difficulty totals independently of list membership and preserve the
session minimums.

Run tools/verify_original_result_skill.py with the pinned module and
rboriginalgamedata. Five synthetic fixtures compare all record bytes,
the lists, their sequential single-precision sum and the score totals.
The fixtures include empty, partially populated and saturated lists.
Both mounted guest routes continue into the character update.

## Result character progression

The 100C3265 result path reads the selected character at stage +840.
10089B40 searches the 86 session records. A missing character starts
at zero. Below level nine, add the score from +1468 divided by one,
two, three or three according to difficulty. Compare against 101AF530
until the next threshold is out of reach or the cap is reached.
Set scene +393 on advancement and mark the 16-byte card dirty. The
10089AA0 writer prefers a matching entry over the first empty slot.
Max-level cards, invalid IDs and full owners retain their contents.

Run tools/verify_original_result_character.py with the reference module
and rboriginalgamedata. The 224 trials compare all card slots and the
level flag against the original instructions. Cases include duplicate
IDs, a full owner, each difficulty, threshold equality and multiple
level gains. The two guest routes also check the live XP write and
dirty byte. Changes stay in session memory.

The unfiltered guest reads the counter at player +208 into scene +384.
Filtered result writes, change indicators and panel bindings remain
open. The guest path continues into the result layer set.

## Guest result movie setup

The unfiltered guest route reads the active 1,780-byte stage row and
the current catalog entry after skill and character progression.
The stage worker still supplies the original mounted AFP packages.

| Address | State and binding |
| --- | --- |
| 100C348A to 100C392E | Populate the 25-entry layer set at scene +176 and count +180. The guest uses package 0 for wait and 66 for extra. The other 23 movies come from package 40. Slot four receives the original button parameter. |
| 100C3954 to 100C3D31 | Select one BPM movie or the range movie by comparing the two catalog tempo fields. Choose the clear or failure pair from scene +360. Store the corresponding secondary clip at +316. Bind eight 92-byte compositions from +184. Resolve the main_dif_b attachment and suppress the other difficulty markers. |
| 100C3F90 | Append 19 image owners from +216. These share the existing component list at +144. Native references replace the x86 pointers. |
| 100C4026 to 100C427B | Resolve the jacket from catalog +320 plus 32 times difficulty. Use the large jacket owner and seven difficulty-specific texture overrides. The numeral uses the active level override and layer 34. |

The shared AFP placement routine accounts for registration points and
inherited opacity. Component nodes, marker strings and layer references
are released on scene teardown. The two mounted guest runs assert the
25 movie slots, 8 then 27 list nodes, the clear and failed branches and
the current song jacket. The host instruction test executes the guest
descriptor builder up to its call to 10066D20 and compares every name,
package, level, playback flag and visibility flag.

```text
python tools/verify_original_result_movies.py <module> <rboriginalresident>
```

The next part of the initializer binds rank art, captions and controls.
Filtered, class and Reflesia variants have separate selection logic and
are outside this guest comparison. The Release device check is unchanged.

## Result captions and controls

The unfiltered path continues from 100C427B. It selects rank-up art only
when the stage changed the card level. The display adds one to the stored
level and hides the tens place below ten. The base and card use levels 26
and 32. Both numeral components use level 25.

The two caption owners at scene +292 and +296 share the VS caption
constructor. Their result-specific display level is 37. The character
strings use the selected catalog row and CP932 conversion for text labels.
100C44C5 builds three 496-byte controls from +300 through +308. Resolve
result_next_bt and mylist_bt relative to music_main, and playshare
relative to result. The marker bounds are evaluated in scene coordinates.
100C451E reads the two catalog BPM values and assigns ones, tens and
hundreds independently to the chosen BPM movie.

The mounted tests check the six digits, nonempty control regions and
the selected jacket. The separate --result-rank host fixture exercises
display levels two and ten using the same mounted movies without
changing the saved card or stage result. This checks setup only.
At 100C45FE the original chooses the player panel constructors. No result page is
presented yet.

## Guest score panels

The normal and local paths now reach both CStageResultScorePanel owners.
These are initialization checks. The enclosing result scene has not yet
entered its visible playback callback.

| Original address | Native behavior |
| --- | --- |
| 100C4755, 100F6540 | Create 248-byte owners at scene +320 and +324. Each owns an independent component list at +32 and movie references at +24. |
| 100F6890, 100ACC50 | Resolve the player and chart sides separately, use the corresponding 84-byte result and select one of 17 original tints. Compare current and prior scores for the local new-record marker. |
| 100F6C69 | Initialize five package-40 movies per side. Attach local and rival layouts independently. Resolve the grade movie, small portrait, optional collection gain and outcome. Guest friend input remains disabled. |
| 100F72B5 | Create 23 independent number owners and their digit children per side. Use the shared 100720A0 initializer, the original padding, format, color and spacing choices, and an initial zero display. |
| 100F7AB6 to 100F8475 | Set capped animation targets for points, judgments, Just Reflec, combo, achievement, skill, total and collection counts. Suppress the gain when there is no prior collection. |

Run tools/verify_original_result_panels.py with the supplied module and
rboriginalgamedata. The test executes the PE header code, stops at the
layer call and resumes at the number assignments. The host supplies the
counter widths and first chart-side capacity across that gap. The 504
cases cover both players, both colors, adjacent grade thresholds and
palette selection including the out-of-range fallback. The comparison
matched 11,592 in-range counter goals. The test does not verify the
original allocator, button drawing or animated digit timing.

Two mounted host runs create both panel movie sets, check their live
score, combo, achievement and side, and release all objects on unwind.
The local panel is constructed before the rival panel.

## Result player labels and area controls

100F8475 binds name, shop and area to the first score movie for each
player. Read the corresponding 320-byte stage player snapshot, with
the original CP932 bounds on each name. The three font owners use
scene priority 38. The name takes the player tint. The shop retains
the clipping flag. 10129C20 and 10129C50 copy the byword into the
extended owner before decoding it for style 16. Each 248-byte score
panel retains its area button at +220 and its four text references
at +204 through +216.

Package 40 resolves missing texture regions through its companion 41.
This is required to sample the result_base geometry for the player
markers. No atlas is extracted or rewritten. Both mounted guest tests
verify positive area bounds, nonempty label conversions when the
corresponding source is populated, player order and teardown. They
include the display-only rank fixture. These checks do not establish
pixel-for-pixel label placement or the behavior of area presses.

After the two panels, 100C486E constructs the four-digit ghost counter
at scene +312 using the count from +384. The next allocation is the first guest award window.

## Guest result award windows

100C4A71 and 1012DE50 construct two independent 308-byte release
windows at scene +344 and +348. Each has its own proxy, list, 11 main
movies and nine cover movies. The shared 1012DFB0 binder uses level 26
for each result window and retains level 18 for mode entry.

100C1BA0 visits the current stage's status-two awards for the first
window. 1012DD40 validates IDs and 1012D8E0 rejects duplicate group
and item pairs while retaining the first notice. The original account
and non-guest branches remain unsupported. The second guest window
begins empty. The hidden 1012D560 plate at +356 owns a one-quad layer
at priority 32. The initial control flags disable the guest share and
list buttons. Grade bands select up to five eligible group-three items.

Both mounted routes check two different owners, a 35-entry component
list, a nonzero plate handle, dispatch of 100C2E50 and release of the
scene. The stage award verifier now includes a pair of overlapping
grants for 864. The PE comparisons cover the stage requests. The
host separately checks notice deduplication and grade grants at both
edges of each band, including a disabled item.

The first update stops slot 189 through 1006B150 and queues state one.
The next update starts variation two at volume 127. The isolated host fixtures do not alter device admission.

## Result entry and outcome playback

The scene 26 dispatcher now executes 100C2E50 and 100C2D10. The first
method starts the root timeline, holds the secondary outcome clip at
frame zero and arms a 40-tick transition. After the render countdown
clears, state three queues the outcome method at age 60. The new method
selects timing mode 19 at 140 BPM, plays the outcome and submits the
corresponding cue pair. One application RNG draw selects the variation.
The first fresh, unclaimed contact during state one seeks the last
movie frame. The unfiltered route queues 100C2300 at the end.

10071F60 advances the two sets of 23 number owners once per logic tick.
Each visible digit uses its original marker, offset, texture name and
alpha. The shared font pass precedes the foreground outcome overlay.
Guest friend controls remain hidden. No alternate result page or
persistent player data is introduced.

Run tools/verify_original_result_entry.py with the mounted root and
rboriginalresident. It compares the original 1000DEC0 dispatcher, method
changes, independent ages and transition fields against the mounted
host traces. The probe substitutes graphics and audio services, supplies
the end signal from the mounted 120-frame clips, and controls the touch
edge. The native run uses the AFP timelines and real cabinet input port
with injected contacts. The ordinary fixture submitted 222 result frames
per route. The skip fixture submitted 108 each. All 660 matched.

The controller tests check slot 189 and every converged counter. The
Windows captures use a diagnostic rasterizer and omit the final Metal
transition. They do not establish pixel or audio parity. The mounted process 71 test covers the guest menu and background. Physical parity remains open. The next guest call is 100C2300.
The independent Release security check remains in place.

## Guest result continuation

The offline result owner now dispatches 100C2300, 100C1830 and
100C16C0 after the 100C2D10 outcome. The two actual chart fixtures use
the unfiltered branches. Each run ends after the parent has processed
the result and issued its next scene request.

| Original call | Restored behavior |
| --- | --- |
| 100C2300, 1007FCA0 and 1007C100 | Clear the offline session on entry. Dispatch normal and local stages through states 0, 1, 3 and 4. |
| States 4 to 6 | Handle level-up delay, the slot-189 fade and restoration, cue 6740, the original character movie and its exit label. Resolve the rank portrait through the mounted characard_r_00 atlas at row 75. |
| State 7 | Wait for age 60 when the first result award vector has entries. Queue 1012FE70 and use the existing release-window dispatcher. Empty lists proceed immediately. |
| States 8, 9 and 13 | Use the composed NEXT button and the menu timer. The 10286508 row-six value is 30 seconds. Event mode disables expiry. Input edges are sampled after dispatch, so button state is consumed on the following update. The guest share and list buttons remain disabled. |
| 100C1830 and 100C16C0 | The ordinary guest path queues the outgoing transition, clears the result network fields and returns argument zero through the mailbox. Extra-stage announcements have a separate pending branch. |

An exported root needs a frame. A nested zero-frame AFP target has no
display commands. Re-resolve the two button state placements after
the parent is attached to the music panel. The control and its visual
then share the same transformed position.

| Host fixture | Result frames | Interactive polls | Returned child |
| --- | --- | --- | --- |
| Normal, song 700 | 238 | 6 | 25 |
| Local, song 646 | 2033 | 1801 | 25 |
| Normal, rank and award fixture | 828 | 6 | 25 |
| Local, rank and award fixture | 2623 | 1801 | 25 |

The second isolated battle root shares the session stage cursor after
the first return. It now omits the first-play guide and selects song
646 with the same input gesture. The test checks the earlier stage
via its saved index. The two fixtures are separate battle roots, not
a continuous two-song playthrough. In the rank fixture the harness
supplies one character notice and an upgrade flag for presentation
only. The ordinary runs have no such injected awards.

The result-entry verifier also runs the original continuation callbacks.
It supplies the timer tick, button edge, graphics services and process
mailbox. The ordinary paths match 1,827 post-outcome callback records.
The rank and award variant is checked in the native mounted test.
Physical input, full overlay presentation, network matches, card-only
features, extra-stage entry and final results remain unverified. See the continuous guest fixture below. The physical security check is unchanged.

## Continuous guest play and card-out admission

Run `rboriginalresident --multi <root>` for the timeout and retry
route, or `--multi-guest` for the direct guest route. Each starts with
fresh game data and its own deterministic RNG seed. The host prepares
the BM2D layer table, retires the boot primitives and starts process 2
using the 74 registrations from the supplied module. No isolated
tutorial, mode or battle runs before this application. This test starts
after the cabinet self-check boundary and leaves Release boot unchanged.

The application selects 4, 13, 14, 15 and 16 before any coin edge.
START is followed by 32, guest, one player, tutorial decline, 22 and
23. The parent enters process 8 once. The same dispatcher, AVS tasks,
display, audio engine, input adapter, network owner, RNG and session
data remain live for all three stages. The test follows the 100ECF40
cursor and checks that each new selection owner exists when the parent
yields. The public scene interface no longer exposes an arbitrary
return target. Only the isolated dispatcher tests can post one.

The display path uses OriginalBm2d::composeGameFrame for both the
application and host runs. It submits the same scene movies, menu,
cabinet captions, touch effects and fade, in that order. Motion
inputs come from the scripted panel through the [native sensor and
calibration path](ORIGINAL_CABINET_INPUT.md#native-ipad-input).
Process 37 retains its 100A4A60 field until scene teardown. At speeds
1, 2 and 3 the input session checks bottom, top and lane offsets of
(12,89,14), (24,178,28) and (37,268,42) respectively. The following
numbers are from the mounted run with RNG seed 123.

| Stage | Song | Local points | Rival points | JUST contacts | XP | Card level | Child |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 1 | 700 | 709 | 585 | 117 | 709 | 0 | 25 |
| 2 | 646 | 784 | 639 | 130 | 1493 | 1 | 25 |
| 3 | 646 | 784 | 707 | 130 | 2277 | 2 | End |

Each repeated chart receives independent copies of the two previous
note arrays. The third run starts with 130 collected hits on side one.
The test compares every earlier 1,780-byte stage row after each return,
checks the play counter and checks both changes of card level. The
listed scores describe native fixture runs, not a cabinet trace.

A touch in the mode panel confirms the normal mode against the offline
local services. Process 23 posts target 8, which 100ED970 sends through
both explicit-target entry calls. The same parent receives the terminal
battle return. 100ED610 selects 31 for the guest, using a zero argument.
Processes 70 through 74 remain active throughout.

10001E90 and 100BC940 create a 232-byte CCardOutScene with tag 102921A4.
100BE020 snapshots the account flag. The 100BDFE0 worker requests rows
21, 22, 57 and 58, retaining localized companion atlases. 100BD560
constructs ten movies, two button compositions, four regional text
bindings and two buttons. 100BDE37 writes the guest end timestamp and
battle mode to the account owner. The first guest callback is 100BD3C0.
The result movie verifier also compares all ten card-out descriptors
with the original instruction range ending at 100BD72F.

100832A0 resets two callback records and clears three pending queues.
The guest scene plays slot 189 variation 4 and draws the
regional UTF-16 message at the animated base_guest marker. The host
fixture checks 359 displayed frames on timeout and 89 with a press at
tick 90. Both paths continue through the same application parent.

## Guest game over and switch playback

At 100BCB40 the native owner stops the scene voices. The unsigned difference
between account +160 and +136 is divided by 1000. If bit 31 of the quotient
is set, the duration becomes 600. EA3 ordinal 67 at 100198F0 receives
selector 10 with this duration. The existing bookkeeping worker owns the
counter and its write policy. No player record or delayed submission is created.

On the ordinary guest branch, mode 17 uses speed 1. The cabinet +48 value
is restored to +16, continuation +40 runs and 10090650 resets 25 owners
including the six stage rows. The battle buffers and repeated chart copies
are released. Movie 9 starts above the guest layers. The shared 100A6690
random draw selects slot 127 through 130 from 10292614, followed by 194.

100BC7F0 arms the process 72 method 10076FA0. 10008D60 commits it in the
layer-6 pass. The switch_00 timeline reaches cover at index 14 and stop
at 15. Scene 31 posts its return on the following layer-4 update after
cover. The normal detach at 100BC880 stops voices, releases child owners,
posts /coin/end locally and enables TEST. An interrupted startup does
not post a completed game.

Run `tools/verify_original_card_out.py <root> <host-executable>` with
the resident test executable. The isolated PE comparison uses controlled
service calls and the measured switch labels. It checks method, pending
method, both states, both clocks and pending-state flag for 828 dispatches
on timeout and 358 on touch. The mounted fixture checks both early presses,
359 or 89 message frames, 451 or 251 game-over frames and 16 switch frames.
The controlled AVS clock advances at 60 Hz with a 735-sample audio
step. 100BEF70 stores the guest start at account +136 and 100BDE37
stores the finish at +160. The PE comparison consumes both timestamps
and checks the original duration call against the native calculation.
The three-stage example recorded 390 seconds of simulated session time.

## Return to the attract parent

The scene 31 return removes the child before the next parent update.
100ED610 selects 4, and 100ED970 writes 4 to +44 and +48 and 31 to
+52 on the original 64-byte parent. The direct path records 4, 32, 22,
23, 8, 8, 31, 4. Timeout adds 4, 4, 32 after the first 32 because
100BEC40 sends an explicit target. The isolated PE runs 100ED970 and
100ED610 with entry side effects and virtual pushes intercepted.
It checks both native traces, the child order and final history.

The mounted run includes the application mailbox, the 100EDBE0 touch and
cabinet owners and the group-4 screen switch. Switch sheets now use a
separate lifetime so scene 31 teardown cannot evict them while the
cover is active. Retiring the dispatcher releases them even without
another group-9 scene. The GPU recorder checks the retained sheet count.

Service status is a fixture input. The run starts at 3, changes to 2
on battle return to exercise the notice and restores 3 for the new
attract cycle. The normal branch observes a second logo, license and
710 title frames with zero credit. The alternate branch uses the TEST
button from the notice and draws process 38. Photo service discovery,
the clock and player touches are also controlled. Signed-in scene 30,
the optional online owner and real device admission remain open.
