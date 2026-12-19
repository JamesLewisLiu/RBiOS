# Original startup entry: recovery build

The default Apple root is OriginalBootViewController. It selects or restores resource access and invokes RBOriginalStartup. File/XML preparation uses a serial queue; a dedicated native runtime thread owns AVS TLS and service lifetimes. It does not construct the catalog, menu or StageSession, and does not fall back to the component harness after an error. Debug builds can explicitly use the --component-harness launch argument; Release builds cannot select that route.

## Executed prefix and exact stopping point

The current owner verifies the hash-bound game DLL, reads prop/avs-config.xml through the real native file adapter, and feeds Foundation XML events into recovered AVS property semantics. CP932 strings are converted back to original encoded bytes; binary images and resources are not rewritten. The launcher uses property_create flags 23, including duplicate nodes. XML syntax tokenization is native platform glue, not a claim that Foundation implements the entire original AVS parser. The encoding declaration is scanned through its terminator, including declarations longer than 1024 bytes; UTF-8 BOMs are handled explicitly and unsupported or conflicting encodings fail. Before platform tokenization, an in-memory byte pass protects original CR/CRLF text and literal attribute whitespace with numeric references, including CR inside CDATA. Comments and processing instructions remain unchanged; no original file is rewritten. Unsupported encodings/types/content, document-type declarations, custom entities and CP932 CDATA delimiter overlaps fail explicitly; external entity resolution is disabled. This protection does not claim complete original XML grammar equivalence.

The owner allocates the two 16 MiB heap buffers selected by the original launcher for this game, imports the original 2528-byte configuration, applies product-mode corrections and allocates the recovered descriptor pool. It checks the descriptor arena extent using the original 24-byte record accounting, while native payloads remain pointer-width safe.

The [native runtime](AVS_NATIVE_RUNTIME.md) starts the reserved alarm worker, binds the main TLS context and initializes [filesystem resources, private network tables, heaps, streams, environment and clocks](AVS_BOOT_SERVICES.md). The [native filesystem backend](AVS_NATIVE_FILESYSTEM.md) registers the six version-bound definitions, mounts the configured devices and restores cabinet clock offsets. With the supplied layout it reports `bootComplete=false` at `libavs-win32.dll:0x10014140`, before AVS network startup. Earlier failures identify the real stage. No game, EA3, SNTP or live network connection is started. The trace is adapter diagnostics, not a recovered logging subsystem.

Both heap buffers move into the runtime thread. Retry and directory changes stop and join the old owner before resource access is released. The bridge exposes the actual boot status, not a constant response. File and network services must not return fabricated success to advance startup.

## Verification

Portable tests exercise startup and failure unwind, configuration import, finite resources and actual host file reads. Apple tests cover XML conversion, missing DLL failure and default-root selection. Neither a successful archive nor these tests establish device playability.
