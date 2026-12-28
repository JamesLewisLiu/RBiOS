# EA3 cabinet POS configuration

The [primary client](EA3_PRIMARY.md) now enters EA3 `10025330` with the working `ea3` property, configured slot count and option buffer size. It reads the selected cabinet's existing settings without applying a transaction. The next call from `1002548F` enters [bookkeeping](EA3_BOOKKEEPING.md) at `100199C0`. The POS configuration checks below stop at that call, not at EA3 completion.

## Volatile cabinet credit state

The guest start path now uses the live EA3 POS instance. The selector
3 query at 100230E7 resolves a consume rule and sums matching players'
credits at slot +8 (100235A0). Free play permits a configured rule.
An unknown path returns no value, distinct from insufficient credits.

10024E60 combines coin and service pulses in the two counters at +0
and +4. Service pulses contribute first. The conversion ratio at
+20 and +21 sets the number of credits. The counters at +12 and +16
track contributions in units of 420. 10024F30 checks the player's
aggregate and consumes credits in slot order. The local implementation
keeps these updates under the AVS service mutex. Tests use synthetic
coin and service events. The physical input path, accounting writes
and external event delivery remain outside this implementation.

## Source and implementation

| Module and address | Recovered behavior |
| --- | --- |
| EA3 `10025330`, `10023A40` | Create a service mutex, use the low slot-count byte plus one and reject a wrapped capacity. Allocate and clear 24 bytes per slot from the high end of the private heap. Index zero is reserved. |
| AVS `1000B840`, `10037920`, `10037A00`, `10050A50` | Query the packed-name `pos/coin` subtree. Account for nodes, attributes, out-of-line values, six-bit name storage, end markers and independent byte and word lanes. The clone allocation is `(52 * nodes + externalBytes + 638)` rounded down to eight bytes. This is not the XML file length. |
| AVS `1000B080`, `1000B08C`, `1000D580` | The supplied launcher creates a source property with flags 23. The clone destination uses flags 7. Both use packed names. The earlier XML inspection fixture uses `0x1017` so test code can read expanded names; substituting that tree here caused the original clone to reject the source. The native owner reserves the measured private area and holds a separate deep copy with native-width links. |
| EA3 `100239B0`, `10023A6C`, `10023B00` | Open `/dev/nvram/coin.xml` via the active mount, not the launcher defaults. The configured arena bounds the decoded property. Walk event definitions recursively in source order. The launcher limits input bytes separately. Missing or invalid required data stops the caller; it is not rewritten or replaced. |
| EA3 `100241E0`, `100537A0`, `1004BE8C` | Import consume fields into the 180-byte layout and resolve the two typed option references against the separate options document. Check the one-based player range before registration. |
| EA3 `10024300`, `10024810`, `100537E0`, `1004BEBC`, `10053820`, `100240C0` | Resolve direct coin inputs and up to four linked inputs for service events. Validate target kind, slot, player and conversion index. Repeated bindings must agree on the conversion and player bytes at offsets 20, 21 and 22. |
| EA3 `10022BD0`, `10022B30` | Deduplicate PCB event names. The reference table starts at 32 entries and doubles on demand. A registration failure is counted separately and is not a fatal rule failure. Native leases replace original pointers; growth uses allocate/copy/release rather than claiming parity with all AVS realloc strategies. Names are freed in order before the table and queue. |
| EA3 `100249EC`, `10024A40` | Read the final referenced mode byte from the existing cabinet property. The bridge reports only counts and storage sizes; no operator setting or private identifier is exposed. |

The selected source has 204 nodes and 1,924 bytes of external values in the coin subtree. The original and native sides agree on a 13,168-byte clone, 35 rules and 34 registered names. The launcher does not register the POS shutdown callback until `10025330` returns. Before that point cancellation must explicitly release the partial POS state ahead of primary-client teardown. The primary's eleven existing finalizers remain live.

## Verification

Run `python -B tools/verify_ea3_pos.py --game-root <root> --dependencies <pefile-and-unicorn-directory> --executable <rbea3pos> --report <fresh-json>`. The isolated host harness uses the two hash-checked modules, feeds XML bytes through an input callback and executes the original packed parser, size query, subtree clone and POS control path. It stops before bookkeeping or on the original fatal branch. Opening the options document, locks, allocation and logs are fixtures. The native comparison receives XML token events; the separate mounted launcher run verifies file access and unchanged bytes. The harness does not start a Windows process or connect to a server.

The 81 size comparisons, 178 synthetic POS cases and one selected-cabinet comparison include 88 matched rejections. They cover storage boundaries, nested events, duplicate and missing links, conversion indexes, table growth, disabled PCB events, and conflicting slots. The native tests also check partial cleanup and name-table exhaustion. The comparison is not a general AVS property allocator proof. Active cabinet input, live transactions, full EA3 boot and device play remain unverified.

External Official IDA MCP records include `official-ea3-pos-boot.json`, `official-ea3-pos-config.json`, `official-ea3-pos-tree.json`, `official-ea3-pos-parameters.json`, `official-ea3-pos-rules.json`, `official-ea3-pos-event-release.json`, `official-avs-pos-stat.json`, `official-avs-pos-property.json`, `official-avs-pos-property-counts.json`, `official-avs-pos-workspace.json` and `official-avs-pos-private-realloc.json`. Original input files and local captures are not in Git.

## Display reads

100233B7 and 1002346A call 10023510 for selectors 2 and 1.
The native balance query reads both under the same service mutex.
Credits at +8 span the player account across matching cabinet slots.
The coin and service counts at +0 and +4 belong to the selected slot.
A missing coin rule has no balance. The free play path returns zero.
Reading the display does not consume a credit or update bookkeeping.
