<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="img/kite-network-logo-thick-bright.svg">
    <img src="img/kite-network-logo-thick-dark.svg" alt="Kite network logo" width="140">
  </picture>
</p>

<h1 align="center">ZInkCore</h1>

<p align="center"><b>MeshCore on Zephyr with a ThinkNode M1 e-paper interface.</b></p>

<p align="center">
  <a href="docs/THINKNODE_M1_EINK.md">ThinkNode M1</a> ·
  <a href="docs/supported_boards.md">Boards</a> ·
  <a href="docs/CLI_commands.md">CLI</a> ·
  <a href="docs/DESIGN.md">Design</a> ·
  <a href="releasenotes/">Release notes</a>
</p>

---

ZInkCore is based on [ZephCore 1.19.0](https://github.com/liquidraver/ZephCore),
a [Zephyr RTOS](https://zephyrproject.org/) implementation of the
[MeshCore](https://github.com/meshcore-dev/MeshCore/) LoRa mesh protocol.
On the ThinkNode M1 Companion, ZInkCore adds an e-paper Status home, a passive
Nearby repeater list, and a reader that opens incoming direct messages
with their reception date, time and supported emoji.
It works with MeshCore apps and nodes. The default firmware is ZInkCore
for MeshCore. The optional ZInkPacket profiles enable AX.25 from the same
source tree. See the [build profiles](docs/ARCHITECTURE.md#45-dispatcher-scheduling).

## Get it on your device

Build the ThinkNode M1 image with `west build -b thinknode_m1 zephcore --pristine`
or use the UF2 for your board and role. Copy it to the M1 bootloader drive.
The [M1 e-paper guide](docs/THINKNODE_M1_EINK.md) covers the controls.
The [build and flashing guide](docs/BUILDING.md) explains the formats for other boards.

See the [0.2.7 release notes](releasenotes/RELEASE_NOTES_0.2.7-zinkcore.md) for changes
and the [project status](PROJECT_STATUS.md) for the local builds and validation.

The [ZephCore web flasher](https://zephcore.meshcore.dev) distributes the
upstream firmware.

> [!WARNING]
> Coming from stock MeshCore (or going back)? On nRF52 the bootloader stays the same, so there is nothing
> extra to flash. But settings do not carry over between the two firmwares in either direction: expect to
> set the node up again.

Then pair with the MeshCore app as usual (default BLE PIN `123456`). Not sure your board is covered? Check
the [supported boards list](docs/supported_boards.md).

## What a node can be

| Role | What it does | How you talk to it |
|---|---|---|
| **Companion** | Your personal node: contacts, channels, offline message queue | MeshCore app over BLE or USB (WiFi on some ESP32 boards) |
| **Repeater** | Relays packets for everyone else | [Text CLI](docs/CLI_commands.md) over USB, or remote admin over the mesh |
| **Room server** | A shared message board that keeps posts for clients who were away | Same CLI as the repeater; users log in from the app |
| **Forwarder** | One node on two radios that joins two networks with different radio settings, by rules you set; never repeats ([FORWARDER.md](docs/FORWARDER.md)) | Same CLI as the repeater, with per-radio suffixes |
| **Observer** | Listens only and publishes what it hears to MQTT over WiFi (ESP32) | [Its own small CLI](docs/CLI_commands.md#observer-zinkcore-only) over USB |
| **KISS modem** | Raw LoRa packets for a host program (KISS TNC, as upstream's `kiss_modem`) | [KISS protocol](docs/kiss_modem_protocol.md) over USB |

One role per firmware image; you choose it when you flash.

## What you get on top of stock MeshCore

All of this is local behaviour. Nothing here changes the wire protocol, so mixed meshes work fine.

- **Self-tuning retransmit timing.** Repeaters measure how crowded their neighbourhood is and space their
  retransmits to match, instead of using fixed `txdelay` values. ([ADR 0007](docs/adr/0007-adaptive-contention-window.md))
- **Adaptive listen-before-talk.** Channel-activity detection calibrates itself to the local noise.
  ([ADAPTIVE_CAD.md](docs/ADAPTIVE_CAD.md))
- **Optional RX duty cycle.** The radio chip itself naps between preamble checks to cut receive current,
  on radios that support it. ([ADR 0006](docs/adr/0006-sx126x-rx-duty-cycle-and-busy-gating.md))
- **Mesh time sync.** Nodes without GPS can agree on the time. Off by default.
  ([MESHTIMESYNC.md](docs/MESHTIMESYNC.md))
- **An observer role.** A listen-only node that publishes everything it hears to MQTT over WiFi (ESP32).
- **MQTT uplink on a repeater.** An ESP32 repeater can report what it hears to MQTT over WiFi while it
  keeps repeating.
- **LEDs you control.** Turn them all off with `set leds off`, or choose what each one shows: blink on
  transmit, on receive or both, and a heartbeat that can signal unread messages. The receive blink tells
  you at a glance whether a repeater is hearing anything.
- **Off-grid mode from the device.** A companion can relay for a group of handhelds out of reach of any
  repeater. Switch it on from the display or the CLI and the node moves to the off-grid frequency of its
  band and back by itself. ([OFFGRID.md](docs/OFFGRID.md))
- **2.4 GHz on LR2021 boards.** Set a 2.4 GHz frequency and the radio switches to its high-band path on
  its own.
- **Runs on Linux too.** The same code runs as a normal process on a Raspberry Pi or Femtofox with a real
  SX1262 attached. ([LINUX_NATIVE.md](docs/LINUX_NATIVE.md))

## Hardware

<!-- Generated by `python zephcore/scripts/board_manifest.py docs`; edit the board manifests, not this table. -->
<!-- boards:summary -->
| Platform | Boards | With published firmware |
|---|---|---|
| nRF52840 | 22 | 21 |
| ESP32 family | 16 | 14 |
| nRF54L | 4 | 3 |
| EFR32MG24 | 1 | 1 |
| STM32WL | 1 | 1 |
| Native Linux (presets) | 3 | 3 |
<!-- /boards -->

RAK4631, SenseCAP T1000-E, Wio Tracker L1, Heltec T114 and V3/V4, XIAO ESP32-S3, nRF54L15 and MG24, Seeed
LoRa-E5, Femtofox, Raspberry Pi with a RAK6421 HAT, and more. The full list with exact build strings is in
[docs/supported_boards.md](docs/supported_boards.md). Want to add one? See the
[board porting guide](zephcore/boards/example_board/README.md).

## Build it yourself

The quickest start is the [dev container](.devcontainer/README.md): open the repo in VS Code and choose
**Reopen in Container**. Otherwise install the
[Zephyr SDK and west](https://docs.zephyrproject.org/latest/develop/getting_started/index.html), then:

```bash
# once
west init -l zephcore
west update

# a companion, then a repeater
west build -b wio_tracker_l1 zephcore --pristine
west build -b rak4631 zephcore --pristine -- -DEXTRA_CONF_FILE="boards/common/repeater.conf"

west flash
```

Roles and extras are config fragments in `zephcore/boards/common/`, added through `EXTRA_CONF_FILE`
(separate several with `;`):

| Fragment | Gives you |
|---|---|
| *(none)* | Companion |
| `repeater.conf` | Repeater |
| `room_server.conf` | Room server |
| `observer.conf` | Observer (ESP32) |
| `kiss_modem.conf` | KISS modem |
| `debug.conf` | Logging and asserts |
| `packet_logging.conf` | One clean RAW/RX/TX line per packet, nothing else |

Every other variant, flashing per platform (ESP32 blobs and `--sysbuild`, nRF54L, MG24) and the Kconfig
options are in [docs/BUILDING.md](docs/BUILDING.md).

## For Zephyr people

ZInkCore uses the west workspace layout inherited from ZephCore:

- **Zephyr is pinned to a `main` commit**, bumped deliberately. ([ADR 0005](docs/adr/0005-zephyr-main-pin.md))
- **A small patch set** in `zephcore/patches/zephyr` is applied at configure time and fails the build
  loudly if it stops applying. One patch owns each upstream file. If you maintain one of those files,
  that directory is the list of things we would love to see fixed upstream.
- **Radios**: the in-tree SX126x and SX127x drivers, plus out-of-tree LR11xx and LR20xx drivers, behind
  one adapter.
- **Boards are devicetree and Kconfig only.** A board directory declares hardware, never role policy;
  config is layered from `prj.conf` down to `board.conf`.
- **ESP32**: simple boot for companions, MCUboot with sysbuild where WiFi OTA is involved
  ([ADR 0001](docs/adr/0001-esp32-boot-and-flash-layout.md)); native USB on S3 companions
  ([ADR 0002](docs/adr/0002-esp32s3-native-usb-companion.md)).
- **Tests**: the mesh core builds and runs on the host under ASan and UBSan in CI.

## Documentation

| | |
|---|---|
| [DESIGN.md](docs/DESIGN.md) | The system view: roles, layers, rules |
| [ARCHITECTURE.md](docs/ARCHITECTURE.md) | Component reference |
| [adr/](docs/adr/) | Decisions and why they were made |
| [BUILDING.md](docs/BUILDING.md) | Every build variant, platform notes, Kconfig options |
| [CLI_commands.md](docs/CLI_commands.md) | Every CLI command |
| [OFFGRID.md](docs/OFFGRID.md) | Off-grid mode: a companion that relays, and the frequencies it runs on |
| [FORWARDER.md](docs/FORWARDER.md) | The forwarder role: two radios, one node, and the `fwd` rules |
| [supported_boards.md](docs/supported_boards.md) | Boards and build strings |
| [LINUX_NATIVE.md](docs/LINUX_NATIVE.md) | Running on a Pi or Femtofox |
| [releasenotes/](releasenotes/) | What changed in each release |

## Who wrote this?

ZInkCore builds on the work of the [ZephCore contributors](https://github.com/liquidraver/ZephCore)
and the [MeshCore project](https://github.com/meshcore-dev/MeshCore/).
The architecture guide and ADRs describe inherited decisions and changes
in this repository.

[![TWONKS: AI Design Logic](img/twonks-ai-design.jpg)](https://www.twonks.co.uk/)

*Comic by [TWONKS](https://www.twonks.co.uk/). Borrowed with love; go read the rest.*

## License

MIT, same as upstream MeshCore; see [LICENSE](LICENSE), which also lists the vendored pieces (Monocypher,
Zephyr patches). Logo by [recrof](https://github.com/recrof), [WTFPL](https://en.wikipedia.org/wiki/WTFPL).
