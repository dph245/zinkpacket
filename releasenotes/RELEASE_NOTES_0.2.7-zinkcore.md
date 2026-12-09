# ZInkCore 0.2.7

## ZephCore 1.19.0 base

- Companions keep acknowledged routes and can recover a lost direct-message
  ACK by flood after a repeat. Repeater queues prioritize due flooded ACKs
  and path replies. The Companion protocol gives a flooded message more time
  to be acknowledged.
- Companion command replies prioritize the transport that sent the request.
- The SX1262 receiver workaround is enabled by default on native SX1262
  builds, including ThinkNode M1.
- Repeater and room server ACL fixes, and a new read-only repeater password.
  The nRF52 `start ota` command supports the GDFU bootloader when present.

See the [ZephCore 1.19.0 release notes](RELEASE_NOTES_1.19.0-zephcore.md).

## Companion

- Set `msg.alerts` from the local CLI to `dm` for direct messages only or
  `all` for direct and channel messages. The setting controls the buzzer
  and LED message reminder while the app is disconnected. It also works
  on the displayless SenseCAP T1000-E.
- ZInkPacket Heltec KISS profiles can establish and release up to eight
  simultaneous modulo-8 AX.25 links from the local Companion CLI. Transparent KISS is
  the default at boot. [Commands and test results](../docs/ZINKPACKET_SPRINT_8.md)
- The ZInkPacket AX.25 link can send and receive binary data from the
  local CLI with RR/RNR/REJ flow control.
  [Commands and hardware results](../docs/ZINKPACKET_SPRINT_9.md)
- The ZInkPacket Heltec BLE profile can switch the USB-UART between
  transparent KISS and eight-channel WA8DED. The Companion is available
  over BLE. [WA8DED commands and XPacket setup](../docs/ZINKPACKET_SPRINT_10.md)
  WA8DED applies XPacket's post-connect MAXFRAME request to the selected link.
  The first WA8DED `D` drains accepted host data before disconnecting.
  A second `D` during the drain forces the disconnect.
  Incoming data remain available through `G` after local or remote DISC
  until the channel starts a new link.
  `M UISC` enables the WA8DED monitor. Channel 0 shows AX.25 receive and
  transmit frames, including VIA paths, sequence numbers and payloads.
  [Sprint 21](../docs/ZINKPACKET_SPRINT_21.md)
  WA8DED supports connect text through `U`, the extended pending-channel
  poll on channel 255 and free packet-pool reporting through `@B`.
  [Sprint 22](../docs/ZINKPACKET_SPRINT_22.md)

- AX.25 waits for on-air UA completion before reporting an incoming
  connection. The reply deadline only cancels queued UA frames. Stations
  recover from late setup UA frames with DM. WA8DED reports status 13
  if local receive backpressure and an open REJ coincide.

## Radio

- ZInkPacket Companion AX.25 profiles can select intelligent digipeating
  with `set ax25.digi.mode intelligent`. Up to eight segmented link
  pairs can carry I frames in both directions. Each pair has its own
  flow control and disconnects independently. Additional connects are
  refused at capacity. Transparent digipeating is the boot default.
  A terminal data error releases both segments of the affected pair and
  frees their buffers. [Sprint 19](../docs/ZINKPACKET_SPRINT_19.md)
  A reset with buffered data is refused and both segments close. A reset
  after delivery rebuilds both segments. [Review-Fix A](../docs/ZINKPACKET_REVIEW_FIX_A.md)
  Setup replies can wait through shared radio pauses within the AX.25
  retry window. [Review-Fix B](../docs/ZINKPACKET_REVIEW_FIX_B.md)
  AX.25 T3 keeps responsive idle endpoints and intelligent relay segments
  connected. Set endpoint T3 with WA8DED `@T3` and relay T3 with
  `ax25.digi.idle`. Unanswered polls enter T1/N2 recovery.
  [Sprint 23](../docs/ZINKPACKET_SPRINT_23.md)

- AX.25 transmit windows support 1–7 I frames per link segment with
  cumulative acknowledgements. WA8DED `O` configures endpoint channels
  and `ax25.digi.maxframe` configures intelligent relay segments.
  The boot default is 1. [Sprint 24](../docs/ZINKPACKET_SPRINT_24.md)

- AX.25 shares a dedicated pool of 48 TX entries across endpoint and
  relay segments. Each segment has one guaranteed entry. The remaining
  entries are shared under each link's MAXFRAME limit.
  [Sprint 27](../docs/ZINKPACKET_SPRINT_27.md)

- Intelligent AX.25 relays acknowledge incoming DISC locally and finish
  sending already accepted data before releasing the next segment.
  Explicit VIA paths can combine intelligent and transparent relays.
  [Sprint 29](../docs/ZINKPACKET_SPRINT_29.md)

- Endpoints and intelligent relays report RTT, acknowledged I frames
  and retransmissions per segment. Data T1 and MAXFRAME adaptation
  can be enabled independently. Both are off at boot.
  [Sprint 30](../docs/ZINKPACKET_SPRINT_30.md)

- Accepted AX.25 I frames survive local queue pressure during airtime
  holds. Additional TX entries rotate among waiting intelligent relay
  segments. [Review fixes](../docs/ZINKPACKET_REVIEW_FIX_21_30.md)

- `set radio.txband` configures one regional TX band and airtime limit per
  radio for MeshCore and AX.25. AX.25 is available on radio presets supported
  by the hardware. The optional TX band is off by default.
- `set ax25.digi CALL[-SSID]` optionally enables AX.25 I/S/U digipeating for
  the first unused address of an explicit VIA path. Repeats share
  the existing CAD and airtime budget. The default is off.
- The modulo-8 link and WA8DED host mode accept explicit VIA callsigns
  on connect and use the reversed path for incoming connections.
