# TEST I/O menu and unavailable cabinet endpoints

The [TEST dispatcher](ORIGINAL_TEST_FLOW.md) runs the I/O menu (39), INPUT CHECK (40) and OUTPUT CHECK (43) as separate layer-4 owners. The same menu now dispatches [LAMP CHECK](ORIGINAL_TEST_LAMP.md) (41). The native root is still `CBootScene` (0). USB error 1 still prevents entry; these callbacks are exercised by an isolated TEST root. No menu navigation, status code, or switch simulates a successful device probe.

## Controller map

| ID | Factory, bytes and vtable | Initialize / exit / update / draw |
| --- | --- | --- |
| 39 | `100022F0`, 136, `10291104` | `1016E5B0` / `1016E3B0` / `1016E3C0` / `1016E4D0` |
| 40 | `10002380`, 140, `10290F84` | `1016ECB0` / `1016E8D0` / `1016E950` / `1016E9F0` |
| 43 | `100024F0`, 128, `10291084` | `1016E820` / `1016E620` / `1016E660` / `1016E710` |

The process records retain the common +52 tick counter. `100DD7C0` and `100DCBA0` select the page labels and five enabled flags. `100DCF60` merges input before page-specific decisions. The typed native owner retains the original title and instruction references, button-mask projection and PE row data rather than executing an imported vtable. The active drawing pass submits BM2D glyphs and resident button sprites. Record retirement happens after draw, not when a post is requested.

### Menu

`103673E8` contains six eight-byte entries: four destinations, a signed-minimum spacer and a signed-maximum EXIT. The count at +128 **includes** EXIT. Navigation wraps the index at +132, skipping only the spacer. Confirmation has priority over repeat; a downward repeat wins simultaneous directions. Resume clears the fresh press, changes title from `10254F7C` to `10254F88`, restores help at `103673C8` and preserves selection. Buttons come from `103673C0`. The spacer retains its original vertical pitch. An unbound destination fails explicitly rather than fabricating a completed check.

### Input and output

The two subpages use the base title at `10256150`, subtitles at `10255180` and `10255018`, and instructions at `10367450` and `10367420`. Both set the watch flag (`10A74354` +12) on entry and clear it on exit, including when the cabinet pointer `12479034` is absent. The missing-driver path is implemented separately from the virtual controls used for navigation.

- **INPUT:** The five on-screen controls are disabled. Holding SERVICE while sending five fresh TEST presses increments +132 and reveals the additional four rows at +136. Holding TEST and pressing SERVICE exits instead. A fresh unclaimed panel press also exits via `100616B0`. The panel does not provide a physical +8 switch bank: the three input rows and optional four extra rows at `10375B48` / `10375B54` use the original OFF string at `102551AC`. No coin-mechanism pulse, lamp output or successful input is invented.
- **OUTPUT:** The flag table at `10367418` enables LEFT, RIGHT and ENTER. ENTER or the TEST-held/SERVICE-edge chord exits. Direction and SERVICE repeats request a blocker change. Without a driver the original path performs no write and still displays OFF (`1025503C`) at (460,88). The native report counts these unavailable requests and marks physical I/O unavailable; no output device, credit or accepted coin is synthesized.

## Verification and limits

`tools/verify_original_test_flow.py` executes the original nested callbacks under controlled services, with the driver pointer absent. Its 48 I/O lifetimes cycle all four regions, fourth/fifth/sixth edge boundaries, both exit forms, contact claims, repeat and separator handling. The comparison covers 1,392 I/O draws (128 with extended indicators), selection and counters, watch flag, glyph commands, sprite submissions, recipient queues, resume and cleanup. The aggregate process comparator includes earlier display and mailbox cases. The command comparison normalizes text and sprite lists separately; it is not a full GPU trace.

`rboriginaltestflow` also tests allocation failure and whole-dispatcher teardown with child 40 active. The read-only native mounted run visits INPUT, LAMP and OUTPUT, both [display checks](ORIGINAL_TEST_DISPLAY.md), and returns to GAME MODE in the fixture. The generated Metal integration checks visibility masks, labels, neutral status colors and the selected row after return. No production entry from process 2, operational P4IO, physical lamp response, touch calibration (42), physical device timing or server result is claimed.
