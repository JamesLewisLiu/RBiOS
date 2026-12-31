# TEST GAME OPTIONS

The dispatcher now admits scene 64 from both main TEST tables, after checking
the registered level and factory. Selection, display and return use the live
cabinet sample and the same BM2D path as the other pages.

| Original location | Recovery |
| --- | --- |
| 1036C738, 10002ED0, 10290E84 | Process 64, layer 4, 232-byte scene. The 72-byte callback links to the scene at offset 224. |
| 10185C60, 10372318 | Twelve 24-byte rows. The CRT installs the text and callback addresses. Only the first label pointer is initialized on disk. |
| 100D7CF0, 10093E10 | Copy cabinet +4 through +51 to opening +128 and working +176. Start at row zero at +228. Apply region-specific masks and enable the closing-time row only when shop close is on. |
| 100D7870, 1000DEC0 | Merge controls before committing a queued callback or step. Navigation through 100D70A0 and 100D7130 skips hidden and separator rows. |
| 100D77D0, 100D7730, 100D7530 | Normal and local selectors wrap in three positions. Continuation wraps in seven. The two premium rows remain hidden in this build. |
| 100D7400, 100D7270, 10092950 | Reject enabling shop close before the cabinet clock is set. Adjust by five minutes with midnight wrap. Retain the original CP932 suffix. |
| 100D7320, 10065140 | Region-dependent language visibility and selectable values. |
| 100D78C0 | Draw original text, preserve blank rows and value alignment. The active selection is red and factory values are green. |
| 100D71F0, 100D8170, 100D7DF0 | Factory defaults affect working fields. Save directly or ask about unsaved changes with NO preselected. An unchanged EXIT bypasses persistence. |
| 100D73C0, 100911D0 | Restore the live continuation count from cabinet +48 into +16 and reset the continuation owner. |

## Storage and service boundaries

The two confirmed write sites publish a 48-byte runtime image. The
type-10 property in `dev/nvram/rb_game.xml` contains only the 32 bytes
starting at cabinet +20. The first replacement creates a byte-exact backup
outside the game root. Failed writes roll back the in-memory publication,
display an error and skip refresh callbacks. The host clock is never set.

100D7010 compares shop-close enablement and minute. An actual change
reconfigures the existing closing watch. The direct language-change branch
rebinds the upcoming title and card package loads to the committed language.
Full invalidation of all localized resident objects from 100D71C0 remains
unverified. The page uses the offline reporting branch. Anonymous services.get
discovery provides no authenticated settings-upload method.

## Verification

The original instruction fixture checks all four regions. It compares
2,692 updates with 24 fields each and the ordered 64,332 labels and 9,043
sprites for 59 cases. It covers the save, prompt, discard, clock warning,
navigation and region-dependent visibility paths. The isolated launcher
tests check record length, opaque bytes, first-backup retention, mounted
reload and rejection of redirected or unwritable destinations.

The mounted application test enters this page through scene 38, changes
a selector, attempts a closing-time change with an unset clock, sees 121
warning draws, discards and verifies the original record, continuation
reset and return to TEST. It then visits scenes 48, 52 and 65 and reaches
GAME MODE. No original files are written by this fixture.
