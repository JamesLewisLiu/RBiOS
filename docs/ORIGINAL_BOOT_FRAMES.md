# First CBootScene frames

The [dispatcher](ORIGINAL_PROCESSES.md) admits process zero during game initialization. `OriginalGameMain::runBootFrames` resumes `10169D00` at the first message poll. The selected offline profile draws five frames before `reflecbeat.dll:1005CD40`. This page documents that prefix. The live owner now continues through the [device task and USB error scene](ORIGINAL_DEVICE_BOOT.md).

## Dispatcher and platform calls

| Source | Native behavior |
| --- | --- |
| `10169D53`, `100B3B70` | Yield to UIKit on the main queue and recheck the window token. A closed view cancels the owner. A sticky resident failure requires the separate error loop and cannot enter normal drawing. |
| `100A1FA0`, `1007B480`, `1005A130`, `100590A0`, `1007A8A0`, `1007A630` | Update the [offline publication](ORIGINAL_GAME_NETWORK.md), heartbeat and endpoint. No active sockets, accept queues, receive handlers or enabled peripheral callbacks on this path. |
| `10024600`, `1005FC00`, `10067E80` | Use the source delta `0.016676668f`. Reset temporary names, font heads, tails, counts, draw cursor and geometry. Require an empty resident list. Advance positive key counters. Neither the shop-closing watch nor any movie instance is active here. This is not general AFP script execution. |
| `10069CB0`, `100EB400`, `100B25D0` | Bind the selected process, allocate its 72-byte callback at scene +44 and initialize seven 268-byte checks. Each has a row ID, status, detail and 256 message bytes. The update owner precedes EA3 commands 3 and 4 and the two progress primitives. |
| `1000DEC0`, `100EB320`, `1005C230` | Consume pending substate +44 when byte +48 is set, reset +56 and +64 and call the current handler. Step zero queues step one only when the old +56 exceeds three. +52 and +56 increment **after** the call. No device task exists to join yet. |
| `10169670`, `100699F0`, `100EB160`, `100EAA80` | Draw the admitted scene. The first two labels use the active game identity and module title. Seven rows use the caption and status arrays at `103764BC` and `103764D8`, separators, and initially empty messages. Do not insert translated labels or replacement art. |
| `10069920`, `1006A340`, `10169891` | The first completed slot advances from state 1 to 2. Drain the outgoing [process mail](ORIGINAL_TEST_FLOW.md) queue (empty on these ticks); the two mailboxes do not swap. Use the signed wrapping deadline, clamp the remaining delay to 12 ms and reserve 2 ms for presentation. Rearm the deadline after Present. |
| `1006BCE0`, `1006B3A0`, `1006B4A0`, `1006B220` | The initial frame has no queued stream changes or active fades. [The live mixer](ORIGINAL_SYSTEM_SOUND.md#live-frame-mixer) continues after music loads. Four module sound IDs select two distinct control rows, 189 and 16. Publish the 80 variation values for each dirty row and clear its dirty flag. Clear ten frame flags and take the next counter sample. |

At the sixth update, just before submitting the device task, the slot is active, callback +40 is 1, +52 is 5, +56 is 0, the progress counter is 6 and scene +48 is 5. The sixth pass has not drawn a frame. The check statuses still indicate the initial state. The diagnostic view is available via **Diagnostics**; **Game** shows the live surface. Neither control sends a cabinet event.

## Read-only update path

`100A0250` -> `100A01F0` -> `100A0150` creates the 1,076-byte owner, its four-byte proxy, and the `/e_drive/up` path at +564. Source removal is ignored by the caller. The port declines removal **and** creation, uses the mounted path resolver and opens and closes the existing directory. A missing, linked or inaccessible path is an error, not a fabricated mount. No original directory, cache entry or package is modified.

The AVS task at +24 uses the source 8,192-byte stack request and priority 2. It runs the cold part of `100A0140` -> `1009FD20` with the existing EA3 package lists. A null descriptor takes steps 0 -> 2 -> 3, then an interruptible five-second retry. An actual list is read and closed; a positive transfer request stops at step 4 without downloading. The caller clears byte +4 and issues EA3 export 138 commands 3 and 4 with zero (`1001FF90` -> `100201D0`, `10020180`). These clear the two deadlines, not player or bookkeeping records. Cancellation sets byte +6, wakes the task and joins and releases it before EA3 teardown.

## BM2D and Metal

`10136E40` requests the hidden fill and line primitives via `100290F0` and `100294E0`. They own 122,880 and 163,840 bytes. AFP `10004070` -> `10003040` creates an eight-slot table, two 264-byte records and two 188-byte helper spans. The handles consume the generation following the resident streams. `10004100` sets the user-layer state. Priorities are 99 and 100; both publish empty spans each draw. The native side retains storage indices rather than 32-bit data pointers. Hidden layers do not contribute visible geometry. Rendering a nonempty progress bar and the remainder of the AFP helper state are pending.

`10076810` / `10076870` -> `10076060` -> `10075ED0` -> `10027BF0` -> `10026E30` select style 2 and resolve the boot text against the [private font atlas](ORIGINAL_FONTS.md). `10026B80` links each 168-byte quad at level zero. `10026390` supplies six XYZRHW vertices with half-texel UVs. Missing glyphs do not advance; blank glyphs advance without drawing. The cold labels share one draw state. This is not a general rich-text parser.

The native encoder samples the atlas with a point sampler into the 768 x 1360 target, then samples the target through the original screen quad into a fresh Metal drawable. The initial black presentation is separate. The simulator test reads back the first pass, not a screenshot of the physical display. CoreText and Windows GDI need not produce identical masks. A requested display rate is not a measured frame rate.

## Reproduction and limits

- `verify_original_processes.py`: continue the admitted process in test-only CPU memory, compare six snapshots of six mutable owner records and the seven-check array, plus five ordered label batches (47 comparisons). Validate all 150 print calls, ten primitive submissions, the task request and both deadline commands. Original task, directory, font and graphics boundaries are isolated.
- `verify_original_fonts.py`: feed common private GDI metrics to the original lookup and geometry instructions. The 960 vertices (26,880 bytes) agree, including spacing, UVs, colors and triangle order. This checks layout, not iPad raster parity.
- `verify_original_game_network.py`: compare six more passes, including the AVS checksum and the invalid-descriptor return. No host send operation is supplied.
- `verify_original_launcher.py`: on a read-only root, the recording display checks five identical batches. The generated test separately covers missing-directory refusal, close, presentation failure and interruption at each new boundary. `RBLauncherTests` uses generated private fonts and checks pixels on two simulator launches at 100% and 50%.

The [next call](ORIGINAL_DEVICE_BOOT.md) requests `1005C5E0` with stack 4,096 and priority 3. The factory probe and unavailable-device path now run. This does not establish TEST, title or successful cabinet initialization.
