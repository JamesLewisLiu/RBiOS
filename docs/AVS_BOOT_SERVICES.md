# AVS service startup after main TLS binding

The 2026-12-19 prefix starts at `libavs-win32.dll:10022CD0`. It is part of the default native runtime, not the Debug component harness. The [next increment](AVS_NATIVE_FILESYSTEM.md) connects registration and mounting at `10013E00` when a game root is supplied. Resource construction does not imply that a filesystem is mounted or that networking is enabled.

IDA MCP evidence `ev_ae161bb57e1ab532447deb3b81e511cfe641a41fccde23d9f1b8b30123704b72`
confirms the caller at `10013BC0`. After `10022CD0` returns, the original
caller aligns the consumed filesystem bytes, logs `boot net_private`, calls
the private-network constructor at `10013CC9`, then reserves the remaining
heap area and rejects a remainder of 0x10000 bytes or less. This places the
private-network constructor immediately after filesystem resources in the
boot order.

The private-network constructor evidence `ev_eefa337087031bbbc1d1f15dd953d80b06d5d75a2ca9c819ba20fe6f96aeaa46`
confirms a second mutex is created before the socket pool. When the
configuration count at offset 1990 is positive, the pool uses 12-byte
elements, 16-byte alignment and a 32-byte allocation stride. The constructor
reserves `count * 32 + 59` bytes before alignment and returns the aligned
end pointer. The protocol-table constructor evidence
`ev_0c969d0fb616d7143a05a32cc6e3569cf54ab9a21991a2ee671ba0f45685fc5f`
confirms a fixed 0x380-byte table with 32 records of 0x1c bytes and a
0xffffffff sentinel at each record offset 0x18. These details match
`AvsPrivateNetwork` and its disabled-socket path.

The private heap constructor at `0x1002B080` was verified in evidence
`ev_9de059ea3250d4dd7f230ab9a5c422551c2324adc59bd34c43eab137b225d3d2`.
It creates the private heap mutex, passes the remaining arena and configured
heap block size to the native heap allocator, and registers the original
callback with kind 2. The caller rejects a remaining arena of 0x10000 bytes
or less before this constructor. The current native path uses the same
boundary and 64-byte private blocks.

## Source and ownership

Clock initialization evidence covers `0x10019830`, `0x10040E50`,
`0x10040FD0`, `0x10019900` and `0x10013DC0`. The original loads the
optional time configuration, selects seven clock callbacks by selector,
initializes timezone and performance-counter state, creates a mutex and a
60-second correction alarm, then applies the signed local offset. A failed
timezone query, performance-counter frequency query, mutex creation or alarm
creation enters the time fatal path. The native clock implementation keeps
the same seven-selector dispatch, signed offset and repeating correction
alarm while replacing the Win32 sources with platform clocks.

The caller then reaches `0x10014140`, which logs `boot net` and begins the
network property phase. Its first branch is controlled by the network
configuration flag at offset `0x7D2`. When enabled, the original opens the
configured network property file, queries its memory size, allocates the
property buffer, reads the file and releases all intermediate handles on both
success and failure. The observed instruction sequence preserves distinct
failure labels for `avs_fs_open_r`, `property_read_query_memsize`,
`p_malloc()`, `property_create`, `property_read` and
`avs_fs_lseek()`. This is the next boundary after the recovered AVS
filesystem, private heap, standard streams and time services.

The original `0x10005FE0` writes the AVS build, version, revision, platform
and product-mode values into the environment after creating the standard
mutex. The original `0x10013D50` processes the three standard streams in
order and rejects an empty standard-heap remainder. Evidence IDs are
`ev_9de059ea3250d4dd7f230ab9a5c422551c2324adc59bd34c43eab137b225d3d2` and
`ev_8424b6611ba265256560f80bc18a95ae805537112fb422e144fb31b625d58e1c`.

| AVS2 2.15.8 r6631 | Native behavior |
| --- | --- |
| `10022CD0`, `10043780`, `1002C610` | Allocate the VFS mutex from the live runtime, initialize root current directory and empty mount index. |
| `10043620`, `1002D0E0`, `100428E0`, `1002D640` | Read counts at 128, 130, 132 and 134; reserve 152/680/8/16-byte payloads in the AVS arena and issue real type-1 tokens. Preserve the separate link limit at 136. |
| `1002CD00`, `1002D360`, `1002D470` | In boot-owned mode the registry borrows the VFS mutex, mount and file slots and shared type-10/12 descriptors. Closing, failed opens and teardown return slots and references. The standalone registry retains its old reader lifetime. |
| `10011FB0`, `1003AFF0`, `1003B4D0`, `1003A7F0` | Copy 14 configuration bytes at 1988, allocate two mutexes, initialize 32 records of 28 bytes and optionally allocate a 16-aligned socket pool. Zero sockets does not skip the second mutex. No socket is opened. |
| `10013BC0`, `1002B080`, `1001D660` | Align the cursor to 16 and require more than 64 KiB remaining. Reserve 60 control bytes and eight bytes of metadata per block. Private blocks are 64 bytes and standard blocks 16. Both launcher heaps move into the dedicated owner. |
| `1002AE30`, `1001CFA0`, `1001C870` | Private allocation uses first fit, block rounding, zero fill, splitting and coalescing. Native extent records and callbacks replace packed x86 links. Invalid native pointers are rejected. |
| `10013D50`, `100436B0`, `100294B0` | Bind the three reserved descriptors to borrowed process streams, not ordinary file pool entries. Work sizes are 24, 10 and three times 284 bytes. Native cleanup never closes process streams. |
| `10005FE0`, `1000B08C` | Standard heap geometry, initial seed, 3,320-byte private allocation and bounded `/env/avs2` property initialization. Original platform metadata remains `win32`; this is not an x86 execution layer. |
| `10013DC0`, `10019830`, `10040E50`, `10040FD0`, `10019900` | Time path, signed offsets, standard-zone fallback, native wall/steady millisecond sources, seven raw clock selectors and a real repeating 60-second correction alarm. |

OS synchronization, clock sources and standard handles are platform adaptations. Original slot accounting is separate from native-width C++ control objects. No general-purpose standard malloc, complete property allocator, original log filtering, clock-file persistence or missing service export is implied by these startup paths. The boot owner keeps borrowed resources alive until shutdown. Failed private network initialization cannot be mistaken for a usable null cursor.

## Reproduction and limits

`tools/verify_avs_runtime_boot.py --dll <libavs-win32.dll> --dependencies <analysis-packages> --executable <rbavsnativeruntime.exe> --report <new-json>` checks SHA-256 `d062780e88927b442eb6443f310d9b9f692ce6426e3bbf7e284e9d0a15bdfc91`. It calls the three original stages independently and compares order, byte extents, tokens, heap geometry, consumption and GMT selection. It also checks the original stream bindings, work requests and private table bytes. Platform imports, native thread entry, locks, logging and memset have explicit boundaries. The updated oracle executes the time alarm setup with deterministic Win32 clock inputs. No Windows game process is launched.

Official IDA MCP evidence and offline reports are in `E:/MBR-2019121100/IDA/RBiOS/.build/original-boot-review/native-port-346cf6a/`: `official-fs-heap.json`, `official-stdio-time.json`, `official-init-helpers.json`, `official-block-allocator.json`, `official-allocation.json`, `official-heap-split.json`, `official-file-lease.json`, `official-environment.json` and `boot-trace.json`. These files and all original binaries remain outside Git.
