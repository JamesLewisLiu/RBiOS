# Device boot and the original USB I/O error

## iPad input and security check

The production iPad display opts into a session-local input adapter. It is
attached only while the game surface has a window, a nonempty layout,
multitouch capability and foreground activity. A game-thread sample must
reach the adapter before device admission. The display uses a separate
iPad I/O caption. No physical USB port is opened on this route. The USB
probe result remains unavailable, as do physical coin outputs and card
hardware. The input provider does not supply security credentials.

1005C5E0 state 2 publishes the input check and makes eleven counter
increments followed by the exit tick. A lost surface during settling
routes to the input failure. State 4 samples the two logical Security Plug
slots. The iPad launcher binds the offline spice2x MBR model independently
of the input surface. The launcher publishes `security_code` and
`secplug_b_security_code` alongside `soft_id_code` in the session profile.
No physical plug, online authentication or player identity is provided.

The existing input and security results retain their separate failure
paths. A failed security check still goes through states 6 and 26 and
the original 5-1502-0000 dialog. A successful provider now goes to state
5, then the rest of 1005C5E0. The worker publishes its snapshots by
value. Only the frame owner touches the graphics and game service data.

## Remaining boot checks

| Worker states | Recovered behavior and platform boundary |
| --- | --- |
| 5, 7 through 10 | Sample the held TEST bit in 1005C310. An ordinary boot reports the original backup check. Holding TEST enters the release gate. Backup erasure is unavailable and release records the cancellation, with no reset or writes. |
| 12, 13 | Load all fifteen small jacket archives (100B2880) and the portrait atlas (100B27A0), then call the 100B34C0 eligibility and chart statistics scan. The same package instances are retained for later menu and game use. An unavailable package reports its name. |
| 15 through 21 | Check availability of the panel input lease and the live lamp preview. The captions identify the iPad adapters. No physical reader or tower result is asserted. Without an adapter the original failure dialogs remain available. |
| 22 | 1005C390 reads the service byte in region setting 3, otherwise defaults to enabled. 100A2270 copies the AVS interface record, checks zero or link-local IP and calls the 100A1B10 boot poll. A failed call runs 100A1FA0 again. The worker publishes the game code and detail separately from the EA3 worker. |
| 23, 25, 26 | Preserve separate normal exit and worker error. The current boot has no pending locker operation. The active locker wait at 24 is not covered. |
| 100EAC50 | Select the first failed check, including the backup, card, tower and network rows. Use the original error action table to admit TEST. The region restriction on SERVICE remains. |

Only the service initializer publishes the network check result. Missing graphics
fail explicitly. The worker and frame owner rendezvous for the two
owner-only calls and shutdown wakes a waiting worker. No device identity
or player data is generated. The physical board, card and lamp hardware,
destructive backup reset, live registration and server play remain
unverified or unavailable.

## Mounted service check

The read-only launcher now tests both a missing interface and a configured
discovery fixture. With no interface the game shows row 7 for error 2000.
With an eligible IPv4 interface and a local fixture delivering 22 items
over HTTP 200 the unregistered tracker yields row 9 for 2003. In each case
a fresh TEST edge reaches the original main TEST scene 38. The second
case navigates to I/O and lamp check, verifies all 22 preview elements
and returns to the I/O menu with all outputs cleared. GAME MODE then
reaches scene 20 while retaining the [game worker](ORIGINAL_GAME_XRPC.md). All 24 cabinet files
remain unchanged. The startup scan found 2,155 eligible chart slots in
the 945-row catalog and no missing totals. This is a different filter
from the 2,309 charts in gameplay regression.

The isolated service initializer comparison covers 2,880 inputs to
100A2270 and 100A1B10, including pending polls, unavailable addresses,
the link-local range, workspace rejection and error precedence. AVS
interfaces, EA3 replies, timers and workspace results are test inputs.
The comparison omits machine identifiers, host configuration and external
calls. Use a fresh report outside the resource tree.

```text
python -B tools/verify_original_service_init.py --game-root <root> --dependencies <dependencies> --executable <rboriginalgamenetwork> --report <new-json>
```


The mounted launcher comparison uses --native-input and --record-display
separately. The former supplies an attached input surface to the host
recorder without a plug provider, preserving the security error fixture.
The latter retains the unavailable physical USB branch. No
hardware, identity or external account is involved.

## Physical USB provider unavailable

After the [first five draws](ORIGINAL_BOOT_FRAMES.md), the next update now enters `reflecbeat.dll:1005CD40`. This section describes the physical-only path without a cabinet USB provider. The result is the original USB error handler at `100EAC8B`, **not** a hardware pass, a title, TEST or gameplay. CApp continues to process events, update services, draw the resident sprite and labels, present, and advance its audio controls while waiting.

## Device task

| Owner / address | Ported behavior |
| --- | --- |
| Game `1005CD40`, `1005C5E0` | Submit `1005C5E0` using AVS export 6 with stack 4,096 and priority 3. Keep admission, running, worker error, device result and join outcome separate. Invalid admission does not initialize a device. |
| Game `1005C5E0` state 0 | AVS export 2 selects `fs`. Try `/factory` using the original `g:/` device. Never use a drive letter on the user's computer. Without optional media, the failed mount is not fatal. Advance to state 1 and wait 16 ms. |
| Game `10064A90`, `10064980` | A positive mount opens `/factory/rbfact00.txt` with flags 1 and permissions 0644. Stat, allocate, read, close and unmount. The presence flag follows a nonnegative read, not a particular string or synthetic file. No media is created or modified. |
| Game state 1 and `device.dll:100012A0` | Set check zero to 2. Pass 600 to device initialization. Reset the 280-byte owner and enter `100025F0`, which clears the 1,144-byte control area. `100033E0` clears the 24-byte endpoint record and calls `10003490` twice, for interrupt and bulk. A missing native provider cannot supply either handle. The original failure result is -1. Wait 16 ms after queuing state 3. |
| Game states 3 and 26 | Set check zero status and detail to 3. Wait 16 ms, set `12477DC1`, clear running byte `12477D73`, and return zero from the task. This return says nothing about USB success. |
| Game `1005C230`, AVS `1001A1C0`, `1001A740` | A positive descriptor and cleared running flag permit join and destroy. The second argument of AVS export 13 is an optional result pointer, **not a timeout**. Destroy the descriptor; only then can a later update observe the cleared `102AEB94` flag. |

The native worker publishes coherent snapshots under a mutex. The scene owner copies status and detail into the seven-check table; the worker never races text drawing. The stop path wakes a pending delay and joins before game data, descriptors or AVS mounts can be released. `AvsTasks::wait` and worker idle-list publication are separate events. The single-worker test waits for both before another admission. The production owner does not force thread completion on a fixed tick.

The scoped representation of factory media is `dev/vfs/drive_g` under the selected root, never a fallback to the game's `drive_e` or a host `G:` volume. The entire path must be nonsymlink directories. A missing mount or missing marker is allowed. An invalid stat, a directory substituted for the file, or a marker larger than 1 MiB is rejected at the native boundary. The supplied snapshot has no factory drive. The positive USB path is not implemented. The two unavailable ports are not substituted with a touch event, a test fixture or a fabricated user identity.

## Callback and error owner

`100EB320` queues step 2 on successful task admission, or the error procedure on refusal. The join runs at the end of a pass. Step 2 sees its result on a later pass and queues step 4. The step-4 comparison uses the **old** +56 count, strictly greater than 60. Step 3 sees the worker error and queues `100EAC50` at +32. The next `1000DEC0` invocation moves the old procedure and adjustment to +16/+20, installs +32/+36 at +8/+12, clears the pending pair and resets +52/+60. The substate change separately resets +56/+64. The total scene tick count does not reset.

`100EAC50` selects the first check with status 3. For check zero, `CErrorStatus` virtual +64 calls `100F4E90` -> `100F4CF0(1,0)`. Read row 1 at `10272D88`, not a compiled string table. The initialized cabinet at `10A71078` +12 selects localized text. The number is formatted with the row's verified four-digit decimal suffix. `100755F0` and `100755D0` bind three bounded UTF-16 buffers at child +28. Text comes from the verified module and uses the same CP932 adapter as font startup. The iPad locale does not override the cabinet.

Step 1 (`100EAC8B`) reads no physical keys without the device owner. The [native panel](ORIGINAL_CABINET_INPUT.md) now supplies its own switch edges to the same policy check without reporting a working USB device. The selected error row's two action fields are zero. The port does not turn a diagnostic control into a scene transition. The AVS owner publishes a ready **report** after reaching this stable wait, not an application exit. It keeps the scene alive until cancellation and publishes later clock, process, service, graphics and watcher snapshots. A failed admission is kept distinct from a failed check and never gets a fabricated USB code.

## Rendering

1. `100EB160` submits the 30 original startup labels and invokes `CErrorStatus` virtual +56 (`100F5300`) for the error procedure. `100F4C30` uses the child position pairs at `10273128`. The three strings are submitted above the panel at (115,587), (115,615) and (43,642). The physical error is displayed in red in the check list.
2. `1002AC30` uses the temporary sprite bank. The first pass calls `1002AF20`; subsequent passes reuse the same slot via `1002AFE0`. `1002AB80` hides the previous temporary sprite before the next draw. The background key is read at `10272D5C`, not supplied by UIKit.
3. `libafputils-win32.dll:10007E98` -> `10007E1C` resolves the first matching image in package order. `10006150` normalizes the source half-pixel UVs. This image uses a 700 x 186 region in the first resident 1,024 x 1,024 sheet. It is not cropped, repacked or separately uploaded.
4. `libafp-win32.dll:100033A0` -> `10003470` uses the next shared generation, a 264-byte layer, 188-byte helper and 32-byte bitmap record. Position is stored at +124/+128 and priority at +36. The background is at (34,581), level 1, priority 99. Native rendering uses the stored UVs and existing Metal texture before the level-zero glyph batch. The layer is reused; repeated draws must not grow the AFP heap. This narrow path does not implement general sprite scripts, transforms or movie execution.
5. The Apple host reveals the Metal view on the first scene presentation, not on the initial black clear. **Diagnostics** and **Game** switch only the diagnostic overlay. The main-queue token prevents an older run from hiding a newer run's message. Presentation waits while the app is in the background. Simulator presentation uses the standard selector; device pacing is not inferred from the simulator.

## Verification

- `rboriginaldeviceboot` uses generated roots for missing media, no marker, readable and empty markers, oversize refusal, exhausted task pool, repeated cancellation and cleanup. `python -B tools/verify_original_device.py --game-root <root> --dependencies <dependencies> --executable <rboriginaldeviceboot> --report <fresh-json>` executes the supplied `device.dll` failure instructions with inaccessible SetupAPI and isolated AVS calls. It compares four worker paths, twelve delay transitions and four joins. No hardware handle is opened.
- `verify_original_processes.py` retains the original first-five-frame tests. It resumes the actual sixth callback and schedules the isolated worker between frames 6 and 7. With that schedule, step 4 queues step 3 on tick 70, the handler changes on 72 and enters the wait on 73. The 69 additional batches through tick 74, callback fields, 1,876-byte check array, 11,192-byte error owner and second language produce 278 paired records. Generated cases delay completion to other ticks and exercise task refusal.
- `verify_original_resident.py` compares eight AFPU image fields. `verify_original_fonts.py` compares all 1,146 error-frame glyph vertices (32,088 bytes) with isolated original instructions using shared GDI metrics, in addition to the initial 960 vertices. This does not assert CoreText/GDI pixel parity.
- `verify_original_launcher.py` uses a read-only original directory, an unavailable-network fixture and a recording display. It checks the observed frame count against actual pump, audio and callback counters and confirms rendering continues after publication. The simulator test uses generated media and reads back the Metal target. Neither is an entire original Windows capture, a real cabinet or an M1 measurement.
