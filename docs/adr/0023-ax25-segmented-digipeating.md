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
