# 0017 AX.25 link ownership and T1

## Context

A transparent KISS host can run its own AX.25 link state machine. A
firmware state machine listening to the same traffic could send a
second or conflicting response. The shared radio queue can also hold
AX.25 traffic for CAD or airtime pacing after a local connect request.

## Decision

Boot with transparent KISS. A local command can assign AX.25 ownership
to the firmware when its link is down and the shared Dispatcher has
neither queued nor active AX.25 TX. At that boundary the Dispatcher
switches both ingress delivery and permission for raw host AX.25 TX.

The Heltec BLE profile uses that boundary to select the UART parser.
Selecting WA8DED reserves AX.25 for the firmware even during terminal
initialization. `JHOST0` changes the UART framing within WA8DED. The
Companion CLI changes ownership back to transparent KISS.

Keep the link state machine on the mesh thread. Its one outstanding
command uses the existing Dispatcher packet pool and queue. A
packet-specific callback carries the radio's successful completion or
a terminal failure. Arm T1 only on successful completion, using the
monotonic clock. The timer only posts an event to the mesh thread.

## Consequences

MeshCore and AX.25 still share CAD, ordering and airtime accounting.
KISS can host its own link after ownership returns. The on-device
mode begins with direct modulo-8 establishment and release.

## Status

Accepted in ZInkPacket Sprint 8.

## Incoming UA completion

SABM and DISC reserve the same callback slot for the UA response. The
local T1 setting bounds the response window from receipt of the command.
If the shared pool is full, T2 schedules another attempt within that
window. The Dispatcher checks the remaining window against estimated
airtime before starting TX. On expiry the state machine cancels a response
still in the queue. An accepted transmission keeps its callback and
settles on the radio verdict. A positive TX verdict is required before
reporting an incoming connection as established. AX.25 T1 for an outgoing
command still starts at that command's TX completion.

The two stations can observe different setup deadlines. A late UA with
Final set from the timed-out setup peer triggers an unsolicited DM with
Final clear. The matching connected peer closes the link on that DM.
A DM with Final set still needs an outstanding poll in the connected
state. See [AX.25 2.2, §§ 6.3.5–6.3.6 and Figure C4.5](https://files.tapr.org/tech_docs/AX25/AX25.2.2.pdf).
