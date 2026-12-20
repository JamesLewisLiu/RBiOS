# Offline EA3 network diagnostics and service status

After [eacoin](EA3_EACOIN.md) the native owner starts two local tasks. The diagnostic task waits for a service entry. The status task waits for notice selector zero (services), with no positive boot result. The next startup call on the selected configuration is `libavs-win32-ea3.dll:10015D40` for secondary clients. The two tasks and their descriptors are not evidence of a reachable service, a completed EA3 boot or game main.

## Original call map

The addresses below refer to the supplied EA3 2.15.8 DLL unless labeled AVS. The control paths were checked with IDA, the original instructions and isolated platform fixtures. No destination is supplied to the diagnostic owner.

| Address | Native behavior |
| --- | --- |
| `1001FD80`, `1001FF70`, `100535A0` | Initialize a 1,064-byte diagnostic owner. Register one `traceroute.send` method, field +16 zero, bytes +20..23 equal to 1, 1, 1, 0. Read the process ID (AVS `10024870`) and initialize the original size and timer fields. Registration does not send anything. |
| AVS `10016940`, `1003A600`, `1003A660`, `10027E30`, `10027C60` | Retain protocol 2 first and then protocol 1. Each leases an AVS socket record, 20 private bytes and a type-15 descriptor before native handle creation. The supplied `net/enable_raw` setting registers protocol 2. Disabled or missing protocols and resource failures abort this step. The SNTP owner uses the shared datagram lifecycle and retains its loopback-only binding. |
| `1001EAE0`, `1001F610`, `1001FEB0` | Allocate the diagnostic mutex and the existing 1,000-second local balancer, then start a priority-2 task with a 4,096-byte stack request. Check the service table every 100 ms on the missing-service branch. Join the task before destroying the timer, lock, UDP and ICMP resources in order. |
| `1000CFF0`, `10013540`, `10009640`, `1000AC60` | Resolve the original server keepalive token, allocate a separate mutex and start a second 4,096-byte priority-2 worker. Read primary machine notices on a 500 ms cadence. The stop flag interrupts pending checks before the owner releases the task and lock. |
| `10025C20`..`10025D38`, `10009C38`, `1000CFC8` | Positive action notices update +36 in the associated primary machine and signal the primary event. The checker reads notice +36 and detail +40, independently of the packed state word and action detail at +44. No positive state is installed at startup. |
| `10009900`, `10009AEC`, `10009ED0`, `10009E20`, `10009DB0`, `10009D40`, `10009CC0`, `10009B50` | Check services, tracker, message, facility, optional PCB events and optional APS in selector order 0, 1, 3, 4, 5, 6. Pending selectors repeat without rechecking completed earlier owners. Preserve the original error code groups, including APS notices with nonzero detail. |
| `1000A110`, `1000A090`, `100098D0`, `10025590`, `10025600` | Maintain separate boot and monitoring triples. Handle terminal, advisory, tracker-ready, suspended and retry paths. A normal retry is 360 half-second ticks. Primary resume clears only failed notices and wakes the client. Terminal status sets the primary stop byte at +128. |

## Platform boundary

The original Windows ICMP owner requested a raw socket. This offline port instead acquires a real datagram ICMP endpoint on Darwin and an OS ICMP handle on the Windows test host. There is no raw-packet fallback, send, receive, DNS lookup or network probe interface. If the native resource is unavailable, startup reports the failure. This does not change the earlier keepalive policy: the raw keepalive transport remains unavailable. Active diagnostics, packet timing, service reachability and positive live-service operation are not validated. An injected service entry is not treated as permission to activate transport. The status worker initially waits because the primary operation loop has not started.

## Verification

`python -B tools/verify_ea3_diagnostics.py --game-root <root> --dependencies <pefile-and-unicorn-directory> --executable <rbea3diagnostics> --report <fresh-json>` runs the original initialization and status paths in isolated memory. The original uses platform fixtures for clock, socket availability, worker admission, wait, service lookup, allocations, locks and logs. Native tests use local handles, finite AVS resources, tasks and synthetic status words. No game data is sent to a server.

- 12 ownership cases cover protocol registration and socket capacity, including the second-socket failure branch. The mounted launch starts with both handles, no diagnostic service and no positive status.
- 1,572 checks compare pending selectors or the original result and detail. A further 744 completed checks compare the original worker's initial published triples and stop byte. These use synthetic machine states, not live responses.
- Portable tests additionally check interruptible waits, real service notice dispatch, disabled-service suspension, advisory and terminal transitions, timer expiry, cancellation and rollback. The outer boot stack now has 16 callbacks.
