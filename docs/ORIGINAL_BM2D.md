# BM2D cold start and the first AFP workspaces

The [game network caller](ORIGINAL_GAME_NETWORK.md) hands the existing display and AVS owner to `OriginalBm2d`. On the recovered path `1016A2FC`..`1016A339` invokes `10024490`, `10024560` and `100245D0`. After the first manager reset the caller emits `[04]Boot/BM2D`, restores opaque black and emits `[05]Boot/`. The next call, `reflecbeat.dll:1005FB50`, now leads to the [resident graphics groups](ORIGINAL_RESIDENT.md). This is not a completed game initialization, movie interpreter or title screen.

## Memory and initial state

| Module and addresses | Native behavior |
| --- | --- |
| Game `10024490`, `10024370`, `100243C0`, `10024400`, `10024450` | Own the default allocator with a real AVS mutex. A zero-byte request becomes one. The six counters use the platform's usable size rather than assuming a Windows malloc size class. The three live work requests are 1,212, 202 and 28 bytes. |
| Game `1002D0E0`; AFP `10020230`; AFPU `10011880` | Reserve separate 20 MiB and 72 MiB buffers in that order. Native alignment satisfies the original 16-byte allocation request and the stricter block geometry. The AFP fill is `FF`, the utility fill is zero. |
| AVS `1001D660`, `1001C52C`, `1001CFA0`, `1001C1A0`, `1001BFC0` | Keep the 60-byte control area, 8-byte records, packed 21-bit block counts, low-end allocation and release/coalescing. Pointers in the workspace are heap-relative offsets. Live allocation checks reject stale offsets. The original log function pointer is not embedded in ARM64 data. |
| AFP `10008D40`, `10001960`, `100017E0`, `10001810` | Reset the system image, set the half-scale float and bind the direct render owner. An 8,192-byte table references 256 groups of eight 20-byte stream slots. Clear every slot. Set policy 1 and attribute bits 16 and 8. |
| AFPU `10001020`, `10001580`, `10003360`, `10003490`, `1000EA80` | Apply the null-configuration defaults, create the 12-byte control record, four-byte package reference, 72-byte initial system package, label and 16-byte font owner. The initial package ID is `30000000` in hexadecimal. No font asset has loaded yet. |
| AFPU `10015360`, `10001300`, `10015280`, `10015300`, `100012A0`, `10001250` | Bind the utility render owner, initially reserve 1,024 rows of 24 bytes and nine rows of 12 bytes. After the graphics bind, release the first allocation before growing to 4,096 rows. Clear bit 4 and set bits 8 and 16. |

The AFP heap uses 32-byte blocks with 16,777,152 bytes of payload and 49,152 live bytes. AFPU uses 64-byte blocks with 67,108,800 bytes of payload and 98,816 live bytes. These numbers do not include other game state, working metadata or GPU memory. The animation allocator covers the boot path, not every later AVS reallocation policy. The real heap extents, stream addresses and first package are retained until shutdown. Failed initialization and cancellation release the acquired device programs, blocks and mutexes before the game window closes. An unavailable host resource is reported rather than continuing through an invalid device or null buffer.

## Device and pool initialization

`1002C630` obtains the viewport from the attached render target, not the scaled UIKit frame. `1002BAF0` binds that device. `1002E0B0` and `1002DBC0` use one transformed-geometry vertex program and seven distinct pixel programs, with a white 2 x 2 texture. The Metal path in `Bm2d.metal` and `RBBm2d.mm` uses the application library compiled by Xcode. There is no runtime shader source compilation. `10024970` queries the color write-mask capability; the Apple path uses an enabled color mask on the created pipelines.

The pixel operations are texture tint, two-texture alpha interpolation, grayscale, sepia, raster scroll, alpha blur and the source's HLS-based hue effect. Raster coordinates wrap at the half-width boundary. The alpha blur deliberately samples one diagonal twice and omits the corresponding straight-left tap. The 24-byte geometry input is separate from the 28-byte screen quads. `RBBm2dTests` renders and samples generated 4 x 4 inputs, including the white fallback, an asymmetric alpha mask and a hue change. It is not a full-scene or original GPU capture comparison.

| Game address | Cold state |
| --- | --- |
| `1002A820`, `1002B8D0` | A second AVS mutex and 256 indexed, 792-byte resource records. |
| `100258F0` | 101 slot records, 202 flag bytes, a 28-byte owner and 4,480 bytes of zeroed work. The native owner binding is one-based. |
| `1002ADF0`, `1002ABF0`, `1002B010` | Two banks of 4,096 sprites at stride 548. The initial release pass has no loaded sprite assets. |
| `1002B710`, `100296C0` | 2,048 layers at stride 556, with the initial final words 1 and -1. |
| `1002D2F0`, `10029AC0` | 2,048 paired name buffers of 520 bytes. The first status word is -18. |
| `1002D260`, `1002E160` | Two 86,088-byte draw buffers. Their first six words reset to 0, -1, 0, 0, 0, 0. |

## Reproduction and limits

`python -B tools/verify_original_bm2d.py --game-root <root> --dependencies <pefile-and-unicorn-directory> --executable <rboriginalbm2d> --report <fresh-json>` checks all four DLL hashes. It runs the source CRT constructors, BM2D caller, AFP/AFPU setup and AVS heap routines in isolated memory twice, with the write-mask capability off and on. The two cases each compare 7,274,758 normalized bytes, including touched heap headers, payloads, resource records, both sprite banks, layers, stream slots and render state. Pointer targets are normalized before comparison. Malloc sizes are platform-dependent. The original device, D3DX calls, locks, allocation, bulk set and diagnostic output use test fixtures. No original code or resource is included in the shipping package.

The native tests exercise both capability results, all 19 interruption boundaries, an invalid viewport, partial shader creation, allocator pressure and repeat cleanup. The native version retains the cold-state resources and implements the seven effect programs. Complete AFP script execution, dynamic movie and resource loading, later rendering and normal end-of-game teardown still require their own recovery and comparison. No iPad hardware or live service claim follows from these tests.
