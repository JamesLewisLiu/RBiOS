# Main TEST scene and EA3 wait

`CMainTestMenuScene` is **process 38**, not `CTestModeFlow` (3) or `CAppMainFlow` (2). CApp now binds the verified main TEST factory and its service owners for the lifetime of the game loop. Binding is not admission: it neither creates the buttons nor touches NVRAM. Only an admitted page may initialize. The current [USB error](ORIGINAL_DEVICE_BOOT.md) does not authorize TEST. No button, launch argument or alternate Release menu was added to jump past it.

## Controller and data

| Source | Native behavior |
| --- | --- |
| `10002280` -> `100D5A70`, `100DD750`, `1000E8F0` | Verify process 38, layer 4 and its factory identity. The source allocates 304 bytes plus a 20-byte sequence. Native storage uses typed state, references and owned row copies instead of calling 32-bit vtables. |
| `100DD7C0`, `100D5AF0` | The five button bindings at +108 use [the verified PE control table](ORIGINAL_CABINET_INPUT.md). The callback starts at +128; the first handler is `100D5710`. The active count at +200 is 18 for region zero and 16 otherwise. Selection at +204 starts at zero. Real labels and flags are read from `103671E8` and `103672D8`, bounded by the -8 sentinels. |
| `100678C0`, `100D5BFA` | Read AVS clock 1 in seconds. If the previous counter is nonzero, add the wrapping delta to bookkeeping command 11 (mask 4) and invoke 12 (variable 2). Store the new timestamp in the game-data lifetime and invoke command 5 (roll). |
| `100D5C13` -> `10064760` | Request `rb_book.xml` with **only** the four bytes at cabinet +244. A packed binary `cabinet/book` node uses encoding 0. This is a game setting, not the operational `bookkeep0/1/2` banks. The following play-log virtual +48 write is explicitly declined. No player record or history is created. |
| `100D5C2D` -> `100083B0`, `100D5780`, `10136E40` | Clear the event-mode request at cabinet +4. Issue `/eacoin/reset`, refresh conditional exit flags using the four live blockers and cabinet +60, and bind progress at +212. This is independent of the subsequent abort request. |
| `100D5830` -> `100DCF60`, `1000DEC0` | Merge pressed, held and repeated masks before the return-from-child branch. Resume clears only pressed, reapplies the main-page enable mask and gate flags, and re-enables progress. Advance the progress tick. Consume a queued handler only on the following update, transferring the previous handler and resetting both counters. |
| `100D5710` -> `100A1610`, `100D5600` | Begin the eacoin abort on handler tick zero only. Poll on every wait tick. Only normalized status 1 keeps waiting; all others queue main at +160, substate zero and +176 set. A menu confirmation returns a child or exit request. Relinquish progress before a child request. Event mode sets cabinet +4 before the exit request. These are not confirmations of scene transitions. |
| `100D5770` -> `100DCC10` | The normal exit flag differs from interruption. Retire the five active button bindings and progress ownership. The input surface has no authority to choose the next scene. |

## EA3 operations

The existing [eacoin owner](EA3_EACOIN.md) implements `OriginalTestReadinessSource` using its AVS service mutex, worker readiness and allocated 556-byte slots. EA3 `10007340` calls `10007390` at level zero. Service option 0, eacoin enable and worker readiness are required. The assertion/failure guard prohibits admission. Rejection returns -15 without setting a new abort flag. The game ignores that result and still calls `10007280`. An idle poll returns zero even when no request was admitted. **This is not a successful service lookup.**

While an abort is pending, a nonempty command owner defers the operation and returns 1. Completion clears the abort flag, performs `10009310` on all slots including slot zero, and writes -22 at +48/+52/+56/+60. The slot index, +28 and unrelated string tails survive. The independent reset command clears only +28. The supplied offline path posts no command. Busy cases in the instruction comparison are memory markers only; no balance, payment or network operation is performed.

## Drawing

The verified module supplies title pointers `10254D30` and `10254D3C`, four help pointers at `10367174`, the menu labels, and marker strings. `100DD700` submits the title at (384,16), four help lines starting at (384,1218), and enabled buttons from the original sprite table. `100D5920` places rows at (70,70) with pitch 18, preserving skipped rows. Disabled gray precedes selected red; normal text is white. `100DCFE0` -> `100DCD00` flashes two warnings for blocked scene 55 using the page's 60-tick phase. The native font path centers a batch after rounding and consumes a doubled less-than sign as a literal character.

The main page uses three level-17 sprites in the original resident sheet. BM2D now handles multiple temporary sprites in the first eight-place layer group. Releasing both progress primitives on child dispatch leaves the sprite slots alive. Resume obtains fresh generation-tagged progress handles. Active update transfer graphics, arbitrary additional layer groups, pages beyond [display](ORIGINAL_TEST_DISPLAY.md) and [I/O checks](ORIGINAL_TEST_IO.md) and general rich text are not supplied by this slice.

## Evidence and limits

- `rboriginaltestmain` uses generated files and the actual AVS task, time, bookkeeping, eacoin, game-data, backup and BM2D owners. Two page lifetimes replace the generated setting twice, retain the first backup, release and re-acquire progress, and never write a play log. Binding alone must leave the file unchanged.
- `verify_original_test_main.py --game-root <root> --dependencies <dependencies> --executable <rboriginaltestmain> --report <fresh-json>` exercises the unmodified game instructions in isolated test memory. The 24 lifetimes span all four regions and include 2,304 drawing and update batches, 72 returns, 835 captured child requests and 61 exit requests, including 35 with event mode set. Clock, allocation, file, service, progress, submission and transition boundaries are controlled. Button vtables, callback timing, flags, coordinates, alignment, colors, text and request ordering are compared, not original GPU pixels.
- The separate read-only mounted test uses the six real resident packages and four private font files. It submits eight native batches with 24 sprite quads and 13,248 glyph vertices. The original `rb_book.xml` matches the serialized setting byte for byte. The test has no backup root and verifies 24 configuration files are unchanged. Its EA3 inputs are isolated, not a live session.
- `verify_ea3_eacoin.py` additionally checks 256 abort/reset sequences and 2,688 complete synthetic slot images against the EA3 image. No operational accounting or payment data is read by these cases.
- `RBLauncherTests.testMainTestOwnerOnMetal` is an isolated adapter test with generated inputs. It is not normal TEST entry. The separate boot test verifies the real USB error still runs and does not create `rb_book.xml` merely by binding process 38.

The [parent flow and process mail](ORIGINAL_TEST_FLOW.md) now dispatch 38 and its return in an isolated full lifecycle. The current error row does not provide a legal route to that flow. TEST navigation, settings persistence on the original iPad and a complete game session remain unverified.
