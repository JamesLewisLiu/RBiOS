# Cabinet configuration write boundary

> Integration update: see [native filesystem and clock](AVS_NATIVE_FILESYSTEM.md) for the current Release path. The original component boundaries below are historical.

`CabinetConfigStore` is native platform code implementing the accepted storage policy. It is not claimed as a recovered AVS file export or XML serializer. The caller provides original serialized bytes, the original relative path and the original write trigger.

Only XML paths under prop/dev are accepted. Scores, profiles and history must never be passed to this API. It rejects traversal, absolute paths, symlinked target components, absent parent directories and backup roots overlapping the resource root. The first existing file version is copied byte-for-byte to a separate backup root; an existing backup is retained. Backup failure prevents replacement.

Writes use an exclusively reserved staging directory on the destination filesystem, check write/flush/close results, then replace the destination using the platform rename operation (MoveFileExW on Windows). Failed staging files are removed. This does not guarantee survival of power loss on every filesystem. The resource directory is trusted application-selected storage, not a hostile concurrent filesystem sandbox. Callers must serialize writers through one store instance per resource root.

On the Windows comparison host, a reader can hold a file without sharing delete access. A repeated isolated bookkeeping run reproduced `MoveFileExW` error 5. For sharing, lock or access-denied errors only, retry the same rename up to five times with a total requested delay of 124 ms. Before each retry, recheck the staging directory and both file identities, sizes and modification times. Do not retry if a version check fails or a file is read-only. There is no permissions change, delete fallback or in-place write. The Apple rename path is unchanged.

The tests use newly created fixture directories beside the test executable, never the original resource tree. They cover raw non-UTF8 bytes, backup retention, replacement, creation, invalid destinations and backup failure. A Windows handle test checks a reader that releases its lock and one that keeps it, including first-backup retention and preservation of the target on failure. After the change a local instrumented loop repeated the isolated two-start bookkeeping write/reload test 500 times. No live resource configuration was modified.
