# ADR 0023 · Segmented AX.25 digipeating

## Context

An explicit-path AX.25 relay can end setup retries at the hop that lost
the reply. This requires a separate link instance on either side of the
relay and a way to identify each segment in the original address chain.

## Decision

Keep transparent digipeating as the boot mode. A Companion with the
AX.25 link capability can select intelligent mode for one modulo-8
path. A command SABM with a contiguous H prefix can start a pair when
the configured callsign and SSID are the next unmarked VIA address.

Use the original destination as the upstream link's local address and
the original source as the downstream link's local address. Match
subsequent frames by both endpoints, the complete directed VIA list
and its H prefix. When sending, use that list forward or in reverse
and mark it through the relay. The existing codec computes the FCS.

Start downstream setup after successful on-air completion of the
upstream UA. Give each segment its own existing link state and
Dispatcher completion slot. T1 starts at actual command TX completion.
If either segment closes, release the other with DISC. During this
increment both segments advertise RNR with V(R) held at zero.

## Consequences

The pair is statically allocated independently of the four local
endpoint contexts. UI traffic and other paths can still use transparent
digipeating. Both modes use the existing packet pool, CAD and airtime
accounting. The mode is a runtime setting and returns to transparent
after restart.

## Sprint 16 amendment

Start forwarding after both segments are up. The ingress link owns
one receive mailbox and advances V(R) only after copying the PID and
information into it. The egress link has one outstanding I frame with
its own sequence number. Transfer ownership from the mailbox only
after the egress link accepts the frame. It keeps the copy until its
own peer acknowledges it. Reuse the two buffers per direction from
the existing link state machines.

A mailbox that stays full advertises RNR at the current V(R). Releasing
the mailbox clears busy with RR. A duplicate cannot reenter the mailbox.
The input envelope must fit the shared radio TX limit including the
full VIA chain, PID and FCS. The mailbox is volatile and follows its
link session. A link-layer acknowledgment confirms acceptance by the
adjacent segment.

## Sprint 17 amendment

A data-phase timeout or terminal radio failure releases the pair. Keep
the failed segment's route long enough to attempt DISC on that segment
as well as on the healthy one. Release the data buffers when closing
starts. Each segment independently uses the normal DISC poll, UA or
DM, and T1/N2 rules. A temporarily full shared TX queue can delay
admission of either DISC by at most T1. The path is available for a new
SABM once both release operations have completed or timed out.

## Sprint 19 amendment

Allocate four static relay pairs independently of the four local
endpoint links. Look up an active pair before opening a new one.
Match both endpoint callsigns including SSID and the full directed
VIA list. One address pair owns one path at a time. Refuse a fifth
pair or a competing path for the same endpoints with a reversed
DM, preserving Final. The one refusal slot is shared among rejected
requests and expires with the reply window.

Each segment has independent tracked and response TX slots. A
queued supervisory response follows the shared radio schedule.
Reply slots are cleared when a pair retires or its slot is reused.
Relay admission leaves four packets available in the shared pool.
The additional relay tracking is built with the AX.25 Link capability.

## Reset of an active pair

A repeated setup command from the initiating station before any transfer
keeps the existing setup on the opposite segment. After transfer, a SABM for a drained pair
starts both sequence spaces again. The relay confirms the requesting
segment, then sends SABM to the opposite station. Both segments hold
data reception until the new setup completes. A failed rebuild also
attempts DISC toward the station that may still hold the old link.

If the pair still owns accepted payload, the relay refuses the reset
with DM on the requesting segment and releases the other with DISC.
This explicitly terminates the affected pair before reuse. An I frame
which is still pending could already have reached its destination
without an acknowledgement, so the relay does not replay it in a new
session. Pending supervisory replies from the old session are cleared.

## Shared radio holds and segment inactivity

An intelligent SABM answer uses a maximum of `(N2 + 1) × T1`
from receipt of the first matching SABM. A repeat with the same P/F
keeps the existing queue entry. A change of P/F can replace an unsent
entry within the original deadline. The Dispatcher checks airtime and
the remaining deadline before TX. Local endpoints use the same setup
window. DISC answers keep their existing T1 window.

When both segments are established, each uses its own T3 timer and
the link enquiry and recovery defined in [ADR 0018](0018-ax25-data-window.md).
The relay shares the configured T3 interval across its segments.
The existing `ax25.digi.idle` command sets that interval in seconds or
turns off idle enquiries. The boot default is ten minutes. A valid Final
keeps the responding segment up. A terminal failure sends the pair
through the existing release path for both segments.

## Sprint 24 amendment

`ax25.digi.maxframe` sets the transmit window to 1–7 while all pairs are
down. Each segment acknowledges, buffers and retransmits independently.
The receive mailbox stays bounded to one frame per segment and advertises
RNR while that frame is waiting for space in the egress window.
[ADR 0018](0018-ax25-data-window.md)

## Sprint 27 amendment

The intelligent bank supports eight relay pairs in addition to the
eight local links. Each relay segment has a dedicated Dispatcher
slot for a tracked transmission and one for supervisory replies.
The refusal slot handles a ninth pair. Radio packet-pool size,
relay admission reserve and airtime scheduling are unchanged.

## Sprint 29 amendment

For DISC from an established peer, continue forwarding its accepted
data in the same session. Answer UA locally and preserve any accepted
input mailbox through that release. Retain the output window until
the following segment acknowledges it, then send DISC there. Hold
reverse reception while draining. If the remaining segment fails or
the drain reaches `(N2 + 1) × T1` from the first DISC, fall through to
pair release and discard any undeliverable data. This bounds ownership
even when the next station answers every T1 enquiry with RNR.
