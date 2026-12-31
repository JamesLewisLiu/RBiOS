# Build 254 startup crash on iPadOS 14.6

## Evidence

The supplied crash report identified build 254, commit 07f50d7 and
arm64 image UUID EB59595C-72EC-3EA9-8210-8C81A5542E77. The packaged
executable matches this UUID. The fault was EXC_BAD_ACCESS (SIGBUS)
with KERN_PROTECTION_FAILURE on thread 24. Its 48 KiB stack abutted
a 16 KiB guard region. The fault address was eight bytes below the
first accessible byte. The saved stack pointer was 5,952 bytes above
that boundary. The system frames were in CFNetwork, SoftLinking, dyld
and pthread code. The evidence locates a stack guard overrun during
framework initialization. The device report stays outside the repository.

| Image-relative return offset | Recovered caller |
| --- | --- |
| 0x245AC4 | AppleServiceTransport::send, inlined post, requesting ephemeralSessionConfiguration |
| 0x77A98 | Ea3Discovery::fetch |
| 0x7DB0C | Ea3EventLoop::Impl::fetchList |
| 0x7D8EC | Initial queued services.get operation |
| 0x7D5A4 | EA3 primary event worker |
| 0x51A14, 0x518D8 | AVS native worker dispatch and pthread entry |

The arm64 call at 0x245AC0 goes through the selector stub at 0x29DBA0.
The class and selector references resolve to NSURLSessionConfiguration
and ephemeralSessionConfiguration. The data task would be created later
at 0x245C24 and resumed at 0x245C50. The crash preceded those calls.
Both build 254 packages contained NSLocalNetworkUsageDescription and
NSAllowsLocalNetworking. They used the same executable.

## Fix

The shared, private and on-demand Darwin workers now reserve at least
1 MiB on the native pthread. Larger requests and the default stack for
an unspecified request are preserved when larger. AVS descriptors,
logical stack values, task admission, reuse and priority are unchanged.
Guard pages remain enabled. This is virtual stack capacity per thread.

Restore a bookmarked directory only after the application becomes active
with a visible window. The existing request uses waitsForConnectivity
with its original deadline so local-network consent has time to arrive.
[Apple TN3179](https://developer.apple.com/documentation/technotes/tn3179-understanding-local-network-privacy)
describes how the first local operation can be delayed or denied.
The Service URL remains opt-in and the existing cancellation path is retained.

Startup writes checkpoints from the AVS owner and discovery worker.
The log includes actual worker stack capacity before CFNetwork setup,
task start, transport result, and subsequent major launch stages.
Each checkpoint waits at most 250 ms for its queued atomic write.
Ordinary UI writes remain asynchronous. An old launch cannot write to
a replacement session. Neither server addresses nor response bodies
are added by the transport checkpoints.

## Verification

Darwin tests measure pthread_get_stacksize_np on pooled, reused,
on-demand and private workers. The simulator submits the original 8 KiB
task request to a pool with a logical 48 KiB worker, checks its physical
stack and runs the Apple HTTP transport and XML decoder on that worker.
The reply comes from an in-memory URL protocol. The physical device
still needs a cold launch with the configured Service URL.

Release builds produce a separate dSYM ZIP with a UUID manifest.
The archive step compares the arm64 UUIDs and checks the extracted
symbol bundle. The symbols are separate from the installable files.
