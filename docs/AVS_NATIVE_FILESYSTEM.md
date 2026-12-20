# AVS factory registration, cabinet mounts and clock

The Apple entry passes the security-scoped game directory and a separate per-root Application Support backup path to the C++ runtime. With the supplied 2019121100 cabinet layout startup reaches [local network initialization](AVS_NETWORK_BOOT.md) at `libavs-win32.dll:10014140` and continues into [offline SNTP](AVS_SNTP.md). Without a selected root, portable prefix tests still stop before registration. Neither route starts EA3 or claims full AVS boot.

## Source map

| AVS2 2.15.8 r6631 | Native behavior |
| --- | --- |
| `10013E00`, `10029080`, `100433C0` | Use the existing dispatcher, fixed built-in definitions, shared type-9 descriptors, name hashes and finite filesystem slots. Factory identities are closed, not injectable code pointers. |
| `10043550`, `1002AB90`, `1002A9B0` | Default `fs` allocates 24 bytes of private work, a mutex and an unscheduled alarm. The other five built-in init routines resolve to the original `100514E0`. Releasing the owner detaches mounts and returns work, slots and descriptors. |
| `1002CD00`, `1002CF20`, `1002D360`, `1002D4A0` | Default mounts and file leases reserve 10 and 284 bytes respectively from the private heap. Original option parsing and longest-prefix resolution precede native file I/O. The selected native root is not part of the original 256-byte guest path limit. |
| `100140B0`, `10019550`, `10019720`, `10019790` | Read clock control 7, or apply defaults (8) and save (6) for a missing cabinet clock. The map at `10076F40` contains two optional signed 32-bit fields below `/opt/clock`. A GMT value outside -86399..86399 preserves the platform offset; the local value is always assigned. |

The six original factory definitions are registered, not six complete read/write implementations. In the supplied configuration `/`, `/dev/nvram` and `/dev/raw` all use `fs`. A request for a different backend or an optional mount table fails explicitly. No other backend is routed to `fs`. The game-stage `e:/` alias is available for `/e_drive` under `dev/vfs/drive_e`; AVS boot does not mount it early. The [later game owner](ORIGINAL_GAME_STORAGE.md) now registers `ramfs` and mounts that alias after the data callbacks. No volume control, physical cabinet operation or network request is issued.

Native path checks reject absolute device mappings, traversal and symlinked target components. The registry and file leases are torn down before the borrowed arena and TLS. Existing unsupported or malformed clock documents fail visibly instead of being overwritten. The only creation path is a missing `/dev/nvram/clock.xml` resolving to `dev/nvram/clock.xml` in the selected directory. The app uses `CabinetConfigStore` and the original 60-byte KBinXML encoding. No player data is persisted. General writes, XML clock variants and non-default filesystems remain outside this implementation.

## Verification

Add `--cabinet-executable <rbavsnativefilesystem.exe>` to the [runtime oracle](AVS_BOOT_SERVICES.md) to execute the original `10013E00` and `100140B0` in addition to the startup prefix. Thirty-six cases vary device presence and signed offsets. The oracle checks the source definitions including all 27 non-null callback slots, registration and mount counts, private heap consumption, serialized clock bytes and values read back. Source file operations for the clock are in-memory hooks; the native comparison uses fresh isolated directories. The native fixture also exercises duplicate registration, capacity failures, invalid paths, busy mounts, outstanding file cleanup, malformed data, unsupported filesystems and restart.

`rbavsnativefilesystem --read-cabinet GAME_ROOT` uses the supplied version's matching configuration values, reads the real clock through the mounted filesystem and has no backup destination, so a missing clock fails without writing. It is not the Foundation XML parser or a full-game run. No original configuration was changed in validation.

Official IDA MCP results in the analysis directory `native-port-346cf6a` include `official-addfs.json`, `official-clock-settings.json`, `official-clock-restore.json` and `official-clock-io.json`. `100140B0` was checked against instructions after its decompilation failed. Evidence and original binaries remain outside Git.
