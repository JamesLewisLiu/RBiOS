# Native stage timing

The production scene samples the first AVS stream after each completed
display submission. The next update consumes the measured drift.
The iPad adapter supplies a rendered-sample cursor through the original
sound owner. It does not query a debug session or use wall time to
invent packet or device responses.

## Source mapping

| Address | Restored behavior |
| --- | --- |
| 10051960 | Return zero if stopped. For active playback, divide the frame cursor by 44,100, store seconds as binary32, multiply by 1,000, store again, truncate and keep a minimum of one millisecond. |
| 10169891, 10169898 | Present, then sample the clock before the sound update. The native hook first checks whether frame routing has released the stage. |
| 10148C10 | At positive ticks, drift equals the stream position plus the truncated offset duration minus the truncated chart duration. Convert the two tick values separately. A positive synthetic counter supplies 16 times the counter plus 10 and decrements once. Nonpositive ticks produce zero drift. |
| 10160510 | Commit the phase request, evaluate the slow predicate before the fast one, invoke an extra play callback when requested, then invoke the usual callback. Poll the result condition once after both passes. |
| 1015EFD0 | A nonzero stream cursor and drift below -50 ms request a hold. Below -10 ms the negative counter accumulates. The next check after 21 accumulated samples requests a hold. |
| 1015F040 | Above 50 ms request an extra callback. Above 10 ms the positive counter accumulates with the same delayed threshold. A pending delay can also request an extra callback before the timing offset. Offline initialization leaves delay zero. |
| 1015FC60, 10148FB0 | Retain the chart tick while consuming a hold. The motion, sound and note cleanup passes still run. Both predicates can fire together. |

The stage stores the last drift, delay, positive counter, negative
counter and hold at game +128, +156, +168, +172 and +216.
Game +132 counts extra callbacks. The coordinator samples cabinet input
once per outer frame. A second pass keeps the first pass's selected
and captured contact flags, and the renderer submits one final frame.
Source object and rival sound cursors remain consumed across a repeated
chart tick.

SessionSnapshot.tick is the continuous actor callback sequence.
SessionSnapshot.chartTick selects chart data, scheduled launches, tempo
and age-three gesture checks. AFP playback and the judgment sound
cooldowns use the continuous sequence. The application owns the display
and sound lifetimes. No new network dependency is involved.

## Checks

Set RBIOS_GAME_ROOT to the supplied data tree. Use
`tools/verify_original_stage_clock.py` after compiling rboriginalprocesses
and `tools/verify_original_stream_cursor.py` after compiling
rboriginalsystemsound. The isolated original samples cover 3,927 dispatch
decisions, 2,846 drift computations and 514 stream positions. Frame
354,123 yields 8,029 ms after both float stores. The tests also check
the mixer boundary at 9,700 ms. A synchronous music change during a
worker wait now invalidates the pending load before dispatch.

The mounted --multi-clock route changes only the number of audio samples
pulled from the mixer. It produces +67 and -67 ms excursions with three
extra callbacks and three held ticks. Stage one has 6,006 presentations,
6,009 actor callbacks, 272 objects and 428 judgments. A pressed contact
spans an extra callback. The slot stays selected and only one hit is
reported for that input. All three stage results equal the ordinary
coin route. A repeated source tick also has a dedicated host test.

These tests do not measure end-to-end hardware latency. The playback
cursor can precede physical speaker output. Device interruptions, actual
Metal timing and a complete cabinet recording remain separate checks.
