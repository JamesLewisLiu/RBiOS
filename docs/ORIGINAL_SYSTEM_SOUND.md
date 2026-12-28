# System sound startup and playback

`1016A3FA` calls `1006BFE0` after [both resident groups](ORIGINAL_RESIDENT.md). Its caller emits `[08]Boot/SystemSound` without testing AL. The next call is the [word filter](ORIGINAL_WORD_FILTER.md) at `10169980`. This is still startup, not a title, attract loop or audio performance result.

## Native owner and lifetime

| Game address | Preserved behavior |
| --- | --- |
| `1006BFE0` -> `10052750` | The 0xA50730-byte CSnd9Library owner has 32,678 six-byte controls at +133132, each initialized to volume 127, pan 64 and inactive. Set the master to 50 and all six music volumes to 127. |
| `100524E0`, `1004FBE0`, `1004FAE0` | The CMusic2DXManager opens 44,100 Hz stereo audio. Use the native Apple engine instead of a Windows window handle, cooperative level or DirectSound primary buffer. Device startup failure is explicit. |
| `10050E70`, `10050460` | Create six 104-byte music owners and two banks of 234 112-byte effects. The original table at `101A3020` requests a separate 8 MiB buffer for slot 189. The library retains the original 10 MiB scratch area. Record pointers use normalized owner indices on ARM64. |
| `10051450`, `10051870`, `100523C0` | The physical WinMM mixer is unavailable; the port does not change device volume. The separate music master and per-channel controls remain in memory. |
| `1006C091` -> `1006BEB0` | Submit the music loader to the registered AVS task pool (stack request 4,096, priority 2). Admission failure returns false before file loading. Stop wakes and joins this task before releasing its descriptors, engine, samples and game owner. |
| `1006AF80`, `10051D80`, `10053100` | Copy the 234 selection words, install the original AVS directory and read `sys_sound.ssh`. The assembly at `100531CA` requests 130,784 bytes at +8. The original file is 128,072 bytes. The remaining zeroed tail is retained. Do not require the request length for success. |
| `10053560`, `100520C0`, `100534C0` | Load slot zero into the first bank. Reset the second bank and its active flags, then bind slots 1 through 233. An inner failure stops that scan. The outer sound routine still resets the 234 12-byte rows at `12477EB0` and returns true. The report records all three inner results separately. |

The SD9 name table is read from the verified PE at `101907FC` with a stride of 81 DWORDs. Only columns 0 through 79 are variation names. Each selection tests the offset at library +80 plus four times its flat index. A missing variant falls back to the row's base entry. No names or audio are copied into the project.

## Original data and commands

`10052D60` and `10064980` attempt an AVS open three times. Validate the 32-byte SD9 header, slot at +30 and combined input size up to 4 MiB. `100504D0` accepts PCM or uses the ACM path. `1004F8A0` reads the format and data chunks; `1004F9F0` sizes the output from compressed data blocks. The native bank reuses `Wave` but decodes complete MS ADPCM blocks, including the last block's padding. The Debug streaming reader still uses the RIFF `fact` endpoint. The system effect buffer is capped at 8 MiB decoded. PCM is stored once per clip; front and rear duplicate buffers have separate gains and synchronized source positions.

`10051BE0` and `1004FE80` combine the user control with the header level in hundredths of a decibel. A nonnegative group other than 255, or a buffer above 4 MiB, gets one voice pair. Other clips get four below 150 ms and five otherwise. `1006BC80` maps effect IDs starting at 8192 to row and variation. `100539B0`, `100533E0` and `1004FFF0` handle changed variations and exclusive groups. `1004FD00` and `100500C0` rewind and trigger the next pair, wrapping at the copy count. A successful trigger refreshes the selection mirror.

`1006BA30` requests music synchronously or through the AVS worker. On a pending change, `10052010` checks streams 1 through 5 at the original 16 ms interval; slot zero does not prevent a preview change. `1006B900` bounds the input at 26 MiB. `10053260` and `10050EE0` reset music, traverse the 2DX entries, copy each into scratch and prepare up to 40 MiB of decoded stereo per entry. `10051F10` and `10051DD0` supply music gain and pan. The task waits without polling when no change is requested. Invalid sizes and unsupported formats fail rather than supplying silent stand-ins.

The Apple adapter pulls floating-point stereo from [AVAudioSourceNode](https://developer.apple.com/documentation/avfaudio/avaudiosourcenoderenderblock) on an AVAudioEngine. The render callback performs no file access, allocation or locking. A generation-tagged cursor prevents a pull from committing an obsolete position after a retrigger. Old PCM is released by the publisher after the in-flight pull. The Apple output uses the front pair; the independent rear pair can be inspected by the host but is not represented as physical cabinet hardware. Audio interruptions and application inactivity pause the engine. The sample position is not yet a calibrated touch or display clock.

## Evidence and limits

- `rboriginalsystemsound` uses generated files to cover both codecs, exclusive and overlapping events, variant changes, front and rear samples, synchronous and deferred music, task exhaustion, missing files, truncated headers, stop during publication and all cold-start interruption boundaries. `RBSystemSoundTests` renders an actual queued effect through the Apple offline engine and checks left, right, mute, sample time and release. `RBLauncherTests` uses the same adapter with generated files on both launches.
- `python -B tools/verify_original_system_sound.py --game-root <root> --dependencies <local-dependencies> --executable <rboriginalsystemsound> --report <fresh-json>` runs the selected game instructions in test-only memory. The constructor and final normalized owner digests, 2,808 control bytes, 468 routing masks, 1,352 volume calls, 60 pan/gain pairs and 234 play dispatches are checked. AVS I/O, allocator, task, WinMM, DirectSound and ACM boundaries are isolated. FFmpeg independently checks the native PCM digests for 234 default SD9 clips and ten alternate files. This is not a comparison against physical Windows audio output.
- `tools/verify_original_music.py` accepts the same arguments and checks every supplied 2DX file through AVS, native decoding, centered preview playback and the render callback. Reverse the known gain for sample comparison; compare both channels by digest with independent FFmpeg output. The last frame must be active and the next pull silent. No decoded data is saved. The dependencies directory supplies `pefile`, `unicorn` and `imageio_ffmpeg` to the host tests only.

## Live frame mixer

The original application calls 1006B4A0 and 1006B220 after presentation.
The gameplay and startup paths share a single mixer update. A retained
music path is valid during selection, loading, play and exit. Worker
activity is checked independently of the last requested path.

| Original routine | Native behavior |
| --- | --- |
| 1006B4A0 and 1006B020 | Snapshot both control levels before modifying either. The two music IDs alias slot 189 on this revision. When a live stream overlaps the effect below 9700 ms, reduce levels by eight. Restore them after the overlap and reset idle controls. |
| 1006AE70 | Schedule the 498 ms versus fade once. Preserve the running level across faster requests and ignore slower requests. |
| 1006B220 and 10051CF0 | Advance the 12-byte records at 12477EB0 using the stored float delta. Use the curve at 102AEE08 from the supplied image. Publish each dirty slot to all 80 variations. At zero stop the effect and restore the control gain. |

Run `tools/verify_original_sound_frame.py <root> <sound-test-executable>`
with the same isolated PE dependencies. This compares 93 frame records
including float bit patterns, level, dirty state and variation volume.
The test uses synthetic voices and supplies active and stream-position
queries at the provider boundary. The mounted test also ticks the mixer
during tutorial, mode, selection, battle, result and guest exit playback.

The guest fixture covers effect fades and stream overlap. Queued stream
fade flags at 1006B3A0, other mixer mode changes, speaker mapping, route
changes and measured iPad latency remain open. No synthetic audio is
played at startup.

## Attract mix

100EBA60 and 100EB9E0 clamp cabinet +200 to 0 through 10, apply
10052910 and enable the trim at library +329516. 100EBA40 disables
the trim and retains +329517. The original gain curves at 101A3120,
101A3178 and 101A3270 are read directly from the checked image.

The primary effect uses the front and rear factors without attract trim.
The other 233 effects and all six stream records receive the trimmed
factors. Slot zero of the stream bank changes immediately. 10050C10
applies each factor to the attenuation offset from -10000. The synthetic
sound test covers silence, lower and upper limits, primary exemption,
separate front and rear output, and gain restoration. The mounted guest
fixture also checks the enable byte on entry, exit and re-entry.

## Application sound configuration

100EDBE0 configures the master at 50 and reads the front and rear cabinet
settings at +204 and +208. 10052BA0 clamps each to 0 through 30. All six
stream records receive the two factors. The original immediate 100521B0
call selects stream zero. Later slots receive the stored factor on
their next master update or bank load. Effect zero and the remaining
233 effects receive their own pair. The host sound test checks cold
configuration, asymmetric channel settings and repeated reconfiguration
with a loaded two-stream bank. The Windows physical mixer call remains
unavailable on iPadOS. The application never changes system volume.
