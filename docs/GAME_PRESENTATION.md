# Original resources to platform draws

GamePresentation consumes restored draw descriptions and supplies original package binding, movie clocks and transformed geometry. It is a platform adapter, not replacement judgment logic. It writes no asset cache or scores.

Create GamePresentation before StageSession. onNoteCreated/onNoteReleased acquire and return complete hidden bindings; onPresentationFrame advances each original 60 Hz tick. Display frames read the prepared snapshot at the same tick. A batched advance still processes all intermediate lifetimes and controls.

Static draws retain original visible dimensions, anchor, angle, nonuniform scale, alpha and blend. AFP applies display-list matrices first, then movie-location anchor and external scale/rotation. Swift uses SKWarpGeometryGrid over those four corners, converting original Y-down to SpriteKit Y-up. z=-originalLayer preserves layer direction; command order resolves ties. Texture keys include the original package to avoid cross-package name collisions.

The initial background is original gmbg_00. Local finalRate >=0.69999999 switches to gmbg_01 at original frame 1. Judgment lines/Top assets come from gmparts. Hold bodies/tails use original bitmaps; Switch bodies/caps, tail effects and Bigbang use original AFP. Files are not exported into substitute resources.

The stage frame uses the original `gmframe_00/gmframe` movie at (-15,0), layer 22, with a top-left anchor. Its normal root stops at frame 3 while bottom-panel children continue from the stage clock. Original same-package textures supply round, difficulty, player labels and orbs. Inherited rectangular clip quadrilaterals pass through the same outer transform as sprite corners and become nested SpriteKit crop nodes. Unbound account text and portrait dummy shapes are hidden and reported in `PresentationFrame.unresolved`. See [STAGE_FRAME](STAGE_FRAME.md).

OriginalAfpMoviePool owns all 37 descriptor types and independent persistent clocks. prepareSwitchMovieDraw preserves hidden playback. Cleanup follows [AFP_RELEASE_ORDER](AFP_RELEASE_ORDER.md): long components, complete Switch body/cap/collection arrays and tail, then head on/off. Same-tick cross-note ordering and complete exhaustion semantics need separate validation. The remaining collection consumers still require comparison.

RBGameSession uses this same host-audited pipeline and bridges corners, in-memory images and transient scores to Swift. GameViewController drives it with the audio sample clock. UIKit menus/results are platform entry, not recovered original page scenes.

## Simultaneous markers and note links

10157BB0 clears five counts at CNotePool +25640 before the draw callbacks.
101576F0 accepts up to 128 records per group. Each 40-byte record contains
the origin, rotation, X and Y scales, opacity and alignment. The native
snapshot owns a fresh queue. Each group retains insertion order and drops
only its own excess entries. The renderer reads the original gmobject atlas.

| Group | Texture | Layer | Alignment | AFP blend |
| --- | --- | --- | --- | --- |
| 0 | eff_douji_normal | 64 | center | 0 |
| 1 | eff_douji_naname_red | 64 | center | 0 |
| 2 | eff_douji_naname_blue | 64 | center | 0 |
| 3 | eff_chain_red | 65 | bottom center | 8 |
| 4 | eff_chain_blue | 66 | bottom center | 8 |

10157EA0 and 101563C0 read stage row +1032. Value 1 selects
eff_douji_classic with additive blending for the first three groups.
10155A00 modulates classic head opacity with the note countdown.
1015AC00 clears both head flags once a Switch enters its first segment.
10156D40 emits eligible intermediate markers with their own opacity.
10158A60 supplies endpoints and combined opacity for a linked note.
1015D0F0 omits links shorter than 36 pixels and scales a 46-pixel strip
to the measured distance. Just Reflec redirection and replay collection
remain separate from these markers.

Run `tools/verify_original_note_effects.py` with RBIOS_GAME_ROOT set to
the mounted game directory. The isolated comparison intercepts the
sprite creation and transform setters. It compares 1,358 commands
across both styles, empty frames, mixed groups and overflow. The existing
long graphic comparison covers the Switch cap producer separately.

## Validation

10159E10 calls 101568E0 or 10156870 on Switch reasons 5, 7 and 8.
The body and tail-background instances in pools 27 through 29 each
receive a label seek even on two consecutive successes. 100297F0
forwards the label to 1002A520 with both flags set. StageSession records
that tick before the next draw. GamePresentation applies the seek once
per instance, including clipped body segments. A KEEP event advances
the replay cursor without resetting the animation. The head and
intermediate caps retain their independent playback rules.

The [manual Switch test](STAGE_SESSION.md#manual-switch-sequences) exercises
the mounted AFP movies. For the direct three-segment input the body clock
starts at tick 60 and restarts at 120 and 180. The final boundary at 240
retires the actor before frame submission.

~~~powershell
python -B tools/build_host.py
python -B tools/audit_presentation.py ..
.build/rbgamepresentation.exe .. 1 6k60_lastboss_w 1
~~~

Before the frame integration, all 2,309 enabled catalog charts passed with 522,082 sampled display frames, 22,085,142 draw commands and 131 original bitmaps. Movie controls advance every tick; full draw sampling uses stride 30. After frame integration, four charts across all difficulties pass with 738 samples, 36,542 draws and 139 bitmaps. The targeted WHITE HARD chart passes all 7,498 ticks, 635,983 draws and 195 bitmaps, including Switch/Bigbang/hold objects. The full catalog drawing audit has not been repeated with the new frame.

Reports remain in ignored .build output inside the analysis directory. They contain metadata, not exported media. Host command/bitmap checks do not establish SpriteKit pixels, device performance or audible synchronization. The frame implementation at `9cbc657` passed the Apple archive and all 21 simulator tests, including nested-mask GPU checks at 50/75/100%. A user screenshot shows stage completion after the earlier viewport correction. The new original frame graphics require device installation testing.

## Early stage retirement

The life gauge check in 10160620 can latch game +177 while live actors
remain. 1015EA10 then requests phase 3. The phase transition passes
through 101536F0 and 101532D0. 101504D0 and 10150490 enable the
shutter and seek it to the start. The original 10150530 descriptor
uses package 34 and layer 27. The supplied 120-frame export stops at
frame 49 and stays closed during the rest of the retirement callback.

At age zero 1015FB80 sets both players' retirement flags, stops the
first stream and plays sys_failed_close in SD9 slot 227, variation 0.
Ages 0 through 120 continue advancing primary note actors, the 200-slot
particle reserve, unscored judgments, source launches and panel effects.
The stage clock increments and actors retire through the frame-end pass.
The retirement callback omits the ordinary score-display pass, opponent
sound cursor and sound drain. The existing score gate at 1015F8C0 keeps
later events out of the score and stage recording. The done byte at game
+176 is set at age 120 before the last actor update. Phase 4 writes
the result and restores the previous sound bank.

### Verification

With RBIOS_GAME_ROOT set, `tools/verify_original_stage_retirement.py`
compares six boundary ages with the original routine. Scratch receivers
check the order of the original calls, flags and audio requests. Native
state, single-shot stop and cue, and clock progression are checked through
the host test adapter.

The --multi-retire route selects WHITE HARD in round three. The host
fixture supplies the life option in memory and sends no play contacts
during that round. The real judgments exhaust the gauge. The host checks
121 retirement updates, motion between all 120 adjacent frames, 19
subsequent unscored judgments, and an increase from 37 to 43 launched
objects. The stage records eight local events. Both scores stay unchanged
through the shutter sequence. The failed result uses the original failure
layers and the session returns to title. This test does not set the
retirement flag directly.

## Life warning

The frame controller at 1014BFF0 commits its queued callback before
updating the current age. The first age is zero. The two original
movies, danger on layer 77 and danger_eff on 78, share visibility and
opacity. Changing visibility does not restart either movie.

| Address | Behavior |
| --- | --- |
| 10154B90, 10154A60 | Modes 1 through 4 select current and maximum gauges at +20 and +60. Round each value upward. Mode zero and invalid modes return 9999. |
| 1014C2A0 | Hide both layers. A nonzero option queues the warning when the rounded current value is at or below the rounded maximum times the float constant 0.3. |
| 1014C120 | Show both layers on entry. Fade from zero to one across 20 ticks. Only at full opacity can recovery queue the fade out. |
| 1014CCE0 | Fade from one to zero across 20 ticks. Queue the idle callback at zero. |
| 10006D60 | Round the time fraction to binary32 before the interpolation and clamp. |

The host fixture supplies the life option in a temporary stage row for
its first song. It does not edit the stored settings or force gauge
values. Skipping five ordinary heads produces five misses across four
sound ticks. Subsequent hits restore health. The warning appears on
stage update 933, stays visible for 3,007 updates and is absent from
3,940 onward. A separate display check compares the 14 original draws
at frame 20 before, during and after the warning.

Run `tools/verify_original_stage_danger.py` with RBIOS_GAME_ROOT set
to compare 944 frames across 19 controlled sequences. The original
dispatcher and callbacks execute in isolation with scratch display
receivers. The host fixture verifies threshold and feedback behavior.
Operator selection of every life setting and physical iPad rendering
remain separate checks.

## Full Combo and Excellent

1015F6E0 calls the award actor only after the event count is met and
the selected gauge is alive. Mode six skips the award. The original
medal at 101647C0 requires a clear, the full-combo flag and exactly
the expected number of judgments. Bit 0 starts the panel. Bit 4 chooses
Excellent when GREAT and GOOD both have count zero. KEEP does not
disqualify a long note.

| Address | Restored behavior |
| --- | --- |
| 1014EC50 | Bind 19 movies from package 36. The opponent display option comes from row +0x424. |
| 1014A130, 1014F220 | Find up to five final lanes per side using hold and Switch durations. Align each line at bottom center. Rotate the rival lines by pi about that anchor. |
| 1014EA80 | Restart the side's text, effect and five lines. Start the darkening clip only if it is inactive. The opponent option suppresses the rival burst and darkening request. The text and lines still start. |
| 1014F140 | Track the requested text and burst masks in index order. Stop scanning on the first unfinished clip. Finish only after all tracked clips have ended and at least 170 updates have elapsed. |
| 100A6950, 100A68F0 | At local age 20 play SD9 slot 132 and, once per panel, one of three voices. The voice index uses the low 31 bits of one shared random word modulo three. Slots 108 through 110 are Full Combo and 111 through 113 are Excellent. |
| 10160510, 1015EA10, 1015EA80 | After advancing the stage clock, check the object launch count, panel and peer flags before requesting the result phase. |

The combo panel advances before the Just Reflec effect queue in
10153D20. The age-20 voice therefore consumes its random word before
a simultaneous particle. The isolated 544-case comparison is in
`tools/verify_original_stage_award_order.py`.

The 0x9C actor mirrors active and done at +20 and +22, side flags at
+108, tracked layer flags at +110, age at +132, side kinds at +144
and +148, and the one-shot voice latch at +152. A local award resets
age, while a rival award can overlap it without resetting that clock.
The BM2D adapter advances each instance independently. The supplied text
and darkening exports have 180 frames. The bursts and lines have 120.

### Stage admission to results

1015E750 increments game +108 when creating either a source or a
judgment-linked object. Game +120 counts judgment events, including
sustain events. Reaching the minimum tick requires the former count
to reach sheet +64. The combo actor must be inactive or signal done.
When game +101 is set, game +136 must also be set. The end check does
not manufacture that signal. Retirement has priority and requests phase
3. At or after the minimum, the chart duration plus 660 ticks releases
any remaining wait.

### Verification

With RBIOS_GAME_ROOT pointing to the supplied tree, run
`tools/verify_original_stage_combo.py` after the host build. It compares
1,152 stage exit decisions and 17,280 panel updates against the original
instructions. The fixture supplies AFP end times and audio receivers.
It checks short and long clips, both sides, staggered awards, the shared
layer, repeated notifications, voice IDs and random state.

The mounted guest routes use the normal cabinet input, including
simultaneous taps and held contacts on song 700. The Full Combo route
delays the first ordinary tap by three ticks. The Excellent route uses
the nominal tick for every tap. Each route produced a 214 combo, 78
KEEP judgments and no misses. Full Combo scored 942 at 99.77 percent
with one GREAT. Excellent scored 944 at 100 percent. Both updates
started on stage update 5,886 and finished on 6,065. The panel held
the result transition for 59 updates beyond the song boundary. Both
routes completed the next two songs and returned to title.

These are host display-list captures and controlled input traces.
Final device blend, sound latency, peer behavior and end-to-end cabinet
parity remain unverified.

## Hold exit particles

10159B30 interpolates the remaining hold endpoint and calls 101589B0
at three-tick intervals in states 2 and 3. The local exit counter comes
from note +300. The current endpoint is at +316/+320. A side-one note
with option +236 set to one skips the request.

| Address | Behavior |
| --- | --- |
| 10157A60 | Reserve the first inactive actor out of 200 at note pool +36. A full pool consumes no random values. |
| 101589B0 | Reserve before testing remaining time. Only a positive value launches a particle. |
| 1015BB70 | Draw an angle, distance cap, rotation and sign using 100658E0. Limit the tail vector to 80 through 150 pixels, rotate it and advance back toward a center sampled on an 18-pixel semicircle around the head. Duration is at most 25 ticks. |
| 1015FC60 and 10006770 | Update the reserve after processing note motion and before CPU and player judgments. A new particle advances immediately. |
| 1015BA70 | Derive integer coordinates from the initial position plus velocity times age. Increment age and hide at expiry. |
| 10157BB0 and 100067A0 | Visit visible slots in original order after the note head actors. |
| 1015B9D0 | Draw eff_just_red_00 or eff_just_blue_00 from gmobject with centered alignment, layer 63, additive blend and 0.25 opacity. |

The original scene allocates 0x90 bytes per slot. Native publication
updates the active flag, position, origin, age, duration, opacity and
velocity. The typed color chooses the texture without a Windows string
pointer. If the sampled endpoint exactly equals the randomized center,
the original SSE float-to-integer conversion produces INT32_MIN. The
renderer omits that offscreen sprite and retains its RNG consumption.

### Verification

With RBIOS_GAME_ROOT set, `tools/verify_original_hold_sparks.py` runs
979 frames through the original allocation, launch, update and draw
routines. Scratch receivers capture sprite submission and alignment.
The test compares 33,424 visible particle states, float fields, four
random words, color, opacity, slot reuse, saturation and final retirement.

The mounted --multi-hold guest route holds all three local long notes
on song 700 using the cabinet input port, including simultaneous contact.
The three heads receive JUST and the three tails receive KEEP. The
fixture saw 272 visible local launches, 520 across both sides, 11,980
visible updates and a peak of 36 simultaneous particles. It scored 817,
784 and 784 before returning to title.

The shared RNG now advances by four words on each valid launch.
The scripted WHITE HARD round changed from 3,332 to 3,348 local points,
with 557 JUST judgments and 468 local sound commands. The 174 Switch
boundaries remained JUST. The 9,236 automatic and no-contact summaries
still match their saved counts and completion ticks. Those summaries
do not compare individual manual judgments or prove whole-game parity.
A cabinet trace and physical iPad run remain necessary.

## Wall actors and display options

The active stage copies row +0x414 into note +236 at 1015B7B0.
The setting is scoped to the current session. A value of one suppresses
the opponent head at 10159520 and the corresponding wall request at
10159CA0. The linked belt at 10158F20 is allocated for a local note
or when the option is zero. The actor stays in the simulation and its
judgments, score and sound cursor continue to advance.

| Address | Original behavior |
| --- | --- |
| 1015B3F0, 1015B250, 1015B0D0 | Test the current motion tick after position integration in normal, long-route and Switch-entry states. |
| 100A3C90 | Scan the indexed times at +324 in order. The first time whose value plus 0.5 truncates to the current tick wins. The extension at +348 has no index. |
| 10159CA0, 10153980 | Look up the selected intermediate at +76 and resolve the actor in the panel's +148 table. The sentinel -1 produces no request. |
| 10147FB0, 10148150 | Allocate side pairs for selectors 0 through 8, 16 through 24 and 28 through 34. Snap lateral positions to the field edge. |
| 101480E0 | Return the prior slot, acquire pool 13 or 14, apply the actor position and additive blend, seek frame zero and play. Active actors restart in place. |
| 101480A0 | Release on the end-of-movie signal and remove the inactive entry on the queue cleanup pass. |

The supplied gmparts exports exp_kabe_red and exp_kabe_blue each have
60 frames at 60 Hz and a 172 by 172 registration area. Their exported
sprite timelines contain no display-list tags. The native player follows
the actual slots and timing. It adds no replacement artwork. Global
binding behavior and the final appearance on the cabinet remain open.

### Linked route decisions

On a rejected age-three local flick, 1015B3F0 calls 10158A20 for the
first successor of a normal chain head. Only top holds receive the +416
transition flag. Traversal continues through other kinds. On an accepted
redirect 1015A7C0 copies motion from the immediate predecessor and uses
integer X and Y as the new floating-point position. Source-flagged
successors take the motion start. Initial linked creation uses the same
position rule.

### Verification

With RBIOS_GAME_ROOT pointing to the original directory, run
`python -B tools/verify_original_wall_effects.py`. The isolated original
functions drive real queue and allocation logic with scratch display
receivers and an explicit end signal. The 3,744 cases include threshold
ties, absent destinations, hidden opponents, all 50 actors and 1,005
restarts. The same tool supplies success and failure at the gesture
boundary for 1,536 four-successor chains across three tick ages.

The resident guest fixture checks the slot, start tick, position and
lifetime. WHITE HARD produced 495 distinct requests and 495 starts,
including 328 end-of-movie callbacks. Repeated contacts can restart
an active actor before its prior movie ends. The display-setting test
also checks that hiding the opponent leaves the counterparty score
intact.

## Judgment text and hit effects

The mounted stage sends scored events through the two original visual
callbacks in 1015F8C0. A MISS with note +426 clear skips both callbacks.
Game +208 equal to one hides side-one feedback. The note exports the
judgment-time position and velocity before the frame-end transition.

| Address | Native behavior |
| --- | --- |
| 1015ED80, 101539E0, 100A50B0 | Select one of six lanes from note X and region. A missed top uses the lower lane. |
| 101484D0, 10148510 | Position each side's six actors at the original anchors. Restart the grade movie from pools 0 through 4. |
| 101485A0 | Count down from 30 on the update pass. Return the movie on reaching zero. The first decrement is on the launch tick. |
| 1015ECD0, 101588A0 | Use the integer part of position minus displacement. Long notes use current position. A regular miss uses the field edge for Y. Top misses have no impact. |
| 10153A50 | Advance one modulo-ten cursor per grade, shared between two player columns. The original pre-roll uses the same ring. |
| 10148980, 10165540 | Select hit, Big Bang, KEEP and damage movies from pools 5 through 8 or 9 through 12. Center the layer, position the movie and restart it with additive blending. |
| 10148940, 1002A7B0 | Release an impact at the last frame of its own export. |
| 10006530, 10153D20, 10153840 | Insert requests into the first free entry, sort the 512-entry queue by allocation token, update, then remove inactive entries against the changing count. |

The BM2D adapter shares each original timeline across its instances.
Each slot has an independent playhead and origin. Allocation order is
represented by native tokens. Exact ties in original heap addresses and
hardware blend output have no full-device comparison.

### Damage and Big Bang feedback

10150670 restarts the corresponding damage clip. The panel option at
+116 suppresses a rival flash when nonzero. The current adapter plays
one export length per request and resets the clock on a new hit.
The precise end of an unbroken damage animation still needs a cabinet
trace.

For a local non-miss on kind 3, 1015FA24 checks game +212 before
10153630 seeks the frame, foreground and background clips to "on".
100297F0 and 1002A520 forward opcode 0xF09. In libafp-win32.dll,
100B2050 calls 100235D0 and forwards the stored label index directly
to 1002F040. The three clips use the raw movie-clip label API. The
frame's preceding stop would hold it still if the seek were one tick
early.

### Host checks

Set RBIOS_GAME_ROOT and run `tools/verify_original_judgment_effects.py`
after building the host tests. The original game functions use scratch
display receivers. The fixture compares 3,000 grade lanes, effect pools
and positions, checks all 30 label ticks, and records four damage gates
and the three Big Bang label requests.

The mounted guest fixture compares every presented restart against
the requested lane and tick. Two judgments sharing the same lane and
tick produce one visible text restart. Different slots sharing one
movie can have different ages. The WHITE HARD route observed 1,692
grade restarts and 1,790 impacts across 1,800 processed events.
The separate --multi-bigbang route used cabinet contacts for all 14
local Big Bang notes on song 700. The round had 131 JUST judgments,
83 damage flashes and a score of 799. Both routes returned to title.
These are host renderer checks. A physical iPad comparison is pending.

## Just Reflec presentation

The outgoing note owns the launch effect. 10154563 installs six effect
actors. 10153BA0 selects the first inactive actor. At 1015CB90 the first
movie uses pool 17 or 18 for a regular target and 19 or 20 for a top
target. The second uses 21 or 22. Both indices depend on the receiving
side. 10164A10 resolves the color from the stage movie settings. Each
pool has five slots. A failed acquisition stays absent for that launch.

1015CB90 resets each layer to frame zero and starts playback. 1015CCD0
applies the owning note's position and the angle between the positive
vertical reference and its velocity, using separate float stores. The
10029800 and 100297B0 calls restart recycled layers. 10159A20 and
1015CC90 detach both movies at judgment before the note finishes fading.

In the supplied gmobject package, the body exports contain 124 frames.
Both 20-frame head exports have an empty display list. Playback still
occupies the original slot on layer 63. The visible body uses layer 36.
Each actor keeps its slot until the final detached particle has faded.
The two movie slots can return to their own pools sooner.

### Particle emission and release

1015CF30 creates 32 particle records per actor. 1015CCD0 updates live
particles first. Every second attached update, 1015CAB0 selects the
first inactive record. 1015C920 draws a texture index in [0,2], then
two offsets in [-18,18] from 10065880 in the shared stage stream.
The original chart color at +280 selects a group of three textures in
1036BF34. 1002A2D0 maps blend selector 1 to 8. BM2D centers the sprite
on layer 63. Each particle starts at opacity 80, stays at its launch
position and loses three units per update at 1015C790. It goes inactive
on the 27th subsequent update.

The attached actor retains the typed note owner in StageSession. The
panel publishes actor position, color, phase and active state in the
existing 0x12C records and writes the integer attributes into their
0x3C children. Sprite handles at +40 remain owned by the scene. No
native pointer is stored in the old 32-bit owner field. The stage
consumes these random numbers once per logical tick even when no
display frame is requested.

### Meter and frame limits

10164FC0 calls 101645C0 for both players before 10155460. Displayed
meter at +96 moves toward the actual meter at +100 by two units on
charge and ten on discharge. The rate override at +120 approaches +124
by 0.002 when enabled. 10150BF0 splits each displayed meter across
five logical cells. 10073E30 updates attached cells only.

The constructor at 1015137B supplies 106 as the maximum frame request.
The two supplied colored cell exports each have only 98 frames.
libafp-win32.dll 100B1E10 dispatches opcode 0xF08 to 100B22B0, which
limits a request to the last valid frame. The native display applies
this bound after scaling. Attachment lookup still uses the parent
display list at frame zero. Later placement changes are unverified.

### Checks

- Run `tools/verify_original_reflec.py` with RBIOS_GAME_ROOT set. In
  addition to the gesture cases, it compares both original pool indices
  and angle bits for 1,152 vectors and side/region combinations. Scratch
  receivers collect the original positions and orientations. A further
  828 ticks cover twelve emission and release sequences. The fixture
  drives the active-child pass and compares original particle selection,
  coordinates, texture, opacity, phase, actor lifetime and all four
  random words after each tick.
- Run `rbgamepresentation --reflec-movies GAME_ROOT` to test 500 frames,
  2,500 layer commands, restart, release and pool exhaustion using the
  original files. This is a host display-list test.
- `tools/verify_score.py` compares 140 player display updates, including
  the override-rate branch, with 101645C0.
- The mounted `--multi-reflec` route exercises a full meter and six local
  launches. Its successful completion after reaching the 98-frame cell
  boundary covers the earlier out-of-range failure. Song 700 emitted
  397 particles with 792 moving and 152 detached actor updates containing
  visible sprites. The local results stayed at 769, 784 and 784. The
  opponent results were 595, 652 and 703 before the hold particle pass
  and are now 585, 685 and 692. These are repeatable host results.
  Original full-stage random ordering still needs a trace.

## Stage preparation and display sampling

Before playback, the bridge decodes the five supported stage packages in memory and SpriteKit preloads their textures. The current original resources contain 671 textures with about 45.4 MiB of decoded BGRA pixels. A 128 MiB decoded-pixel limit rejects oversized preparation; UIKit image storage, encoded archives and GPU copies require additional memory. No filesystem asset conversion occurs. Judgment input segments advance logic independently, then produce only one bridge render snapshot per batch. See [RENDER_TIMING](RENDER_TIMING.md) for the separate display interpolation and its latency limits.
