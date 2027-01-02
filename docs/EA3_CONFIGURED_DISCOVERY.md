# Service discovery and TEST recovery after build 250

The two device logs overlapped. Four terminations came from missing
registrations for NETWORK OPTIONS (48), CLOCK (52) and SYSTEM INFORMATION
(65, once). CLOCK failed twice. The reported 100EB399 address was the last
published boot stage. The actual exception occurred later in the scene
dispatcher. Build 250 also saved the URL only in the settings UI. Its
services.get request failed admission locally with -7 before any HTTP work.

## Configured Service URL

This section describes normal discovery. The separate [cabinet test
session](EA3_CABINET_SESSION.md) requires explicit review for one launch.

- No address means offline. The suggested address is never saved by opening
  the editor. An address already saved by the Release editor is used on the
  next startup unless the user explicitly chose Offline. Saving selects
  discovery. Clearing the URL returns to offline mode. With a selected
  directory the editor offers to save and restart the client.
- The app supplies the saved URL to the EA3 service table in memory. It
  does not rewrite ea3-config.xml. The AVS worker admits the local XRPC
  method through the existing service option, registry, halt and allocation
  checks. The platform resolves the configured endpoint only for an
  admitted request. The offline and unconfigured admission paths remain
  available for comparison.
- The event owner queues the HTTP POST on the standalone XRPC worker of the primary client.
  A six-second deadline bounds the request. A validated list is published
  before the services result event (bit 15) executes cD. The original
  notice advances to the tracker on success. Unavailable tracker submission
  fails locally, so the game may still report the absence of an online
  cabinet session. No tracker registration, authentication or score upload
  is attempted. A discovery error leaves the rest of startup usable.
- Discovery sends the software model and services.get method only. The
  ephemeral iOS transport rejects credentials and redirects, honors
  cancellation and caps replies at 256 KiB. XML and AVS binary responses
  are checked before use. The XML decoder accepts escaped query separators.
  Neither the returned URLs nor private fields are copied to shared logs.
- The Apple adapter can retain the direct IPv4 peer of the final URLSession
  transaction. Only a validated discovery publishes the observation. Rows
  with the same protocol, host and port can reuse that address for this
  publication. A different host, port or protocol gets no address from it.
  A proxy, cached response, redirect, missing metrics or IPv6-only route
  contributes no IPv4 observation. Numeric addresses remain independent.
  The next successful publication replaces all observations. No extra
  queries are sent and no peer address is included in shared logs.
- The Service URL panel reports the latest discovery. Entering
  [NETWORK CHECK](ORIGINAL_TEST_NETWORK.md) requests another list through
  the worker and refreshes the [tracker decision](EA3_TRACKER_EVENTS.md)
  in the panel and log. The original keepalive counters, EA3 participation and the
  local discovery result remain independent. The shop-name child returns
  edits to its parent for confirmation.

The requested independent service on port 18083 returned HTTP 200 and
22 service items to anonymous discovery from the Windows host. The response
contained XML-escaped query parameters and included an NTP item. All 22
items passed the C++ decoder with the host XML tokenizer. No returned URL
was followed by the verification client. This does not verify device Wi-Fi,
the iPad transport against that server or a complete online session.

## TEST dispatch and storage

| Page | Original registration and calls | Implementation |
| --- | --- | --- |
| NETWORK OPTIONS | 10002F70, 100D4150, 100D4030, 100D4310, 100D3DE0 | 200-byte owner, callback at +192, 32 bytes from cabinet +248. Regional rows, selection, prompts, factory action, save and discard. |
| CLOCK | 10002980, 100DB210, 100DB070, 100DB0C0, 100DAA60 | 156-byte owner, callback at +128. The eight bytes at cabinet +52 hold the configured flag and offset. Field adjustments do not change the host clock. |
| SYSTEM INFORMATION | 100030E0, 1016CE90, 1016CC10, 1016CCD0 | 128-byte owner. Public software and AVS version fields, unavailable values for absent or private fields. A fresh unclaimed contact or SERVICE exits. |

The launcher uses the same separate first-version backups for rb_clock.xml
and rb_net.xml as for sound. Failed saves remain visible. Reboot notices
accept a deliberate return to TEST on iPad. Unsupported main rows preserve
the current selection and input loop and show an unavailable message. They
do not create a placeholder scene or report a successful hardware action.

## Verification

Original-instruction fixtures cover 1,046 NETWORK OPTIONS snapshots,
1,429 CLOCK frames and 4,032 SYSTEM INFORMATION updates. The mounted
guest application route now visits all three pages through the main TEST
owner, returns to the parent after each, attempts the unavailable reset
without writing and exits through GAME MODE. The test also checks a manual
discovery refresh. Mock transports cover a private LAN address, an HTTP
failure, malformed input, cancellation, timeouts and the primary service
notice. These checks do not establish parity for every TEST page.
