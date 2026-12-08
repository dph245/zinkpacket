#!/usr/bin/env python3
"""Add Sprint 18 instrumentation to an isolated zephcore source copy."""
import argparse
from pathlib import Path


def insert_once(text, anchor, replacement):
    if text.count(anchor) != 1:
        raise ValueError(f"Expected one anchor: {anchor!r}")
    return text.replace(anchor, replacement, 1)


def instrument(source):
    dispatcher = source / "src/Dispatcher.cpp"
    companion = source / "src/main_companion.cpp"
    dispatcher_text = dispatcher.read_text()
    companion_text = companion.read_text()
    if "ax25BenchReport" in dispatcher_text or "ax25BenchReport" in companion_text:
        raise ValueError("Source copy already contains benchmark instrumentation")

    loop = "void Dispatcher::loop() {"
    dispatcher_text = insert_once(dispatcher_text, loop, """namespace {
struct Ax25BenchCounters {
  unsigned data, repeated, control, polls, sabm, disc, ua, air, dropped;
  uint8_t seen[2];
};
Ax25BenchCounters bench;
unsigned bench_remaining;
bool bench_marked;
char bench_kind;

int ax25BenchDirection(const ax25_frame &frame) {
  if (frame.address_count != 3 || frame.addresses[2].callsign_length != 5 ||
      frame.addresses[2].ssid != 7 || memcmp(frame.addresses[2].callsign, "ZP18R", 5)) return -1;
  for (int direction = 0; direction < 2; ++direction) {
    const auto &src = frame.addresses[1];
    const auto &dst = frame.addresses[0];
    const char *src_call = direction == 0 ? "ZP10A" : "ZP10B";
    const char *dst_call = direction == 0 ? "ZP10B" : "ZP10A";
    if (src.callsign_length == 5 && dst.callsign_length == 5 && src.ssid == direction + 1 &&
        dst.ssid == 2 - direction && !memcmp(src.callsign, src_call, 5) &&
        !memcmp(dst.callsign, dst_call, 5)) return direction;
  }
  return -1;
}

bool ax25BenchDrop(const ax25_frame &frame) {
  if (!bench_remaining || frame.address_count != 3 || frame.addresses[2].address_flag != bench_marked)
    return false;
  const int direction = ax25BenchDirection(frame);
  const auto &control = frame.control;
  const bool data = bench_kind == 'i' && direction == 0 && control.type == AX25_I;
  const bool ack = bench_kind == 'r' && direction == 1 && control.type == AX25_RR &&
      !frame.addresses[0].address_flag && control.receive_sequence == 1;
  if (!data && !ack) return false;
  --bench_remaining;
  ++bench.dropped;
  return true;
}

void ax25BenchTxDone(const Packet &packet, unsigned air) {
  ax25_frame frame;
  if (ax25_decode(packet.payload, packet.payload_len, &frame) != AX25_OK) return;
  const int direction = ax25BenchDirection(frame);
  if (direction < 0) return;
  bench.air += air;
  const auto &control = frame.control;
  if (control.type == AX25_I) {
    ++bench.data;
    const unsigned bit = 1U << control.send_sequence;
    if (bench.seen[direction] & bit) ++bench.repeated;
    bench.seen[direction] |= bit;
    return;
  }
  ++bench.control;
  if ((control.type == AX25_RR || control.type == AX25_RNR || control.type == AX25_REJ) &&
      frame.addresses[0].address_flag && control.poll_final) ++bench.polls;
  if (control.type == AX25_SABM) ++bench.sabm;
  if (control.type == AX25_DISC) ++bench.disc;
  if (control.type == AX25_UA) ++bench.ua;
}
}

void ax25BenchReset() {
  bench = {};
  bench_remaining = 0;
}
void ax25BenchArm(char kind, bool marked, unsigned count) {
  bench_kind = kind;
  bench_marked = marked;
  bench_remaining = count;
}
void ax25BenchReport(char *reply, size_t length, unsigned total, bool idle, bool buffered) {
  snprintf(reply, length,
           "i=%u rep=%u c=%u poll=%u sabm=%u ua=%u disc=%u air=%u total=%u drop=%u left=%u idle=%u buf=%u",
           bench.data, bench.repeated, bench.control, bench.polls, bench.sabm, bench.ua,
           bench.disc, bench.air, total, bench.dropped, bench_remaining, (unsigned)idle, (unsigned)buffered);
}

""" + loop)
    dispatcher_text = insert_once(dispatcher_text, "        n_sent_ax25++;",
                                  "        n_sent_ax25++;\n        ax25BenchTxDone(*outbound, outbound_airtime);")
    dispatcher_text = insert_once(dispatcher_text, "    const bool segmented = ax25_digi_rx",
                                  "    if (!extended && ax25BenchDrop(frame)) return true;\n"
                                  "    const bool segmented = ax25_digi_rx")

    handler = "static bool ax25_link_cli(const char *line, char *reply)\n{"
    companion_text = insert_once(companion_text, handler, """namespace mesh {
void ax25BenchReset();
void ax25BenchArm(char kind, bool marked, unsigned count);
void ax25BenchReport(char *reply, size_t length, unsigned total, bool idle, bool buffered);
}

""" + handler + """
	if (strcmp(line, "get ax25.bench") == 0) {
		const auto now = k_uptime_get_32();
		const bool idle = companion_mesh.ax25TxIdle() &&
			ax25_links.nextWake(now) == Ax25Link::NoWake &&
			ax25_digi.nextWake(now) == Ax25Link::NoWake;
		const bool buffered = ax25_digi.up().hasRxData() || ax25_digi.up().dataPending() ||
			ax25_digi.down().hasRxData() || ax25_digi.down().dataPending();
		mesh::ax25BenchReport(reply, CLI_REPLY_SIZE, companion_mesh.getTotalAirTime(), idle, buffered);
		return true;
	}
	if (strcmp(line, "reset ax25.bench") == 0) {
		mesh::ax25BenchReset();
		strcpy(reply, "OK");
		return true;
	}
	if (strncmp(line, "set ax25.bench ", 15) == 0) {
		char kind, tail;
		unsigned marked, count;
		if (sscanf(line + 15, "%c %u %u%c", &kind, &marked, &count, &tail) != 3 ||
		    (kind != 'i' && kind != 'r') || marked > 1 || count > 2) {
			strcpy(reply, "Error: bad benchmark filter");
		} else {
			mesh::ax25BenchArm(kind, marked != 0, count);
			strcpy(reply, "OK");
		}
		return true;
	}
""")
    dispatcher.write_text(dispatcher_text)
    companion.write_text(companion_text)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path, help="isolated copy of the zephcore source directory")
    instrument(parser.parse_args().source)
