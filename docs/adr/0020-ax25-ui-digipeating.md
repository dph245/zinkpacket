# ADR 0020 · Explicit AX.25 UI digipeating

Each radio using the shared Dispatcher can save a local digipeater callsign
and SSID in `prefs.json`. An empty setting disables digipeating.
Companion, Repeater and Room Server expose the local CLI setting.
Forwarders configure each radio independently.

After a successful AX.25 decode, the Dispatcher checks UI frames for the
first VIA address whose H bit is clear. Only an exact callsign and SSID match
can repeat the frame. The Dispatcher marks H in the queued copy and
recalculates the FCS over its original wire bytes. The local AX.25 owner
receives the original frame through the existing ingress callback.

The repeated frame uses the same packet pool, transmit size limit, queue,
CAD and airtime budget as local AX.25 traffic. Connected-mode frames and
alias expansion are outside this feature. The raw standalone KISS modem
has its own path and continues to leave digipeating to its host.
[AX.25 2.2, §§ 3.12.4–3.12.5](https://files.tapr.org/tech_docs/AX25/AX25.2.2.pdf)

[ADR 0021](0021-ax25-connected-digipeating.md) extends the same rule to connected traffic.
