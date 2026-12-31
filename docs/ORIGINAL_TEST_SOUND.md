# SOUND OPTIONS

The main TEST controller can push scene 63 in both regional tables. The
selected page uses the existing process mailbox, device sample, resident
button sprites, font atlas, mixer and mounted cabinet writer. The production
error handler still requires a separate original admission into TEST.

## Ownership and data

| Original address | Native handling |
| --- | --- |
| 1036C72C, 10002E60, 100D2510 | Verify level 4 and the factory before allocating the 164-byte scene. The tag is 1029152C. |
| 101869A0, 10372538 | Resolve the nine 24-byte row descriptions. The first pointer is in the data image. The remaining pointers are operands in the CRT initializer. Row 5 is a blank separator with flag 4. |
| 100D2570, 100DD7C0 | Copy cabinet bytes 200 through 211 to scene offsets 128 and 140. Link a separate 72-byte callback at 152. The five common TEST buttons have native typed owners. |
| 100D1CE0, 100DCF60, 1000DEC0 | Merge cabinet and calibrated surface input. Apply queued handler and step changes, dispatch once, then increment both clocks. |
| 100D1880, 100D1910, 100D17F0 | Selection at 156, help and button enables change immediately. The handler changes on the next update. |
| 100D23C0, 100DD700, 100DD550 | Draw the selected row in red. Use green for factory levels and red for other values. The label column begins at x 70 and the value column at x 460. The unsaved prompt starts with NO selected. |
| 100D1D10, 10093FB0 | Restore the committed mixer levels and retire the callback after the final draw. |

## Audio

Attract uses 0 through 10. Main and woofer use 0 through 30. The two
SERVICE directions persist in the application bindings across re-entry.
A fresh SERVICE press reverses the current direction. Later repeats move
the level. Factory settings change the editable triple to 10, 20, 20.

100D2290, 100D1EA0 and 100D1D70 request slot 189 variation 5. The preview
continues between main and woofer. A marked SD9 loop plays its intro once
and repeats the decoded range with an exclusive end. 10052BA0 re-applies
stream zero and primary effect zero with 127. Other effects retain their
individual controls. The game master and playback cursors survive live edits.

100D2130 and 100D1FD0 use the command tables at 102914FC and 1029151C.
The command ID arrives in EAX. The stacked value 50 is the pan argument.
Step zero stops the previous scene voices. The two following steps have
timer thresholds 45 and 120 for the scale and phase checks respectively.
The deferred transition makes the observed intervals 46 and 121 updates.
The iPad output remains stereo. A separate physical cabinet woofer and the
Windows hardware mixer are unavailable.

## Save and return

- 100D2990 writes at step 1 of SAVE AND EXIT. 100D26A0 uses 100921B0 to
  compare the original and working triples. An unchanged EXIT skips the
  prompt and the write. Confirming YES queues the write at step 3.
- 10064760 selects the binary AVS property format with selector 8 and
  value 2056. The 12-byte type 10 field is `/cabinet/sound` in
  `dev/nvram/rb_sound.xml`. The launcher uses the existing mounted path
  and first-replacement backup policy. The adapter publishes new levels
  only after successful replacement. An unavailable writer or failed
  replacement shows an English error during the original delay and retains
  the previous levels. This deliberately makes a failed write visible.
- 100DCAE0 skips the optional reporting branch for offline publication 5.
  The two later states have separate request and pending callbacks for
  100DD910 and 100DD8A0. Online submission is unbound. A local save does
  not authenticate a cabinet or assert a successful upload.
- Saving or discarding uses a threshold of 120 and 121 actual timed draws.
  The dispatcher retires scene 63 after its final draw and resumes scene
  38 with the same selection.

## Verification

`tools/verify_original_test_sound.py` runs isolated hash-checked callbacks
with memory sinks. Eighteen sequences compare 2,130 updates with 19 fields
each, including cabinet contents, write requests, service checks and pop
timing. The same sequences compare 36,626 labels and 5,840 sprite requests
in emission order. Audio calls are observed at the original boundary.
The generated sound fixture separately verifies routing, synthetic PCM
loop points, clamping and playback continuity.

The disposable mount tests cover SAVE AND EXIT and confirmed EXIT, fresh
mount reload, byte-preserving backups, a blocked backup and read-only
failure. The Metal fixture checks 14 submitted frames across the two
save paths. The mounted `--multi-skip` route drives the original content
through 762 SOUND OPTIONS frames, both timed checks, live edits, discard,
main TEST and GAME MODE. It uses no writer for original sound settings.

None of these checks establish physical device output, acoustic parity,
production admission through the security check or an online report.
