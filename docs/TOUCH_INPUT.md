# Original touch-slot lifecycle

TouchInput restores logical coordinate snapshots into the original 15-slot contact pool. It does not sample hardware, launch the game, rewrite assets or persist scores.

Evidence: existing decompilation and original instructions, with the fixed DLL hash in [MIGRATION](MIGRATION.md).

| Address | Behavior |
| --- | --- |
| 0x10060E50 | Pool reset |
| 0x10061A60 | Mark near-line samples before slot matching |
| 0x100619D0 | Clear transient state and recycle prior released slots |
| 0x10061E50 | Globally nearest point matching |
| 0x10060FD0 | Update existing contacts |
| 0x10061810 | Allocate new contacts |
| 0x10061770 | Suppress duplicate multi-touch contacts |

`advance(points, config)` accepts up to 25 logical points in sample order and runs once per game tick. It marks near-line points, cleans prior state, computes old-slot/new-point distances, repeatedly matches the globally shortest pair, marks unmatched old slots released, and fills first-free slots with eligible new points. Ties retain slot/input order.

UITouch identities are not original contact IDs. Original IDs increment independently and wrap from INT32_MAX to zero. Even rejected contacts consume an ID when the pool is full.

New stateBits=1, continued=2 and released=4. A released slot stays active for one frame, then becomes inactive with stateBits=255 and ID=-1. selected/captured clear each frame; blocked survives until recycling. History retains initial/previous coordinates, stationary duration, contact duration, age, 20-pixel movement and processed flags through typed fields.

TouchContact.reuseDelay names original slot +60, but the algorithm treats it as a maximum reuse distance, not a countdown. Default -1 is unlimited. Ordinary first judgment sets 40, requiring subsequent matching distance strictly below 40; no per-frame decrement occurs. Global default matching distance is strictly below 2720, from 0x10372084. StageSession supplies original stage distance 70.

The iPad surface is sampled by the [cabinet adapter](ORIGINAL_CABINET_INPUT.md#native-ipad-input). 0x100623A0 retains the raw first point, applies the 0x10061BB0 calibration and selects the tracking mode. Stage 37 retains the speed-adjusted field for touch and drawing until teardown.

## Near-line filtering

10061A60 reads field Y selectors 4 and 6 through 100A4B90. Both must be
positive. The default values are 1098 and 871. The point count is at
owner +220. Y starts at +228 with an eight-byte stride. For each line the
first strictly closest sample wins, starting from a distance of 999.
Both winner indices are protected on both passes. Ties with the winning
distance are also preserved.

10061AFE and 10061B4E skip a line when its nearest point has zero-based
index 1. They also skip it when the nearest distance is above 40. For
the remaining lines the original marks each unprotected point strictly
farther than that minimum and at most 100 pixels from the line.
Point order matters. For Y values [1098, 1148] only the first point can
start a new contact. Reversing the order admits both.

The live owner stores the marks in the byte array at +424. 10061E50
searches all distances, removing a column only after matching it. A
marked point can therefore continue an existing hold. 10061810 checks
the union of filter marks and matched columns before counting or
allocating new presses. A filtered new point consumes no ID, history
entry or ripple. 10061770 separately checks duplicates among the
remaining candidates. The standalone tracker uses the same filter.
Live StageSession ticks consume slots already associated by the dispatcher.

advance does not invent supplemental coordinates. The supplemental-input adapter supplies them separately. reset clears contacts while preserving increasing IDs, matching original pool reset. UIKit snapshot order must remain stable because ties depend on original input order.

## Validation

Run `tools/verify_touch_input.py` with RBIOS_GAME_ROOT pointing to the supplied
game directory. The optional argument is the path to the built touch test
executable. The original comparison uses x87 CW 0x027f. It preserves
the 3,000 post-filter frames, repeats their inputs with filtering and
the stage matching limit, and adds eight hold, release and capacity
frames. The 7,208 mask comparisons also cover line permutations,
disabled fields, equal distances, index one and the 40/100 boundaries.
The local report is `.build/touch-input-parity.json`.

The dispatcher fixture follows a marked hold while suppressing two
new near-line points in a calibrated five-contact sample. The mounted
`--multi-coin-touch` fixture adds one second finger to each of 377
ordinary target taps and checks the live position and number of active
slots. All three result records match the single-finger control.
The tests do not measure UIKit timing or physical device latency.
