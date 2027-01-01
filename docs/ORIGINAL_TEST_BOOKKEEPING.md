# TEST bookkeeping

Scene 51 is a child of main TEST on layer 4. The application binds the
existing EA3 bookkeeping owner and both AVS clocks. The five pages use
the original text, controls and mounted font and image resources.

| Source | Native behavior |
| --- | --- |
| 10002910, 100DC700, 100DC970 | Construct the 720-byte owner, tag 10290C6C. Bind embedded callback owners at +128 and +200. Query EA3 command 3 and cabinet byte +52. |
| 100DC070, 100DC6E0 | Run common input before update. Draw common text and controls before the independent draw callback. |
| 100DC210 | Left and right page through five views. TEST advances, holding TEST and pressing SERVICE opens the submenu. SERVICE or ENTER exits the counters. |
| 100DB840, 100DB700, 100DB5D0, 100DB4A0 | Read coin data for the last seven days, prior 52 weeks, weekdays and hours. Keep missing buckets distinct from zero. |
| 100DC4B0 | Compose active time, play durations and count summary with the original clock and date fields. |
| 100DBD90, 100DBBC0, 100DC350, 100DBAD0 | Submenu input, clock warning, unsaved choice, two clear confirmations and the 120-tick threshold. |
| 100DB3B0 | Release the controls and return through the existing dispatcher. |

The selected heading can change before the draw callback switches to its new
counter page. A held TEST key is distinct from a new TEST edge. The first
summary draw uses the prior TEST time mark where available. The read-only
adapter projects the elapsed delta locally. The accounting owner, clock and
counter banks are not replaced by local player profiles.

The app does not bind the mutable accounting fixture. Saving an enable
change and clearing totals visibly report read-only status. The synthetic
comparison isolates commands in memory, including six write operations.
No account, income or player history is written by this page.

Run `tools/verify_original_test_bookkeeping.py` with the supplied game root,
the local test dependencies and `rboriginaltestbookkeeping` as the
executable. The comparison covers 839 updates, 183 draws, 4,516 labels,
579 sprites and ten exits. The mounted service-notice route exercises all
five pages through the cabinet input port, performs 39 read queries and
returns to TEST. The fixture uses an isolated activity bank and fixed
timestamps. It does not establish real accounting access or device timing.
