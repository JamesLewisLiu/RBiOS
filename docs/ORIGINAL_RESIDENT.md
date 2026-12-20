# Cold resident files and AVS image mounts

After [BM2D reset](ORIGINAL_BM2D.md), the boot owner now dispatches the two original resident groups. The [sound owner](ORIGINAL_SYSTEM_SOUND.md) follows at `reflecbeat.dll:1006BFE0`. Loading an animation stream does not run its movie-global code or advance a scene.

## Game call sequence

| Address in reflecbeat.dll | Native effect |
| --- | --- |
| `1016A39E` -> `1005FB50` -> `10020870`, `10020990`, `1005FA80` | Allocate 32, 4 and 12 bytes. Link the list proxy and empty sentinel, clear count at +24 and flag at +28. The owner survives the call and `[06]Boot`. |
| `1016A3C6`, `1016A3CD` -> `100B2B50` | Scan 103 rows at `103647F0` twice, first group 0 then 2. Each 16-byte row holds a filename VA, regional flag, group and storage variant. The verified module supplies the table and strings at runtime. |
| `100B2A40` -> `10179B40` | Format `/data/graphics_rb6/` plus the selected name. Start `10179AA0` on the existing AVS worker pool with stack request 4096 and priority 1; wait for completion and destroy the task. |
| `1002A9B0` -> `1002A910`, `1002A980`, `1002B8B0` | Reuse an active resource or reserve the first free slot of 256 under the existing BM2D resource mutex. |
| `1002B910` | Mount the device at `/afp%d%s`, read the NGP package and register the movie streams, publish group and state 2, then unmount. Reuse increments the reference count without a second upload. |
| `1016A3D7` -> `1016A3FA` | Emit `[07]Boot/ResidentFile` after both group calls return, then reach the sound initializer. The caller does not test either group result. |

The 792-byte BM2D row has index +0, group +4 (initially 16), three 256-byte path fields at +8, +264 and +520, flag +776, reference count +780, state +784 and package handle +788. The supplied cold path uses an empty base string at `1028C702` and selects rows 0, 6, 9, 12, 63 and 1. No filenames or extracted tables are compiled into the app.

A failed task admission or loader return stops only its group. The first such failure sets the flag corresponding to `1037055C` and clears `10370560/64`; a later failure does not replace it. Failed mounts leave a reserved slot. A negative magic check leaves the mount for teardown as in the original early return. Native parser, device and capacity errors stop at the active recovery boundary rather than claiming a loaded package. The non-cold regional retry, RAM-backed variants and later release/reload logic are not implemented here.

## AVS2 imagefs

`libavs-win32.dll:10023270` registers the definition. `10023B90` owns 632 bytes of mount work, a service mutex, an AVS source descriptor and a private-heap tree reservation. `10023F60`, `10024330` and `10024390` check the 20-byte big-endian header, complement, optional 16-byte manifest digest, workspace extent and `imgfs` root. The digest includes alignment padding. Typed nodes supply offsets, lengths and signed timestamps. Native bounds checks reject malformed ranges. This is a single-volume read path: no super-image substitution, host path conversion for members or write access.

`100239FC` escapes punctuation, underscores and leading digits per path component. `10023860` opens a file rather than a directory. A type-12 descriptor owns 260 bytes of file work plus the common overhead. `10023620`/`100235B0` return the stored timestamp, length, one link and mode 0444. `100237D0` uses a signed low-word seek. `10023640`/`1002367C`/`100236F0` serialize access to the backing descriptor, clip reads to the member and advance each cursor independently. `10023AD0`/`10023AE0` release that source, the tree reservation and mutex. A normal unmount is busy while any member remains open.

The native snapshot reads each member through the mounted AVS path and preserves names and byte ranges in memory. A member cannot resolve outside the selected mount or into a nested override. The existing `IfsArchive` reader is used separately to check all 482 payloads. No extracted file, rebuilt archive or converted resource is saved. Native C++ tree storage, eager reads and file-open counts are not a byte-for-byte model of the AVS property allocator. Directory iteration and super-images remain outside this slice.

## AFPU, AFP and Metal

`libafputils-win32.dll:1000A000` -> `1000A050` checks `magic` (`1000DAF0`). `10003394`/`10003490` create a 72-byte package with its generation-tagged ID, original path (+56) and converter version (+60). `1000AF30`/`10005968` allocate a 28-byte sheet record; `10005D60`/`10005F1D` populate 20-byte image records with the sheet ID and UV half-pixel coordinates. The six cold packages each have one nearest/clamp BGRA sheet. The upload copies the complete image rectangles, including borders, not the cropped UV rectangles. The Apple backend retains the resulting Metal textures by ID until the resident owner releases them.

`1000D2EC` prepares movies and geometry. `10008970` stores handle, prepared movie, name, byte length and stream ID at +0/+4/+8/+12/+16. The BSI data controls byte-order preparation; it is not the length field. `100075E0` supplies 16-byte geometry records. The package fields are +8/+28 for sheet count/table, +10/+32 for images, +16/+44 for geometry and +18/+48 for movies. `10004C90` registers streams and sets bit 2 at package +4. In `libafp-win32.dll`, `10001AE0` -> `10001B60` assigns a free 20-byte stream, tags the slot with a separate 11-bit generation, and binds the prepared movie at +8. `10002C00` binds the name at +16. Native record references use arena offsets, not truncated ARM pointers.

The native importer pre-sizes movie and geometry arrays and retains immutable GE2D data for later traversal, not relocated Windows draw pointers. The six packages use 245,376 bytes of AFPU arena space including the cold system, plus the C++ owners and 22,020,096 bytes of texture data. These are not peak process or device memory figures. The parser indexes 15 timelines, 1,882 root frames and 191 shapes. Full geometry draw binding, movie-global initialization, extended packages, layout and font tables, later dynamic loads, script dispatch and scene playback remain separate work.

## Verification

Run `rboriginalresident` without arguments for generated-only tests. The host fixture covers digest and range failures, descriptor lifetime, escaped paths, scatter reads, duplicate acquisition, both group returns, sticky errors, failed-mount cleanup and device release. `rboriginallauncher` additionally interrupts each new boundary. `RBLauncherTests` exercises two launches with generated files; `RBBm2dTests` checks a generated texture by Metal readback and release. Neither test puts original files in the app bundle.

`python -B tools/verify_original_resident.py --game-root <root> --dependencies <pefile-and-unicorn-directory> --executable <rboriginalresident> --report <fresh-json>` checks the four module hashes and invokes the native inspection mode without a writable cabinet. It compares the native schedule and handles to isolated original list, scan, BM2D resource, image path/stat/seek, AFPU table and AFP stream instructions. Test hooks isolate allocations, formatting, task returns and system dependencies. The reference handle calls use observed member counts, not an independent full Windows NGP loader. The recording device checks CPU-side uploads, not hardware pixel parity.
