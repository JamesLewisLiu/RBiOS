# TEST lamp sequence and output requests

The [I/O menu](ORIGINAL_TEST_IO.md) admits `CIOLampCheckTestMenuScene` (41) from its second row. The native layer-4 factory checks `10002410`, the 160-byte size and `10291004` identity. It uses the same [process mail](ORIGINAL_TEST_FLOW.md), resident buttons, fonts and Metal renderer as the rest of TEST. The only normal app root remains 0. The supplied offline configuration still reports the real unavailable USB condition, not an operational cabinet.

## Controller and timing

| Original | Native effect |
| --- | --- |
| `100D6F30`, `100D6F80` | Zero position +128, selection +132, tick +136, phase +140 and fifteen indicators +144..158. Read title, subtitle, instruction list and button mask from `102550B8`, `102550C4`, `1036743C` and `10367434`. `100DD7C0` clears pressed, not repeated. Start in ALL. |
| `100D6C40` | Use the **previous** repeated and pressed masks before `100DCF60`. Down or TEST has priority over up. Wrap through 18 modes, reset a changed mode, advance the timers, then request a pop on ENTER or SERVICE. Input for this tick affects the next pass. |
| `100D6B60`, `100D6850`, `100D6880` | ALL requests white on all five groups. Modes 3..17 first request black on every group, then one enabled RGB component. Read each group number from the module at `103703E0 + 20*i`. The runtime initializer `101861C0` supplies the red, green and blue triplets; the on-disk float fields are not live colors. |
| `100D6AD0`, `100D69E0` | AUTO starts on channel 0. Test the old counter against 48. On tick 50 select the next channel, use all white at phase 15, then wrap to 0. The full cycle is 800 ticks. |
| `100D6930`, `100D67A0` | AUTO (POLE SCROLL) first clears all groups and selects pole zero. The same update submits the current pole again. Advance after 22 ticks, rotate RGB after 18 positions and wrap after 1,188 ticks. Preserve both first-bit requests, not an all-poles command followed by a correction. |
| `100D6CE0` | Draw nine mode labels at (70,70), the three channel names from `10375B8C` at y=124, then fifteen ON/OFF values in five rows of three. Use the original blank row, 18-pixel pitch, centered values and red selection/indicator globals. |
| `100D68F0` | The last display pass precedes normal exit. Request all outputs off, retire the owner and resume the I/O menu with its selection preserved. Interruption is a distinct teardown. |

## Device boundary

`1005B230` uses an 18-bit pole mask. `1005AF60` converts each color component to an integer intensity from 0 to 127. The native state holds a bounded, ordered per-tick list of desired outputs. The 12-entry capacity covers a seven-command transition followed by five shutdown commands. The visible matrix reports requested values, **not** measured light output. The device is marked unavailable. No P4IO function is invoked, no hardware result is acknowledged, and no command is saved or replayed later.

## iPad panel preview

The display lease exposes the 18 pole colors and four independent group
colors as a locked 66-byte RGB snapshot. The game transfers the ordered
commands after finishFrame to include the last five all-off requests.
The panel refreshes every 100 ms. Leaving the scene, detaching or retiring
the input surface clears the preview. The TEST matrix and preview describe
the same requested values. Physical output remains unavailable.

## Evidence

`tools/verify_original_test_flow.py` executes the original controller under an isolated dispatcher. It records pole commands at `1005B230` and the converted cabinet channels at the `1005AD30` boundary before hardware access. Four regional lifetimes cover 8,116 lamp draws and 5,648 output requests. Comparisons include each command in order, every mode and indicator, full AUTO and scrolling cycles, title/label/sprite batches, mailbox contents and normal exit. The portable test independently checks both complete counter cycles and first-bit duplication. Only the isolated harness admits TEST directly.

The mounted observation uses real assets read-only; the Apple adapter fixture uses generated inputs. Neither verifies the presence of a physical controller or real lamp behavior. Touch calibration and production TEST admission are not part of this module.
