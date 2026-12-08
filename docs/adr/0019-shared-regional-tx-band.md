# ADR 0019 · Shared regional TX band

The original AX.25 TX path required a channel inside a fixed SRD band.
ZInkPacket needs to operate across the frequencies its boards support.

The local CLI can set one TX interval per radio with two band edges in Hz
and an airtime limit in permille. The optional interval is off on existing
and factory settings. It is stored in `prefs.json` with the other local
radio settings. Forwarders store the setting independently for each radio.

The Dispatcher uses the same check for MeshCore and AX.25 at transmission.
The entire channel must fit, including half the active LoRa modem bandwidth
rounded up on each side. The adapter uses the same bandwidth mapping as
the modem configuration. The check covers temporary presets and frames
queued before a retune. RX continues normally.

With a TX interval configured, the shared airtime ledger uses the lower
of the base duty setting and the configured cap. A frame needs enough
credit for its estimated airtime. The post-TX interval uses the same duty
setting and rounds the estimate up to the next millisecond. An accepted
transmit with a missing completion event is charged and paced as well.
Management traffic uses the same admission rule and CAD ceiling is inactive.
With the interval off, the existing ZInkCore airtime settings apply.

The operator supplies the locally applicable frequency, channel bandwidth,
power and duty settings. Each radio's existing hardware constraints and
radio configuration still apply.
