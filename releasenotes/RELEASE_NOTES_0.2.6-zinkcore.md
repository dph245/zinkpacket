# ZInkCore 0.2.6

## ThinkNode M1 Companion

- Proportional Noto Sans SemiCondensed Bold is used across the on-device
  pages. Compact pages center their content below the header. Direct
  messages start at a fixed left-aligned position under the header.
- Direct messages and Nearby repeater names display supported GNU Unifont
  emoji inline. The font includes 1,391 standalone emoji from GNU Unifont
  17.0.04, including ☕ and 🫎. Unsupported emoji and composed forms such
  as flags are skipped. Message wrapping and name clipping use pixel
  widths and keep each emoji together.
- Nearby keeps the header and repeater rows at fixed positions. The
  heading follows the selected sort with `TIME`, `SNR (dB)`, `RSSI (dB)`
  or `KM`. Only the active measurement is displayed in each row.

## Firmware downloads

| Board | Roles | Files per role |
| --- | --- | --- |
| ThinkNode M1 | Companion and Repeater | UF2 and DFU ZIP |
| SenseCAP T1000-E | Companion and Repeater | UF2 and DFU ZIP |
| Heltec WiFi LoRa 32 V3 | Companion and Repeater | MCUboot full image (`-merged.bin`) and app update (`-update.bin`) |

The M1 downloads are accompanied by a `LICENSES.txt` file for the fonts
and Unicode data. Keep it with the firmware when redistributing the
images. The release also includes SHA-256 checksums for the attachments.

## ZInkPacket Heltec V3 Hybrid

The separate Heltec V3 Hybrid image adds two independent MQTT broker slots to a MeshCore
repeater with AX.25 transparent and intelligent digipeating. The node reports packet and status
messages on the OnAir-compatible observer topics. The CP2102 port starts in the local CLI for
MeshCore identity, radio, Wi-Fi and both brokers. MeshCore Remote Admin also supports MQTT status
and configuration of Wi-Fi and both brokers. `start ax25` hands the port to KISS or WA8DED.
Press RST or power-cycle the board to restore the USB-UART CLI without a network connection.
See the [profile guide](../docs/HELTEC_V3_HYBRID.md).
