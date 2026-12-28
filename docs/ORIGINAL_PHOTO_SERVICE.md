# Photo service lifecycle

The offline integration covers the application-owned service at
reflecbeat.dll 10053C60, 10055C90 and 10055280. No uploaded media,
player identity, original configuration or player data is stored here.

## Native resources

- 10053C60 creates an EA3 ordinal 2 client. 1000C720 forwards to
  1000E470 with capacity 0x200000 and SHIFT_JIS. The standalone owner
  reuses the native XRPC worker and its two independent buffers, mutex,
  wake event, completion event and AVS TLS. It has no primary machines.
- The mounted /prop/uploader.xml is parsed through the launcher adapter.
  Its 10055C90 map at 102AEAC8 has ten typed fields in 24 bytes. The
  file and live property workspace are bounded by 0x100000 bytes.
  Invalid data fails explicitly. A disabled configuration retains the
  outer client and status mutex without starting the uploader.
- AVS ordinal 191 at 10005EB0 calls 1001C520 with flag 1. The standard
  heap uses the low-end search, 16-byte blocks and zero fill. Each
  lease is independent. The selected configuration requests 2,097,152
  bytes for post data, 4,096 for properties, then 32, 1,096, 56 and 96
  bytes for the two-file tables and their sentinel.
- 10055130 creates an empty volatile uploader property root. 10053FD0
  registers declareUpload and commitUpload from 103780F0 with the
  local method registry. Neither method is invoked during setup.
- 100559D0 runs with stack request 4096 and priority 2. It waits on
  mask 0x7fffffff for 100 ms between service-list lookups. When the
  service exists but there are no items, it blocks on 0x80000000.
  Shutdown signals all bits, joins the task, destroys its descriptor,
  releases the event and mutex, drops the property and frees all six
  leases in reverse order. The XRPC owner and outer mutex follow.

## Verification

Run the portable rboriginalphotoservice tests and
`tools/verify_original_photo_service.py <root> <photo-test-executable>`.
The latter passes host XML events for the same bytes the native AVS
mount reads. It compares the configuration image, observed allocation
requests and frees, method names, worker parameters and teardown
sequence with isolated calls in the supplied PE. The original service
boundaries are intercepted. The native test creates both real workers
without connecting to a network.

The portable suite covers disabled and malformed configurations,
pressure at each standard reservation, exhausted task capacity,
registration failure, lookup failure, both waiting states, stop and
repeated destruction. The mounted three-stage test separately uses
a typed enabled configuration and a permanently unavailable service
provider. It verifies concurrent operation and resource return together
with the original sound, scene and display owners.

## Remaining differences

Only the idle service lifecycle is implemented. A request cannot start
an actual capture yet. JPEG encoding, anonymous jacket replacement,
payload construction, retry execution, remote upload and server replies
are unverified. No successful upload is synthesized. No background
submission queue survives the application.
