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
  opponent results changed from 585, 639 and 707 to 595, 652 and 703 as
  the stage now advances the shared random stream. These are repeatable
  host results. Original full-stage random ordering still needs a trace.

## Stage preparation and display sampling

Before playback, the bridge decodes the five supported stage packages in memory and SpriteKit preloads their textures. The current original resources contain 671 textures with about 45.4 MiB of decoded BGRA pixels. A 128 MiB decoded-pixel limit rejects oversized preparation; UIKit image storage, encoded archives and GPU copies require additional memory. No filesystem asset conversion occurs. Judgment input segments advance logic independently, then produce only one bridge render snapshot per batch. See [RENDER_TIMING](RENDER_TIMING.md) for the separate display interpolation and its latency limits.
