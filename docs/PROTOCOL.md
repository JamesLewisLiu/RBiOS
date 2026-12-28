# Recovered protocol fields and offline boundaries

All addresses refer to the fixed original DLL at base 0x10000000 and the existing decompilation. These interfaces are restored from this version, not inferred from another REFLEC release.

## Original requests and callbacks

| Address | Decompilation line | Interface / observation |
| --- | --- | --- |
| 0x1009CFE0 | about 124584 | PlayerReadRequest::prepare and original string/card mapping |
| 0x1009CEE0 | about 124559 | PlayerReadRequest::fields in original order and types |
| 0x1009C490 | initializer | read_score rid storage with 17-byte capacity |
| 0x1009C430 | about 124320 | playerReadScoreFields, containing rid |
| 0x1009D320 | about 124699 | rb6_player_read method |
| read_score registration | about 314532 | rb6_player_read_score method |
| 0x1009EB40 | vtable +32 | Preserve a pending method. Otherwise clear the four callback words and check the service state. |
| 0x1009EAF0 | vtable +44 | Call EA3 ordinal 20, set pending for a nonnegative return and report true for zero. |
| 0x1009EB80 | vtable +16 | Copy four callback words to +520 through +532 and clear pending at +540. |
| 0x1009F1B0 | about 125618 | XrpcCallbackState::originalStatus |

0x1009CEE0 calls AVS symbol XCd229cc00002c through IAT 0x10189744. Original field insertion order and numeric types are retained.

| Order | Name | AVS type | Original storage |
| --- | --- | --- | --- |
| 1 | rid | 11 / str | Prepared +550, 17-byte buffer |
| 2 | lid | 11 / str | Prepared +567, 9-byte buffer |
| 3 | ver | 4 / s16 | Prepared +548 |
| 4 | card_id | 11 / str | Prepared +576, 17-byte buffer |
| 5 | card_type | 4 / s16 | Prepared +594; original mapping 1->1, 2->2, otherwise 0 |

The callback status reads the object at +520. Pending returns 3. Otherwise original +8 selects the table below. With zero at +8, a nonzero +0 returns 0. Otherwise a nonzero +12 returns 1 and an empty record returns 4.

| Original +8 code | Result |
| --- | --- |
| 100, 101 | 2 |
| 102 | 14 |
| 109 | 6 |
| 110 | 7 |
| 111 | 15 |
| 112 | 9 |
| 113 | 10 |
| 114 | 11 |
| 115 | 13 |
| 116 | 5 |
| 120 | 12 |
| 123 | 8 |
| Other nonzero code | 1 |

## Guest player start

10177970 constructs the player module. Its fourth method is a 608-byte
object with vtable 10292CA4. 10177AAC clears bytes 552 through 607.
100B1610 selects that method and passes the guest's empty string to
1009BB30. The +32 guard reads the game publication at 12477E60 +4.
The offline poll publishes 5 here. An idle method clears its callback
words and returns false before endpoint lookup, request preparation or
EA3 submission. A pending method keeps its prior state.

10144280 still samples 100B15A0 after the exit animation. A cleared
record yields 4, so 100B1580 reads +596. The freshly initialized value
is zero. This path has no authenticated player, server response or
session identifier allocation. A zero service state would admit request
preparation and currently reports the unbound online submission explicitly.

1009B940 emits the following fields for an admitted request. The native
field builder is tested in isolation. AVS 1000DC80 calls 1000CF00,
which converts the type 47 variadic arguments into type 3 arrays.

| Field | Storage | Value type |
| --- | --- | --- |
| rid | +552 | String with 17-byte storage |
| ga | +569 | Four unsigned bytes |
| gp | +574 | Unsigned 16-bit scalar |
| la | +576 | Four unsigned bytes from publication +2761 |
| pnid | +580 | Sixteen unsigned bytes from the forwarding endpoint |

## Validation

tools/verify_protocol.py executes original prepare/field builders for eight cases, including card-type mapping and signed version values. AVS allocation/string copy is an explicit fixture. Independent kbinxml 2.2 output is compared with native KBinXML bytes.

Original 0x1009C490/0x1009C430 validates the score-read rid structure. Original 0x1009F1B0 is compared against 1,152 callback states without imported calls. In-capacity ASCII fixture strings are covered; original truncation semantics are not recovered.

Run `python tools/verify_protocol.py <game-root>` to also compare six
unsigned port values, 40 combinations of publication, pending and
admission state, and a completion via 1009EA90. The rejection tests run
100B1610 through the original vector and virtual guard. For an idle
method with service state zero, the test isolates the guard and the
submission wrapper and intercepts EA3 ordinal 20. It never opens a socket.

The general property suite compares 52 synthetic typed trees with kbinxml 2.2, including CP932/UTF-8, compressed/raw names and scalar/array values. Non-ASCII fixture values are represented by source Unicode escapes; their runtime bytes are unchanged.

## Transport and unresolved behavior

NetworkTransport is injectable. Modes separate offline play, an independent server and an embedded-service interface. Switching is disallowed with an active session and account/cache state is isolated. Embedded service remains unavailable without server source. Offline scores are not queued for later upload.

The Swift URLSession adapter defaults to disabled. Apple simulator tests
exercise it through in-memory URLProtocol. Integration with the complete
C++ business client remains open.

Original 0x1009EAF0 calls EA3 symbol XE592acd000004. Full EA3 envelope, encoding/compression negotiation, HTTP rules and response business parsing remain unfinished. services.rb4get registration at 0x1009B380 uses a template at 0x10292D40, but 0x1009B280 is a direct return in this build. Card methods inquire/getrefid/authpass/bindmodel/getdatalist are known names, not recovered wire schemas.

rb6_player_read response 0x1009D090 and read_score response 0x1009C3F0 route pdata into profile structures. Complete field parsing, account lifecycle, writes, score submission and discovery are not implemented by the field-builder tests.

All validation is offline. No server probe, login or score upload has occurred, and mock compatibility is not live compatibility.

## Planned device server

On 2026-11-10 the user supplied `10.9.0.19:18083` for later integration. Settings shows this address as a hint when no endpoint is saved. Existing endpoint settings take precedence. The transport scheme and service path still need confirmation during protocol integration. No discovery, probe, login or upload was performed, and the app remains offline by default.
