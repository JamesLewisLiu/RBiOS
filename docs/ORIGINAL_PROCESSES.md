# Error status, process admission and CApp loop entry

`reflecbeat.dll:1016A46F` follows the [font preload](ORIGINAL_FONTS.md). The native owner now reaches the successful return from `1016A190`, sets CApp +149 in `1016A600` and enters `10169D00`. The first clock sample is not a rendered frame. The [cold boot passes](ORIGINAL_BOOT_FRAMES.md) resume at the platform message poll at `10169D53`.

## Status and dispatcher

| Source | Native state and effects |
| --- | --- |
| `10184B90`, `10184B70` -> `100F5260`, `100757D0` | The status record at `12479858` has a 32-byte header and ten 1,116-byte CFontString2 children. At construction, the child color source at `1249F248` is still zero. Its later CRT initialization does not retroactively change those children. |
| `1016A483` -> `100F50F0(0)` | Set layer 0, style 2, white color and empty 512-unit UTF-16 buffers; clear positions via `100755B0(0,0)` and hide via `100754D0(0)`. Parent position is (34, 581). |
| `1016A495` -> `100F50B0(1)` | Show the owner and all ten child labels. The caller records `[11]Boot/ErrorStatus`. This does not draw an error screen. |
| `1016A4BA` -> `1006A670` | Construct the 20-byte dispatcher at CApp +128 if missing. Bind the registration list, accessor, process memory owner and process mail. |
| `1006A5E0`, `1001EB20`, `1001EBA0` | Eight layers each own a vector, a four-byte iterator proxy and sixteen 16-byte process records. The unused ID sentinel is `7FFFFFFF`. |
| `10068E10`, `10068D80`, `1001ECD0`, `10068800` | Two mailboxes with sixteen 12-byte entries each. Empty entries contain zero, the ID sentinel and zero. |
| `10069010` | Scan the 74 twelve-byte rows read from the verified PE at `1036C438`. Retain their original order, including non-monotonic IDs. Reject duplicates, a missing bootstrap ID, null factory or a low layer byte greater than eight. Layer eight passes the source validator but is not a safe index into the eight actual layers. |
| `1006A1A0`, `100695A0`, `100697E0` | Resolve factory `10001120` for ID 0, reject an active duplicate and insert into the first free slot. `10069340` writes state 1 and `10069220` writes flag byte 3. The selected table uses layer 4, slot 0. |

`10001120` -> `100EAEC0` creates CBootScene (776 bytes). `100685C0` constructs its sequence and 20-byte sequence memory, including the `5345514D` tag and three sentinels. The scene owns a boot-error panel at +60 (`100A5BF0`, three `10075BC0` children) and update progress at +684 (`10136F10`, two BM2D primitives). Resource and process-info links bind to the native dispatcher, memory and mail owners. The 39 allocations total 3,620 bytes, excluding the static status image. Normalized references carry an allocation number and a checked byte offset. No raw ARM pointer is truncated and no imported address is invoked as code.

The dispatcher distinguishes list validation, allocation, admission and the scene's later callback. If validation fails the caller skips admission, not the subsequent boot operations. Only ID zero is admitted at this boundary. [Process mail and TEST](ORIGINAL_TEST_FLOW.md) cover the subsequent dispatcher walks and the factories for IDs 3 and 38. Unrestored factories are not silently replaced by ID zero. Native interruption drops the scene before its dependencies and does not claim an original normal exit.

## Boot tail and timing

The caller emits `[12]Boot/Process`, clears the two flag bytes at `1249F5D8`, emits `[13]Boot`, and sends the original information and warning probes through the existing AVS logger. No memory-usage log file is created. `1016A58A` maps the performance counter to a monotonic nanosecond clock and clears 30 doubles before `[14]Boot`. `1016A5C6` ignores the result of InitializeWinIo. The Apple platform explicitly reports physical cabinet I/O unavailable and does not claim that a device probe succeeded.

`1016A6AF` marks the application initialized. `10168A50` enters the loop. The wrapping millisecond deadline is the current tick plus 16. `10067CB0` divides the unsigned low DWORD of the counter difference by the low DWORD of the frequency, stores it at the current ring index and advances modulo 30. The first difference is against zero. This performance history is separate from the fixed 60 Hz simulation and from the sound sample clock.

## Evidence and boundaries

Run `rboriginalprocesses` for generated cases, including interruption at every substep, all 39 allocation failures, invalid lists, ring wrap and repeated cleanup. `python -B tools/verify_original_processes.py --game-root <root> --dependencies <pefile-and-unicorn-directory> --executable <rboriginalprocesses> --report <fresh-json>` compares 13 status images, the PE registration table, all 39 normalized allocation images, 360 independent list cases and 5,050 samples across 100 clock cases. The original tail is run in isolated memory, including the unchecked hardware return and CApp +149 store. CRT allocation, empty text formatting, diagnostic output, clocks and unavailable cabinet calls are controlled boundaries. Three unused bytes after each process flag are excluded from pointer-normalized comparisons.

The same comparator continues into the first five scene draws and the [USB error callback](ORIGINAL_DEVICE_BOOT.md). See [boot frame evidence](ORIGINAL_BOOT_FRAMES.md) for the initial 47 comparisons and the device notes for 278 additional paired records. No complete loop, online connection or M1 measurement is inferred.
