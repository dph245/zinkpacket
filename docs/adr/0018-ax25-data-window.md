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

T3 uses the same event timer. The connected link records the time of
establishment and valid peer I and S frames. T3 queues an RR/P or RNR/P
when the transmit window and enquiry state are clear. A confirmed poll
uses the existing T1/N2 recovery path. A valid Final rearms T3. If an
initial poll cannot enter the local TX queue, the next opportunity is
the next T3 interval.

## Consequences

The link retains at most one frame in each direction and the local CLI
can apply backpressure. Transparent KISS retains ownership at boot.

## Status

Accepted in ZInkPacket Sprint 9.

## Sprint 24 amendment

Each link has a fixed transmit ring with seven entries. MAXFRAME limits
both host admission and the count sent before acknowledgement. Each entry
holds the PID and information bytes permitted by the radio frame limit.
The receive mailbox remains one entry.

V(A) and V(S) delimit the transmitted part of the ring. A valid N(R)
removes the acknowledged prefix. The replay count identifies the remaining
suffix after REJ, recovery Final or clearance of peer busy. Replay takes
precedence over first transmissions and retains the original N(S) and PID.
Each segment uses one tracked Dispatcher slot. T1 starts at TX_DONE and
tracks the oldest outstanding frame. A queued newer I frame can give up
its radio slot to a T1 enquiry. The radio completion settles a frame
already in flight before the enquiry proceeds.

WA8DED `O` controls individual endpoint windows and the channel 0 default.
The intelligent relay applies one configurable limit independently to
each segment. Both mechanisms start at one after boot.
[AX.25 v2.2, §§4.2.3–4.2.4, 4.3.2 and 6.7.2.3](https://files.tapr.org/tech_docs/AX25/AX25.2.2.pdf)
· [TheFirmware 2.6, command O](https://ralfzimmermann.de/tf26_2.html)

## Sprint 26 amendment

The transmit ring holds indices into a dedicated static pool of 24
I-frame payloads. Of these, twelve guarantee one entry per endpoint or
relay segment, even while that segment is idle. A segment can borrow
up to six additional entries, subject to MAXFRAME and the shared quota.
A cumulative ACK releases its prefix. A retransmission uses the same
entry and preserves PID, information and sequence number. The radio
Dispatcher retains its own encoded copy and its existing packet pool.

The endpoint reports a refused host write at quota exhaustion. The
relay retains its admitted ingress mailbox and advertises RNR while
waiting for space. The existing relay retry timer also handles space
returned by a different link. An ordered disconnect drains accepted
data. Terminal release returns any remaining entries. A peer SABM
that would reset a local link with pending TX receives DM, and the host
receives a link failure. The endpoint mailbox survives that release.

## Sprint 27 amendment

The pool holds 48 entries. Twenty-four guarantee one entry per endpoint
or relay segment. Twenty-four can be borrowed under the same MAXFRAME
rules. Radio packet allocation and admission limits remain in the Dispatcher.

## Sprint 30 amendment

Record each cumulative acknowledgment and keep an original TX completion
timestamp alongside each occupied TX entry. Estimate RTT from the newest
frame acknowledged by a clean I or supervisory frame. Ambiguous
acknowledgments during recovery or busy do not update the estimate.
Statistics and both adaptive estimates belong to the segment.

Opt-in data T1 starts at the fixed 10-second setting. Smooth RTT with
weight 1/8 and absolute deviation with weight 1/4. Use RTT plus four
deviations, bounded to 3–30 seconds. On data timeout, double the armed
interval within that limit. Keep N2 and the existing setup, DISC,
standalone T3 enquiry and local TX admission timers.

Opt-in MAXFRAME starts at one, rises to two after eight clean
acknowledgments, and returns to one on data timeout, REJ, replay or
RNR without progress. A reduced window retains accepted frames. A
manual per-channel WA8DED setting takes precedence through release.
The endpoint and relay banks each select off, data T1, MAXFRAME
or both while their links are idle. Both banks start off.

## Review follow-up for Sprints 21–30

The Dispatcher exposes its active regional pacing or duty-budget hold
to AX.25 links. If the radio queue rejects a frame during a hold, retry
local admission at T2 and renew the local admission interval. Retain
an accepted I frame and defer an unadmitted T1 recovery poll. N2 is
charged once the poll enters the queue, and the next T1 starts at
its radio completion. A local queue failure outside the airtime
hold retains the bounded admission policy.

Relay segments with retained ingress data wait for an additional pool
entry in a 16-bit set. Successful grants advance a round-robin cursor.
A waiting relay with a usable window has priority over opportunistic
host requests for additional entries. A refused host write has no
retained data, so it leaves no waiter. The guaranteed first entries
bypass the wait order. Release and loss of forwarding eligibility
remove waiting segments.
