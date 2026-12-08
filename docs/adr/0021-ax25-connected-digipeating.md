# ADR 0021 · Transparent AX.25 connected-mode digipeating

The configured digipeater applies the Sprint 12 rule to valid AX.25 I, S
and U frames. It changes the H bit of the first matching unused VIA
address and updates the FCS. It preserves the wire bytes that carry the
control, Poll/Final, sequence numbers and payload. The same incoming
unmarked frame can be repeated again when a peer retransmits it.
The existing queue, CAD, airtime budget and TX size limit apply.

The transparent transport accepts the basic AX.25 framing and can
validate extended I/S framing when the basic decode fails. The relay
does not keep a link state or interpret a sequence number to choose
whether to forward. P/F and all other link decisions remain with the
endpoints.

The firmware endpoint uses modulo 8. Its local connect command and the
WA8DED `C` command can carry an explicit outbound VIA list. An endpoint
consumes only a path with every H bit set, and an active connection
accepts the corresponding reverse path from the same peer. An inbound
SABM stores the reverse path for outgoing replies, with the H bits
clear. The route remains local to that one link.
[AX.25 2.2, §§ 3.12.4–3.12.5 and 4.2.1](https://files.tapr.org/tech_docs/AX25/AX25.2.2.pdf)
