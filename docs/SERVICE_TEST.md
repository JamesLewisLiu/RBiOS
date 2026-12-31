# Service URL and Test Service

The Release startup navigation bar exposes **Service URL** and **Test Service**
before folder selection, while the launcher is running and during the
cabinet error wait. The build number and commit remain visible on a second
title line.

The editor shares the existing remoteEndpoint preference. Enter a host and
port, or a complete HTTP or HTTPS URL with an optional path. A host without
a scheme uses HTTP. The suggested address is the requested test server at
`http://10.9.0.19:18083/`. It is only a suggestion until explicitly saved.
Clearing removes the preference. The editor rejects credentials, fragments,
query strings, malformed hosts and out-of-range ports. Changing this setting
does not edit original game data or change serverMode.

## Manual discovery

With an existing address, Test Service starts one request. With no address
saved, the editor requests confirmation through Save and test. Closing the
panel, cancelling or entering the background cancels the request. Test again
starts a new request. Results from a previous session cannot overwrite it.

The diagnostic posts a minimal XML call containing only the supplied
software model and the services.get method to the exact URL. It uses the
same HTTP POST builder as RemoteTransport. It supplies no player, card,
cabinet or account identifiers. Credentials, cookies, caching and redirect
following are disabled. The request timeout is eight seconds and the
resource timeout is ten seconds. The local-network declaration permits
testing local HTTP endpoints. Use HTTPS where supported.

The result displays HTTP status, elapsed time and either the service count
or a diagnostic. HTTP success alone cannot establish service discovery.
The decoder accepts a plain XML or binary AVS response, checks a direct
services node with decimal status and validates each item locally. It
does not follow advertised endpoints. Replies are bounded to 256 KiB.
Only the result summary enters the startup log when a directory is open.
The URL and response body stay out of shared logs.

The test is independent of the offline game session. It does not perform a
login, attempt encrypted protocol negotiation or submit scores. Servers
requiring a cabinet identity, other request fields or an unsupported wire
format may reject this diagnostic. Manual discovery does not change the
production cabinet check or establish server compatibility.

## Verification

The simulator suite uses an in-memory URLProtocol, isolated preferences,
synthetic XML and binary messages, malformed responses and cancellation.
It checks the startup buttons, editing, saved addresses, request body,
HTTP errors, timeouts, oversized responses and service result categories.
No live server is needed by the build or tests.
