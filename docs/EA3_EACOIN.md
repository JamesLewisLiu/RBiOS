# EA3 eacoin cabinet initialization

The [package owner](EA3_PACKAGES.md) returns to the EA3 boot caller. `10006930` initializes eacoin before [network diagnostics](EA3_DIAGNOSTICS.md) (`1001FD80`). On the supplied configuration the task waits for an available service. This is not a login, payment, balance lookup or authorization to perform one. The offline adapter never posts an eacoin command. No new storage, player data or payment history is created.

## Source and lifetime map

All addresses refer to the selected EA3 image unless marked AVS. Evidence: isolated IDA function analysis, instruction inspection at `10006D30` and the paired comparison described below.

| Address | Behavior |
| --- | --- |
| `10006930`, `10052C40` | Import five optional fields into the 80-byte image at `10055F04`: u8 enable, 64-byte control path, u32 slot count, u32 option workspace, u16 consume limit. The disabled branch skips all eacoin registrations and task resources. In both cases the caller installs `10006840` on the outer finalizer. |
| `10020A40`, `100535E0` | When enabled, register the ten original type-1 eacoin method definitions on the existing XRPC registry. A 58-byte high allocation holds the registration and filter flags. No method is invoked. |
| AVS `1000B840`, `1000D580` | Query and clone `pos/eacoin` into a high-end private workspace. Native properties hold the references without narrowing pointers. Missing configuration is fatal when enabled. |
| `10006CD0`, `10009310` | Allocate the low-end option workspace, four bytes per slot binding and 556 bytes per slot, including slot zero. Write the index at +0, initialize the ten command words at +8 and the dword at +300 to -1, and leave the pending field at +28 zero. Limit arithmetic to the signed heap domain. |
| `10006D30`, `10006D90`, `10006DE0` | Read the original mounted `/dev/nvram/eacoin.xml` with the flag-7 workspace limit. Missing or unreadable options skip rule import but do not suppress task admission. For a loaded tree, visit the cloned configuration depth first, with 37-byte names and 64-byte paths. |
| `10006FD0`, `10052B20`, `10045AD8`, `10022BD0` | The first pass reads an optional event name and mandatory player and price paths. The second pass resolves the paths in the option tree, importing a u8 player at +178 and u16 price at +180. Only a nonzero player within the configured slot range is legal. Register each validated name on the primary client's existing PCB event owner. Duplicate names do not allocate a second entry. |
| `10006B40` through `10006B81` | A nonzero u8 control value sets +316 of the **tracker** at primary offset +136. This is distinct from the event queue capacity at the same offset in the +140 machine. A missing control value does not enable tracking. |
| `10006250`, `10006840` | Admit a priority-2 AVS task with a 4,096-byte stack request. Poll the service list with a 100 ms wait on mask `7fffffff`. After service availability, an empty command queue waits for the high bit. Stop by clearing the active flag and signaling all bits. Join and destroy the task, then release the event, mutex, slots, binding table, option and clone work, before unwinding share. |

## Checks and limits

Run `python -B tools/verify_ea3_eacoin.py --game-root <root> --dependencies <pefile-and-unicorn-directory> --executable <rbea3eacoin> --report <fresh-json>`. The verifier maps the hash-checked AVS and EA3 images, uses a memory-backed reader, executes property parsing, map import, cloning, registration and rule resolution, and substitutes platform operations for options, allocations, scheduling, waits, service lookup, locks and logs. The original idle worker is invoked with both service outcomes. An attempted XRPC call fails the test. Only aggregate counts and limits are exported.

The paired checks cover 171 synthetic cases and one mounted input, including 54 matched rejections and 170 original idle waits. Portable tests also exercise service availability changes, cancellation, overflow, unavailable options and failed allocations. The enabled mounted path has a 1,360-byte clone, two slot records, two rules and two additional event names. The runtime has 14 outer cleanup callbacks at the next entry. The later [cabinet callback](ORIGINAL_CABINET.md) now invokes local option reload during game main. No active payments, external service, physical device or end-to-end original process test is claimed.

## TEST control path

The [TEST page](ORIGINAL_TEST_MAIN.md) uses exports 98 and 99 to start and poll an abort. Export 81 with `/eacoin/reset` clears only pending slot fields. Neither path authorizes a payment or certifies service availability. The verifier now checks 256 guard, busy, completion and reset combinations, including 2,688 full synthetic slot records.
