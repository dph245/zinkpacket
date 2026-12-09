# 0018 Stop-and-wait AX.25 data and CLI receive flow control

## Context

The on-device link owns sequenced AX.25 frames. The CLI must be able to
consume received binary data without requiring allocation on the mesh thread.

## Decision

Keep a single outbound I frame and a single inbound mailbox. Advance V(S)
on successful first TX and V(R) when the I frame enters the mailbox. Send
RNR at the current V(R) if the next I frame arrives before the mailbox
has room. Send RR when the CLI has consumed the mailbox on a busy,
established link. A duplicate does not enter the mailbox again. At an
endpoint, unread data survive link release. A new link setup on the slot
or a local address configuration clears them.

Use the existing T1 TX completion event for data and recovery polls. On
T1 expiry, poll the peer before retransmitting an outstanding I frame.
Share the mesh event and one-shot timer between T1 and delayed T2 replies.

## Consequences

The link retains at most one frame in each direction and the local CLI
can apply backpressure. Transparent KISS retains ownership at boot.

## Status

Accepted in ZInkPacket Sprint 9.
