# SCREEN CHECK and COLOR CHECK

`OriginalProcesses` now handles the nested transitions `3 -> 38 -> 44 -> 38 -> 45 -> 38 -> 3`. The active [TEST menu](ORIGINAL_TEST_MAIN.md) requests its original child ID; the page does not call the child directly. The existing Release root remains process 0. The live USB error has no route to TEST. Only isolated tests instantiate process 3 as a root.

## Registration and input

| Source | Native behavior |
| --- | --- |
| `10002620` -> `10002550`, `1028D2AC` | Process 44, layer 4, 160-byte record. The constructor binds the common sequence and a rectangle layer at +128. |
| `100027A0` -> `100026B0`, `1028D32C` | Process 45, layer 4, 192-byte record. In addition to rectangles, the page owns the line layer at +160. |
| `1016CFE0`, `1016F850` -> `100DD7C0`, `100DCBA0` | Use the verified module titles at `10254564` and `10255768`, and the two null-terminated help lists at `10367114` and `103674EC`. Both five-byte control masks (`12477DC4`, `12477D48`) are zero. The native owner uses that inactive state instead of allocating hidden interactive buttons. |
| `1016CED0`, `1016F570` -> `100DCF60`, `100616B0` | Advance the +52 counter. Check the merged SERVICE edge (0x20) first. Otherwise scan the fifteen contact slots in order. Require the active byte, a fresh press at +32 and a clear claimed byte at +56. Copy the first matching ID at +4 into the session field corresponding to `12479018`. ID zero is valid. ENTER alone is not an exit. |
| `1016CEC0`, `1016F560` -> `100DCC10` | Request a pop with argument zero. The final child draw runs before retirement. Release child layers at end of pass. On the next update `100D5830` resumes the existing main page, clears the pressed mask, restores progress and retains selection. No second page initialization, book write or eacoin abort is needed. |

The UIKit surface forwards fresh touches inside the scaled game rectangle to its display lease. The right-edge cabinet gesture delays touch delivery until gesture recognition resolves. The overlay itself is not a child of the game surface. Sampling consumes the bounded press list once; release and retirement clear it. These subpages need only press edges. This is not continuous position tracking or general AFP hit testing.

## Drawing and allocation

`100DD700` submits centered labels at (384,16), (384,1218) and (384,1236). `1016CF10` uses the resident image key at `10254574` (`t_scheck`) with level 18. It covers two areas with opaque black rectangles at level 17: (284,12,200,22) and (234,1214,300,40). The native surface submits the background first, then the masks, then text. No application asset is substituted for a missing image.

`1016F5B0` reads seven eight-byte color rows at `10255700`. The module supplies both the labels and the individual channel enables. For columns 0 through 31, each enabled channel is `floor(255 * column / 32)` (`10024740`), so the last enabled value is 247. The 224 cells start at (177,85), with width 12 and height 22. The white reference strip at (177,239) is 384 by 4. The three triangle outlines start at x = 178, 190 and 202. The final centered label at (195,299) is read from `10255774`. The white global at `12483CF0` is initialized by `10185BA0`.

`100290F0` and `100294E0` reserve 1,024 entries per requested layer. The temporary progress layers are already relinquished. SCREEN uses 122,880 bytes, COLOR uses 163,840 bytes. `10029460` -> `100293A0` -> `100291A0` writes six 20-byte XYZRHW/color records per rectangle, in the original diagonal order. `10029580` -> `10029640` writes two per line. `10029430` publishes primitive counts and storage. The BM2D frame snapshots the submitted spans so the final draw remains valid after dispatcher cleanup. The untextured Metal path does not apply the sprite half-pixel correction to integer primitive coordinates.

## Verification limits

- `tools/verify_original_test_flow.py` exercises 60 nested lifetimes (four regions by fifteen contact slots), including 240 subpage draws. It compares original assembly output for labels, centering, colors, sprite name and position, raw rectangle and line vertices, frame counters, capacities, primitive counts, mail and slot state, exit priority, contact ID and return to selection. CRT allocation, filesystem, EA3, network and GPU submission are isolated. The original vertex emitters run against bounded test storage.
- The separate native read-only run uses the original module and resident resources. The display-only fixture produced 40 frames, six clear-only frames, 82 sprite quads and 46,320 glyph vertices. The expanded [I/O fixture](ORIGINAL_TEST_IO.md) now exercises the same display pages during its 74 frames. The 24 monitored configuration files were unchanged. Only the generated fixture exercises setting replacement and first-backup retention.
- `RBLauncherTests.testTestFlowOnMetal` uses generated inputs and reads back the actual offscreen target, checking the background, labels, all 224 color cells, white strip, markers, blank passes and resumed selection. It does not use the original USB device or prove iPad touch latency, hardware calibration, a full reference screenshot match or entry from `CAppMainFlow`.
