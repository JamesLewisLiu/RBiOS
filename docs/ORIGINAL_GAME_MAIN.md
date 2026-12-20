# Game main and the first display frame

After the [offline EA3 return](EA3_EVENT_LOOP.md), the launcher retires the boot documents and calls the native game main owner. The service error remains visible. `bootComplete()` describes AVS only. Neither the EA3 return nor a completed presentation makes `game.initializationComplete` true.

## Call and data map

Addresses are for the supplied `reflecbeat.dll` build. The native implementation uses `OriginalGameMain` on the AVS owner thread. `OriginalDisplay` is the window and GPU boundary. A missing adapter stops at `10168F20`; it is not a failed Windows call or a successful headless boot.

| Original address | Native behavior |
| --- | --- |
| `10168AA0` -> `101689E0` -> `10169040` | Enter the wrapper, acquire millisecond timing, construct the application and publish its default allocator. A monotonic clock replaces the process timer-period request. |
| `1016A600` -> `10065790` | Sample time twice. Seed the four-word game stream from the first tick and keep the CRT seed separately. The destination byte in the initialized game identity selects J/A/K/C as 0/1/2/3. Other bytes select region 0 without replacing the initial setting of 3. |
| `1016A621` -> `10168F20` | Wait 3,000 ms before creating the window. Mode 0 requests fullscreen, 1 a normal window, 2 half size, 3 quarter size, 4 the work area. These are desktop requests; the Apple view uses the selected 50%-100% safe-area scale. The render size remains 768 x 1360. |
| `101690F0` | Prepare 14 presentation words. Slot 7 binds the native window rather than containing a truncated pointer. Try the original device type/flags in order: (1,132), (1,36), (2,68). Window, interface and exhausted device failures return 1100, 1101 and 1102, respectively. No loop or successful exit is reported. |
| `10169374` | Apply the initial render states, clear black and present. The Apple driver checks both drawable extent and command-buffer completion. |
| `10078200`, `10078940` | Retain a 760-byte render record and a 332-byte white-quad record. The first has two 32-byte target descriptors at +4 and two 320-byte sprite records at +68. Sprite +128 holds four 28-byte XYZRHW/color/UV vertices. The target quads invert both texture axes for K. The white quad does not. Texture identifiers are local references, not native pointers. |
| `1016A677` -> `10063380` | Bind the application and retain the exception/cache names and module search string as metadata. No Windows exception hook, loader or diagnostic file write is installed. |
| `1016A190` -> `100907A0` | Bind the current default allocator. Hand off to [game data](ORIGINAL_GAME_DATA.md). No game-data, file-cache or scene-ready flag is asserted. |

## Apple ownership and shutdown

`RBOriginalDisplay` attaches the view only at window creation. `RBOriginalDisplay.mm` acquires the Metal device, command queue, precompiled `OriginalScreen.metal` functions, blending and depth/stencil state, initial depth surface, two offscreen color/depth pairs, three vertex buffers and a readback buffer. The driver supports hardware creation, not the Windows software and reference fallbacks. Missing resources fail visibly. The initial clear does not draw the quads or test their sampled pixels. The view is paused; its requested refresh rate is not a frame-rate measurement. The [first boot draw](ORIGINAL_BOOT_FRAMES.md) dismisses the startup text. The game surface then remains active during the [original device error wait](ORIGINAL_DEVICE_BOOT.md). Diagnostics and retry remain accessible without entering another scene.

Stop wakes the original delay. During queued UIKit work the owner checks cancellation rather than blocking in a synchronous main-queue dispatch. The display checks a per-run token before detaching; a late callback cannot tear down a newer run. The game closes before EA3 and AVS. Cancellation at an incomplete call is not a normal game exit.

## Evidence and limits

Run `python -B tools/verify_original_game_main.py --game-root <root> --dependencies <pefile-and-unicorn-directory> --executable <rboriginalgamemain> --report <fresh-json>`. The comparison hashes the local image and runs its instructions in isolated test memory, with synthetic Windows, CRT, allocation and graphics operations. No x86 execution is part of the app.

The 720 cases combine six destination bytes, five window modes, four tick pairs including wraparound, and six device outcomes. The 360 successful display paths compare presentation fields and all three transformed quads and stop at the call to `1016A190`. The three failure groups each contain 120 cases. Native tests separately cover cancellation, rejected presentation and target creation, partial cleanup, and interrupting the real three-second wait. The mounted Windows host has no UIKit adapter. It stops at window creation with EA3 status 2002.

`RBLauncherTests` uses generated cabinet files, synthetic game tables and an attached simulator window, not the supplied game directory. It checks two launches at different scales, actual Metal presentation, target setup and detachment. These tests do not establish full Windows process parity, the game loop, TEST, remote services, physical display output or M1 timing.
