# Stage judgment and rival sounds

The native stage selects sounds from the current stage record. It sends
local judgments and opponent chart events to the original four lanes and
starts eligible SD9 voices through the existing in-memory sound service.
The isolated session adapter uses the default bank.

## Evidence

The supplied modules/reflecbeat.dll has SHA-256
ed0ce52a403b57be4c33ee1d87f8dca6c4c4dc71d8d2ad0107216bc8866c0fa8.
Official IDA MCP decompilation and bounded execution establish the
following order.

| Address | Behavior |
| --- | --- |
| 1014A860 | Convert Switch extra start and duration to ticks separately at +16 and +20. |
| 1014B270, 10149570 | Build the opposite-side sound table and exclude conflicting releases. |
| 100302D0, 10149370 | Sort the counted prefix by tick with the original CRT tie order. |
| 10149790 | Reset the sheet sound cursor. A new native session owns its own cursor. |
| 10163DE0, 10163960 | Resolve the profile, miss option and volume from the active stage. |
| 1015FC60, 10163B70 | Clear pending IDs and advance four elapsed counters once per 60 Hz tick. |
| 1015F8C0, 1015E620, 10158910 | Apply the note event, then dispatch eligible local grades with the updated Switch direction. |
| 10163A10, 1015F9E5 | Select local cues and the conditional damage request. |
| 1015E7C0, 10149230 | Read the current rival kind via stage virtual +96 after local callbacks. |
| 10163CE0 | Drain ordinary, bigbang, long-on and long-end lanes, then update the continuous loop. |
| 1006BC80 | Dispatch the SD9 variation. The playback argument 50 is ignored for this branch. |

## Rival chart stream

CMusicSheet2 +152 points to pairs of signed tick and kind. The original
allocation reserves the opponent's total event count plus extra count.
Only the first +156 entries participate in sorting and playback.
Unused counted entries are (INT_MAX, 0). The native table retains this
prefix and the process record reserves the additional storage.

For each opponent object with flag 4 clear, append its head at start tick
plus travel ticks. Hold ends use the converted duration. Switch boundaries
come from the separate extra array. A local head, hold end or Switch
boundary within one tick suppresses an opponent hold end or Switch
boundary. Both scans preserve the original early exits in source order.

The cursor at +160 moves to the first future row or past the last row
matching the current tick. Multiple matches select the last sorted kind.
The cursor still advances at level zero. Kind 6 produces no request,
kind 3 selects manager +52, and other kinds select manager +28.
CPU judgments never directly submit a rival sound.

## Bank and arbitration

The active row at stage owner +4 has stride 1780. Row +0x3E8 chooses
one of fourteen profiles. Out-of-range selection falls back to zero.
Functions 100B08B0, 100B0820, 100B0790 and 100B0700 provide the four
grade and rival banks. Row +0x3F8 controls the level. The manager keeps
the original pending and elapsed fields and resets a counter only after
dispatching its lane.

The byte test at 10163993 reads the low byte set at 10163E52. The upper
bytes of EAX do not affect it. A zero row +0x434 leaves manager +24 at
9472, the empty ID. Otherwise it selects 15072. In gauge modes 1 through
4 a scored local GOOD or MISS also submits damage through 1015F9E5.

Reasons 0, 1, 2, 3, 5, 6, 11 and 12 reach the local selector.
Grades 0 and 3 choose just, 1 chooses great and 2 chooses good.
Reason 6 promotes a non-miss to grade 0. Non-miss kind 3 selects
bigbang. Otherwise Switch direction 0 or 1 selects long-on or long-end.

Each lane normally requires more than two elapsed ticks. The first
ordinary request wins except for damage, which overrides a pending
ordinary sound and bypasses cooldown. The last eligible bigbang request
wins its separate lane. Both sides share these counters. Presentation
catch-up still processes every logical tick.

| Default ID | File under data/sound/sys_sd_rb6 |
| --- | --- |
| 10192 | sys_shot_default1_just.sd9 |
| 11312 | sys_shot_default1_great.sd9 |
| 12432 | sys_shot_default1_good.sd9 |
| 13552 | sys_shot_default1_rival.sd9 |
| 14752 | sys_shot_default1_long_end.sd9 |
| 14832 | sys_shot_default1_long_on.sd9 |
| 14912 | sys_shot_default1_bigbang.sd9 |
| 14992 | sys_shot_default1_bigbang_rival.sd9 |
| 15072 | sys_shot_damage.sd9 |

## Verification

With RBIOS_GAME_ROOT pointing to the supplied data root and the portable
tests built, run `python -B tools/verify_original_rival_sound.py --catalog`.
Without the switch it uses a smaller set including dense ties and Switch
releases. The original loader, table builder and sorting code run through
1014B626. Only the unrelated destination pass is omitted. The bank trace
intercepts variation writes and playback at the audio boundary.

- All 4,618 tables from 2,309 charts on both sides matched, including
  unused rows. 401,963 cursor reads matched on and around the timed rows.
  Counts were 128,257 ordinary, 7,568 hold, 1,409 bigbang and 205 Switch.
- 180 original profile, gauge and level combinations and 11,520 four-lane
  frames matched, including silent settings and overlapping requests.
- verify_stage_sound.py checked 16,800 local selections and all nine
  default SD9 headers. The host decoded 2,057,500 PCM bytes in memory.
- The mounted guest route requested 35, 30 and 30 opponent sounds,
  alongside 117, 130 and 130 local sounds. The WHITE HARD stage had
  27 opponent and 468 local requests after the hold particle update. A no-contact stage still played
  30 opponent sounds. The fixture checks the mixer return code.

See [continuous sound](STAGE_CONTINUOUS_SOUND.md) for Hold and Switch.
These checks do not measure device loudness, touch latency, physical
speaker output, or whole-game audio alignment. The trace did not
establish a separate Just Reflec launch sound.
