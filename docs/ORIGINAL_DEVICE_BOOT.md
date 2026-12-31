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

The native adapter accepts the MBR pair in order (0x100, 0x101). State 6
queues 26 and the existing task owner joins. After the boot delay the
dispatcher replaces boot with application scene 2. Diagnostics report
this handoff, not completion of later scenes or the other cabinet checks.
An absent or mismatched pair retains the missing-service result 50,
status and detail 3, and SECURITY ERROR 5-1502-0000. This is an offline
device model, not an instruction comparison of the physical success path.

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
