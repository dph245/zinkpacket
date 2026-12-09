# ADR 0022 · Four AX.25 link contexts

## Context

The firmware endpoint handles multiple peers on the same LoRa radio.
Each peer can have a different acknowledgement, receive buffer or
disconnect in progress while the radio sends a different link's frame.

## Decision

Keep four static instances of the existing modulo-8 state machine on the
mesh thread. They share the firmware station callsign. A live link owns
its remote callsign and SSID. It still validates its own VIA route. A new
incoming SABM uses the first free slot. A station at capacity replies with
DM without allocating another link context.

Each slot holds its own I-frame transmit window, one receive mailbox, sequence numbers,
flow control and T1/T2 state. The Dispatcher tracks a packet and a
completion callback per slot. CAD, the transmit pool and airtime
accounting remain shared. The mesh event timer is armed to the earliest
deadline across the slots, and each state machine handles its own expiry.

WA8DED channels 1–4 and the optional CLI channel number identify the
same slots. WA8DED link notifications use one bounded status queue per
channel. Transparent KISS owns AX.25 by default at boot. An ownership change
requires all link slots down and an idle AX.25 transmit path.

WA8DED channel 0 has a separate, bounded monitor FIFO. The Dispatcher
reports decoded RX and confirmed TX independently of frame ownership.
The adapter copies the data and drops new monitor observations when its
FIFO is full. A header that advertises a payload keeps its entry until
the host polls that payload. Monitoring shares neither the packet pool
nor the receive mailbox of a connected channel.

Extended channel 255 reports pending queues for channels 0 through 4
without reserving a link or consuming any queued record. `@B` reads
the shared packet pool in legacy 32-byte units. The optional connect
text uses an existing I-frame window after an incoming UA completes.

## Consequences

The endpoint needs no heap for its data path. A busy peer can occupy its
own buffer while another link continues. Transparent digipeating uses
the existing Dispatcher path and consumes no link context.

## Sprint 27 amendment

The local bank supports eight links. The first free slot accepts an
incoming connection and the ninth peer receives DM. WA8DED uses
channels 1–8 for links and channel 0 for monitoring. The extended poll
on channel 255 reports queues in that same range.
