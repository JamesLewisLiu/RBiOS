# Cabinet controls and original TEST input

Swipe inward from the **right edge** of the game display to open Cabinet controls. The panel is available after the first game draw. It offers TEST, SERVICE, COIN, the four directions, ENTER and a session card field. Close it with the close control, the dimmed area or the accessibility escape action. The display also has a Cabinet controls accessibility action.

**These are input requests.** The panel cannot make a USB device, coin mechanism, card reader or EA3 account available. The original [device checks](ORIGINAL_DEVICE_BOOT.md) reach row 1 without an input provider or row 2 with iPad input and no security service. Neither row admits TEST. No TEST view is opened over the game and no check, scene, eligibility or cabinet option is edited by UIKit.

## Top bar controls

The iPad startup bar shows TEST and SERVICE as two separate momentary
switches. Each uses the same press, hold, drag, release, cancellation
and VoiceOver activation behavior as its counterpart in the cabinet
panel. The native port supplies the original repeat timing and retains
short taps between polls. A switch cannot change scenes or override a
device error. Both buttons are disabled without an active display lease.
The cabinet panel takes over during a right-edge gesture. The bar resumes
when the panel closes. Replacing or suspending the surface releases keys.

Service URL is a separate setting. A bare host and port use HTTP. A full
HTTP or HTTPS address may include a path. The suggested address comes
from the user and only becomes a preference on Save. The editor shares
remoteEndpoint with the existing server editor. Saving enables anonymous
[service discovery](EA3_CONFIGURED_DISCOVERY.md) at startup. Clearing
returns to offline mode. Neither cabinet switch performs a network test.

## From the panel to CApp

`RBOriginalDisplay` binds an `RBCabinetControls` wrapper to a new `CabinetControls` port for each native display lease. Buttons submit down/up events. Repeated down notifications are idempotent. A tap that starts and ends between two game polls survives as a down and then an up. At most eight alternating changes per key are retained; excess transitions coalesce in pairs, preserving the final level. Different keys can change on the same tick. A lock covers the producer state and one complete sample, never an AVS or rendering operation.

`OriginalGameMain` samples the port once in the device slot of `10169D00`, before graphics and the process passes. No UIKit timers or display-link callbacks produce repeat events. The hardware check and the native controls are separate: `OriginalDeviceBoot` still requires an actual endpoint provider, and the input surface is not a USB handle. COIN contributes one input pulse on each rising edge, not a credit, saved balance, machine accounting write or network request.

Closing the panel releases every key and discards any queued taps. If a held key was already seen, one neutral sample precedes any new press. Drag exit, touch cancellation, backgrounding, window detach, retry, scene teardown and replacement of the display token release their associated inputs. A retired port cannot send to a later run. The port holds a manually entered eight-byte card request in memory only. The original `cardunit_card_read2` caller at `1005D4D1` uses eight bytes and `1005D518` rejects all zeroes. The panel accepts exactly 16 nonzero-as-a-whole hexadecimal digits. It clears the secure entry field when submitted or hidden. Eject and teardown clear the retained bytes. Reports expose only an input level and change flag, never the identifier. No card type, successful read, login, registration or score transaction is synthesized.

## Original calls and fields

| Original address | Restored behavior |
| --- | --- |
| `1005AE80` -> `1005AC60` | Accumulate the first unsigned 16-bit coinstock delta at driver +4. Two input reads project first-port bits 1, 3, 4, 2, 5 and second-port bits 2, 5 to the seven driver flags. Held, pressed, released, repeated and countdown are at +8/+12/+16/+20/+24. |
| `1005AC60` | Any level change reloads 18 and repeats only new edges. An unchanged mask decrements first, then repeats the whole mask and reloads 12 on a nonpositive count. Holding TEST repeats on ticks 1, 19, 31 and so on. |
| `1005C0D0`, `1005C310` | The enabled 20-byte button owner maps low bits to `4000`, `8000`, `01000000` in its pressed, held and repeated words. The held-only accessor additionally maps bit 3 to `10000`. The original help pointers at `10366E70/74` distinguish TEST selection from SERVICE confirmation. |
| `100DD7C0`, `100DCBA0` | Read five names and signed offsets from `10367614` in the verified module. The 64 x 64 rectangles are relative to (540,817). `103671DC` enables up, down and enter on the main page. Both horizontal buttons are available to pages that enable them. |
| `1005EDB0`, `10061CB0`, `1005EE10`, `10066170` | Strict hit testing excludes all four edges. For one captured contact per control, +92..+95 hold level, press, repeat and release. A change resets +96. Touch repeats on the first press, then at ages divisible by 12 from age 18, then at even ages from 120. The first repeated touch after press is tick 25, not tick 19. |
| `100DCF60` -> `100DCD80` | The three TEST words at `12477D3C/40/44` are fresh per pass. Priority is up, down, right, left, enter. The press channel then chooses SERVICE before TEST. The held and repeat channels independently OR both cabinet bits. `updateOriginalTestMenu` can consume this merged frame without a separate UI navigation algorithm. |
| `100EAC8B` | The boot error handler reads new edges only. It consults the two action fields in each of the 30 rows at `10272D80/84`, stride 32. A TEST request has priority; SERVICE is conditional on the region setting and the row. An unimplemented positive scene-mail request is not treated as a completed transition. |

## Surface navigation in TEST

The main page and each I/O page now own five independent button states.
The display only forwards contacts. After the device owner finishes calibration,
the page checks the enabled bits and strict 64 by 64 interiors from the
original table. Uncalibrated, inactive and claimed points are ineligible.
A fresh point captures its ID, including ID zero. The closest eligible point
to the center wins, with slot order breaking ties. Moving out, losing the
contact or disabling the control releases it. A drag back in has no fresh
press. Returning from a child clears the old page capture.

The recovered chain is `100DD7C0` and `100DCBA0` for construction and enabling,
`1005EB60` and `1005EE10` for event updates, `10061E20` and `10061CB0` for the
15-slot search and `10061700` for lookup by ID. The active point and slot ID
begin at offsets 0 and 4 from the record data. Current X and Y use offsets
24 and 28, action bits use 32 and blocked input uses 56. The button uses
offsets 32 and 36 for capture, 92 through 95 for edge state and 96 for age.
The native adapter combines the five controls with the optional panel key
masks before `100DCF60` and `100DCD80` priority selection. LAMP still reads
the previous pass. UIKit cancellation and leaving the scaled viewport
discard a pending tap, while a normal short tap survives one poll.

The original-instruction comparison includes 830 surface updates across all
five buttons. Cases cover borders, blocked input, 144 consecutive hold
updates per button, leaving and re-entering the rectangle, and competing
contacts. The display fixture replays its second 49-frame pass through
logical button centers and checks the same readback as the panel pass.

The mounted `--multi-skip` test uses the native contact port, grid and
calibration after entering TEST from a service notice. It opens I/O, selects
TOUCH PANEL CHECK, checks five grid draws with 992 line vertices each and two
moving marker centers, then uses SERVICE to return. It leaves I/O, selects
GAME MODE, verifies that the TEST flag and progress layers clear, and
observes scene 4 under the existing application parent. The sequence is
`20 → 4 → 2 → 3 → 38 → 39 → 42 → 39 → 38 → 3 → 2 → 4`.

These checks cover enabled page buttons and captured contacts. They do not
establish arbitrary AFP hit testing or physical panel latency. The production
error handler still consults its original policy rows. See the
[iPad lifecycle](IPAD_LIFECYCLE.md) for suspension, cancellation and diagnostics.

## Verification and limits

`rboriginalcabinetinput` checks switch timing, touch acceleration, simultaneous edges, bounded event bursts, explicit release, lock contention, retired leases, in-memory identifier parsing and the native main-menu decision consumer. `rboriginallauncher` holds TEST, SERVICE and up on the actual running owner, confirms row 1 without input or row 2 on native input remains active, then releases all controls and checks shutdown. The Apple fixture additionally checks the bridge across two launch and detach cycles. The Swift panel tests cover button events, keyboard field clearing, background release and gesture registration.

`python -B tools/verify_original_cabinet_input.py --game-root <root> --dependencies <dependencies> --executable <rboriginalcabinetinput> --report <fresh-json>` compares five button definitions, 245 hit points, 260 repeat inputs, 3,724 driver/merge samples, 1,686 panel frames, 830 surface updates and 1,056 error-row cases against the original instructions. CRT allocations and copy calls, input ports, stock deltas, touch slots and the scene-transition sink are isolated fixtures. The real button constructors, state callbacks, TEST priority and error checks execute in the test only. No executable game code runs in the app.

This input path does not implement general multi-contact ownership of arbitrary AFP objects, physical P4IO polling, card-unit negotiation or an entire TEST scene. It does not establish physical input latency or override [TEST readiness](ORIGINAL_TEST_READINESS.md). The [main TEST controller](ORIGINAL_TEST_MAIN.md) consumes these masks when instantiated. The [TEST parent](ORIGINAL_TEST_FLOW.md) now dispatches the page and its return. The [display checks](ORIGINAL_TEST_DISPLAY.md) accept a SERVICE edge or the first unclaimed surface press. Real boot admission and general touch capture remain unverified.

## Native iPad input

The input adapter follows the supplied Spice MBR switch mapping in
misc/device.cpp. TEST uses 02 and SERVICE uses 08 before 1005AC60.
The existing driver owns repeat and stock. Each local coin edge adds
one input pulse only. The panel reports sampled key bits in order
TEST, SERVICE, COIN, UP, DOWN, LEFT, RIGHT, ENTER from low to high.

The coordinate conversion follows games/rb/touch.cpp and touch_packet.h
at the default scale. UIKit first converts into the game surface. Each
finger independently contributes the extrema of its 3 by 3 footprint
on the 48 by 76 sensor grid. Axis centers are rotated and truncated to
sensor coordinates. A local comparison against the supplied Spice packet
decoder matched all 1,044,480 single-point samples. This comparison
covers the normalized surface, not physical touch latency. The native
owner retains the existing 15 contact slots and per-touch identifiers.

100611A0 checks the raw X range. 100613C0 keeps the first raw point.
10061BB0 then maps each native contact into the same logical coordinates
used by the hit regions. 10062670 derives the two slopes and intercepts
from the eight words at cabinet +212, stored at owner +164 through +176.
The default horizontal endpoints are 38 and 730. The vertical endpoints
are 0 and 1360. Each result is truncated after multiplication and addition.
An explicit sensor flag prevents a second projection of logical inputs.
Both tracking modes use the calibrated point before button handling.

For example, a native touch at (698,720) reaches (672,716) on the
sensor grid and (703,716) after calibration. The speed control begins
at X 673. The raw sample would have missed it. The color control at
(695,844) receives (694,842). The comparison script checks the raw
coefficient bits and 15,067 projections in batches of up to 15 points,
including non-default offsets, reversed axes and the default grid.
The mounted three-stage test also checks the stage-specific field
offsets after the next cabinet sample.

The first sample preserves a down edge even after movement or release
between polls. Suspension and detach discard contacts and queued key
transitions. Resume requires new input. A retired port cannot reattach.
The 100 ms control panel readout samples state without consuming edges.
