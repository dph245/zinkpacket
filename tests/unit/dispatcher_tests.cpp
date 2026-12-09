#include "dispatcher_fixture.h"
#include <mesh/LbtBackoff.h>
#include <app/Ax25Digi.h>
#include <zephpacket/ax25.h>
#include <zephyr/sys/printk.h>
#include <cstring>
#include <set>
using namespace test_support;

TEST(dispatch_send, "UNIT-DISPATCH-001", "Immediate wake delayed dispatch and exactly-once completion") {
    Fixture f; f.begin();
    f.dispatcher.sendPacket(f.packet(), 2, 20);
    CHECK(f.dispatcher.wakes == std::vector<uint32_t>({20}));
    f.clock.now = 119; f.dispatcher.loop(); CHECK(f.radio.attempts == 0);
    f.clock.now = 120; f.dispatcher.loop();
    CHECK(f.radio.sent == std::vector<std::vector<uint8_t>>({{9, 0, 0xAA}}));
    CHECK(f.pool.getFreeCount() == 31 && f.dispatcher.getNumSentFlood() == 0);
    f.complete(); f.dispatcher.loop();
    CHECK(f.radio.finished == 1 && f.pool.getFreeCount() == 32);
    CHECK(f.dispatcher.getNumSentFlood() == 1 && f.dispatcher.getTotalAirTime() == 100);
    f.dispatcher.sendPacket(f.packet(), 2, 0); CHECK(f.dispatcher.wakes.back() == 0);
    f.dispatcher.loop(); f.complete(); CHECK(f.pool.getFreeCount() == 32);
}
TEST(dispatch_timeout, "UNIT-DISPATCH-002", "TX timeout releases ownership and next send recovers") {
    Fixture f; f.begin(); f.dispatcher.sendPacket(f.packet(), 0); f.dispatcher.loop();
    f.clock.now = 400; f.dispatcher.loop(); CHECK(f.pool.getFreeCount() == 31);
    f.clock.now = 401; f.dispatcher.loop();  // expired, but the radio has not concluded: hold
    CHECK(f.dispatcher.failures == 0 && f.radio.finished == 0 && f.pool.getFreeCount() == 31);
    f.radio.active = false; f.dispatcher.loop();  // the radio's own TX watchdog gave up
    CHECK(f.dispatcher.failures == 1 && f.radio.finished == 1 && f.pool.getFreeCount() == 32);
    CHECK(f.dispatcher.getNumSentFlood() == 0 && f.dispatcher.getTotalAirTime() == 0);
    f.dispatcher.sendPacket(f.packet(), 0); f.dispatcher.loop(); f.complete();
    CHECK(f.dispatcher.getNumSentFlood() == 1 && f.pool.getFreeCount() == 32);
}
TEST(dispatch_refusal, "UNIT-DISPATCH-003", "Driver refusal preserves priority schedule and accounting") {
    Fixture f; f.begin(); f.radio.accept = false;
    auto p = f.packet(); f.dispatcher.sendPacket(p, 3); f.dispatcher.loop();
    // Re-queued due now; the retry (200) is held by next_tx_time, so the wait
    // for a reception end still sees a due packet.
    CHECK(f.pool.getOutboundByIdx(0) == p && f.pool.getOutboundSchedule(0) == 100);
    CHECK(f.pool.peekNextOutboundPriority(200) == 3);
    CHECK(f.dispatcher.getTotalAirTime() == 0 && f.dispatcher.getNumSentFlood() == 0);
    f.clock.now = 199; f.dispatcher.loop(); CHECK(f.radio.attempts == 1);
    f.radio.accept = true; f.clock.now = 200; f.dispatcher.loop(); f.complete();
    CHECK(f.radio.attempts == 2 && f.pool.getFreeCount() == 32);
}
TEST(dispatch_lbt, "UNIT-DISPATCH-004", "LBT starvation survives interleaved retry-gap wakes") {
    Fixture f; f.begin(); f.radio.accept = false;
    f.dispatcher.sendPacket(f.packet(), 1);
    for (unsigned now = 100; now <= 60200; now += 100) {
        f.clock.now = now; f.dispatcher.loop();
        f.clock.now = now + 50; f.dispatcher.loop(); // RX wake while nothing is due
    }
    CHECK((f.dispatcher.getErrFlags() & ERR_EVENT_CAD_TIMEOUT) != 0);
    CHECK(f.radio.relaxations == 1 && f.radio.recoveries == 0);
    CHECK(f.dispatcher.getNumSentFlood() == 0 && f.pool.getOutboundTotal() == 1);
    f.radio.accept = true; f.clock.now = 60300; f.dispatcher.loop(); f.complete();
    CHECK(f.pool.getFreeCount() == 32);
    f.radio.accept = false; f.dispatcher.sendPacket(f.packet(), 1); f.dispatcher.loop();
    CHECK(f.radio.relaxations == 1); // successful send ended the old streak
    f.radio.accept = true; f.clock.now += 100; f.dispatcher.loop(); f.complete();
}
TEST(dispatch_final_gate, "UNIT-DISPATCH-005", "Final RX gate requeues without driver call or lost priority") {
    Fixture f; f.begin(); f.radio.block_final_gate = true;
    auto p = f.packet(); f.dispatcher.sendPacket(p, 3); f.dispatcher.loop();
    CHECK(f.radio.attempts == 0 && f.pool.getOutboundByIdx(0) == p);
    CHECK(f.pool.peekNextOutboundPriority(200) == 3 && f.dispatcher.wakes.back() == 100);
    f.radio.block_final_gate = false; f.clock.now = 200; f.dispatcher.loop(); f.complete();
    CHECK(f.pool.getFreeCount() == 32);
}
TEST(dispatch_busy_recovery, "UNIT-DISPATCH-006", "Persistent RX busy recovers and resumes sending") {
    Fixture f; f.begin(); f.radio.receiving = true;
    f.dispatcher.sendPacket(f.packet(), 0);
    f.clock.now = 101; f.dispatcher.loop(); CHECK(f.radio.attempts == 0);
    f.clock.now = 4102; f.dispatcher.loop(); CHECK(f.radio.recoveries == 0);
    f.clock.now = 10102; f.dispatcher.loop();
    CHECK(f.radio.recoveries == 1 && f.radio.attempts == 1);
    CHECK((f.dispatcher.getErrFlags() & ERR_EVENT_CAD_TIMEOUT) != 0);
    f.complete(); CHECK(f.pool.getFreeCount() == 32);
}
TEST(dispatch_budget, "UNIT-DISPATCH-007", "Airtime budget gates and refills at the exact threshold") {
    Fixture f; f.begin(10); // 100ms initial budget, 50ms admission threshold
    f.dispatcher.sendPacket(f.packet(), 0); f.dispatcher.loop(); f.complete();
    f.dispatcher.sendPacket(f.packet(), 0); f.dispatcher.loop();
    CHECK(f.radio.attempts == 1 && f.dispatcher.wakes.back() == 501);
    f.clock.now = 599; f.dispatcher.loop(); CHECK(f.radio.attempts == 1);
    f.clock.now = 609; f.dispatcher.loop(); CHECK(f.radio.attempts == 2);
    f.complete(); CHECK(f.pool.getFreeCount() == 32);
}
TEST(dispatch_admin_budget, "UNIT-DISPATCH-008", "Due admin packet can transmit after budget depletion") {
    Fixture f; f.begin(10);
    f.dispatcher.sendPacket(f.packet(), 0); f.dispatcher.loop(); f.complete();
    f.dispatcher.sendPacket(f.packet(PAYLOAD_TYPE_REQ), 0, 10);
    f.dispatcher.loop(); CHECK(f.radio.attempts == 1);
    f.clock.now += 10; f.dispatcher.loop(); CHECK(f.radio.attempts == 2);
    f.complete(); CHECK(f.pool.getFreeCount() == 32);
}
TEST(dispatch_rx_drain, "UNIT-DISPATCH-009", "One wake drains RX ring rejects invalid packets and returns slots") {
    Fixture f; f.begin();
    f.radio.incoming = {{8}, {9, 0, 0xAA}, {0x49, 0, 0xAA}, {9, 0xC0, 0xAA}, {10, 0, 0xBB}};
    f.dispatcher.loop();
    CHECK(f.radio.incoming.empty() && f.dispatcher.received.size() == 2);
    CHECK(f.dispatcher.received[0]._snr == -9);
    CHECK(f.dispatcher.getNumRecvFlood() == 1 && f.dispatcher.getNumRecvDirect() == 1);
    CHECK(f.dispatcher.getReceiveAirTime() == 200 && f.pool.getFreeCount() == 32);
}
TEST(dispatch_rx_ownership, "UNIT-DISPATCH-010", "Manual hold and delayed retransmit retain correct ownership") {
    Fixture f; f.begin(); f.dispatcher.action = ACTION_MANUAL_HOLD;
    f.radio.incoming = {{9, 0, 0xAA}}; f.dispatcher.loop();
    CHECK(f.dispatcher.held.size() == 1 && f.pool.getFreeCount() == 31);
    f.dispatcher.releasePacket(f.dispatcher.held[0]); f.dispatcher.held.clear();
    f.dispatcher.action = ACTION_RETRANSMIT_DELAYED(3, 200);
    f.radio.incoming = {{9, 0, 0xBB}}; f.dispatcher.loop();
    CHECK(f.pool.getOutboundTotal() == 1 && f.radio.attempts == 0);
    CHECK(f.dispatcher.wakes.back() == 200 && f.pool.peekNextOutboundPriority(300) == 3);
    f.clock.now = 300; f.dispatcher.loop(); f.complete(); CHECK(f.pool.getFreeCount() == 32);
}
namespace {
const uint8_t ax25Ui[] = {
    0xb4, 0xa0, 0xa4, 0xb0, 0x40, 0x40, 0xe0, 0xb4, 0xa0, 0xa8, 0x8a, 0xa6, 0xa8, 0x61,
    0x03, 0xf0, 0x5a, 0x50, 0x52, 0x45, 0x46, 0x30, 0x37, 0x20, 0x41, 0x30, 0x31, 0xb1, 0xae,
};
}

TEST(dispatch_ax25_admin_budget, "UNIT-DISPATCH-AX25-006", "Only the due MeshCore admin packet bypasses an exhausted legacy budget") {
	Fixture f;
	f.begin(10);
	f.dispatcher.sendPacket(f.packet(), 0);
	f.dispatcher.loop();
	f.complete();
	CHECK(f.dispatcher.queueAx25(ax25Ui, sizeof(ax25Ui)));
	f.dispatcher.sendPacket(f.packet(PAYLOAD_TYPE_CONTROL, ROUTE_TYPE_DIRECT), 0);
	f.dispatcher.loop();
	CHECK(f.radio.attempts == 2 && f.radio.sent.back().front() == ((PAYLOAD_TYPE_CONTROL << 2) | ROUTE_TYPE_DIRECT));
	f.complete();
	CHECK(f.radio.attempts == 2 && f.pool.getOutboundTotal() == 1);
	f.clock.now += 501;
	f.dispatcher.loop();
	CHECK(f.radio.attempts == 3 && f.radio.sent.back().size() == sizeof(ax25Ui));
	f.complete();
}

TEST(dispatch_ax25_answer_deadline, "UNIT-DISPATCH-AX25-007", "A regional hold cannot put an expired AX.25 answer on air") {
	Fixture f;
	f.dispatcher.tx_band = {902000000, 928000000, 10};
	f.dispatcher.window = 3600000;
	f.begin(10);
	f.radio.airtime = 1000;
	f.dispatcher.sendPacket(f.packet(), 0);
	f.dispatcher.loop();
	f.clock.now += 1000;
	f.complete();
	static int verdict;
	verdict = -1;
	f.dispatcher.setAx25LinkRx(+[](const ax25_frame &) {});
	CHECK(f.dispatcher.queueAx25Link(ax25Ui, sizeof(ax25Ui),
		+[](bool sent, uint32_t) { verdict = sent; }, 10000));
	f.clock.now += 100000;
	f.dispatcher.loop();
	CHECK(f.radio.attempts == 1 && verdict == 0 && f.dispatcher.ax25TxIdle());
}

TEST(dispatch_shared_tx, "UNIT-DISPATCH-AX25-002", "MeshCore and AX.25 share ordering, airtime and band pacing") {
    Fixture f;
    f.dispatcher.tx_band = {902000000, 928000000, 90};
    f.dispatcher.window = 10000;
    f.begin(10);
    f.dispatcher.sendPacket(f.packet(PAYLOAD_TYPE_RAW_CUSTOM, ROUTE_TYPE_DIRECT), 0);
    CHECK(f.dispatcher.queueAx25(ax25Ui, sizeof(ax25Ui)));
    f.dispatcher.sendPacket(f.packet(PAYLOAD_TYPE_CONTROL, ROUTE_TYPE_DIRECT), 0);
    f.dispatcher.loop();
    CHECK(f.radio.sent == std::vector<std::vector<uint8_t>>({{0x3e, 0, 0xaa}}));
    f.clock.now = 200;
    f.complete();
    f.dispatcher.loop();
    CHECK(f.dispatcher.getTotalAirTime() == 100 && f.dispatcher.getRemainingTxBudget() == 800);
    f.clock.now = 1221;
    f.dispatcher.loop();
    CHECK(f.radio.attempts == 1);  // 101 ms rounded airtime means 1022 ms of silence.
    f.clock.now = 1222;
    f.dispatcher.loop();
    CHECK(f.radio.attempts == 2 && f.radio.sent.back() == std::vector<uint8_t>(ax25Ui, ax25Ui + sizeof(ax25Ui)));
    f.clock.now = 1322;
    f.complete();
    f.dispatcher.loop();
    CHECK(f.dispatcher.getTotalAirTime() == 200 && f.dispatcher.getRemainingTxBudget() == 800);
    CHECK(f.dispatcher.getNumSentAx25() == 1 && f.dispatcher.getNumSentDirect() == 1);
    f.clock.now = 2343;
    f.dispatcher.loop();
    CHECK(f.radio.attempts == 2);  // MeshCore admin packets obey the same pacing.
    f.clock.now = 2344;
    f.dispatcher.loop();
    CHECK(f.radio.attempts == 3 && f.radio.no_lbt == 0);
    f.complete();
    f.dispatcher.loop();
    CHECK(f.dispatcher.getTotalAirTime() == 300 && f.pool.getFreeCount() == 32);
}

TEST(dispatch_tx_band_edges, "UNIT-DISPATCH-AX25-005", "MeshCore and AX.25 use the actual occupied LoRa channel") {
	Fixture f;
	f.dispatcher.tx_band = {902000000, 903000000, 10};
	f.dispatcher.window = 20000;
	f.radio.frequency = 902100000;
	f.radio.bandwidth = 203000;
	f.begin(10);
	CHECK(!f.dispatcher.queueAx25(ax25Ui, sizeof(ax25Ui)));
	f.dispatcher.sendPacket(f.packet(), 0);
	f.dispatcher.loop();
	CHECK(f.radio.attempts == 0 && f.pool.getFreeCount() == 32);

	f.radio.frequency = 902101500;
	CHECK(f.dispatcher.queueAx25(ax25Ui, sizeof(ax25Ui)));
	f.dispatcher.sendPacket(f.packet(), 0);
	f.radio.bandwidth = 203001;
	f.dispatcher.loop();
	f.dispatcher.loop();
	CHECK(f.radio.attempts == 0 && f.pool.getFreeCount() == 32);

	f.radio.frequency = 2400000000U;
	f.dispatcher.tx_band = {};
	CHECK(f.dispatcher.queueAx25(ax25Ui, sizeof(ax25Ui)));
	f.dispatcher.sendPacket(f.packet(), 0);
	f.dispatcher.loop();
	CHECK(f.radio.attempts == 1);
	f.complete();
	CHECK(f.radio.attempts == 2);
	f.complete();
	CHECK(f.dispatcher.getTotalAirTime() == 200 && f.pool.getFreeCount() == 32);
}

TEST(dispatch_ax25_cad, "UNIT-DISPATCH-AX25-003", "AX.25 retries CAD, charges uncertain TX, and rejects a retune") {
    Fixture f;
    f.dispatcher.tx_band = {902000000, 928000000, 90};
    f.dispatcher.window = 10000;
    f.begin(10);
    f.dispatcher.setAx25Monitor([](const ax25_frame&, bool) { CHECK(false); });
    f.radio.frequency = 900000000;
    CHECK(!f.dispatcher.queueAx25(ax25Ui, sizeof(ax25Ui)));
    f.radio.frequency = 915000000;
    CHECK(f.dispatcher.queueAx25(ax25Ui, sizeof(ax25Ui)));
    f.radio.frequency = 900000000;
    f.dispatcher.loop();
    CHECK(f.radio.attempts == 0 && f.pool.getFreeCount() == 32);

    f.radio.frequency = 915000000;
    f.dispatcher.ceiling = 1;
    f.radio.accept = false;
    CHECK(f.dispatcher.queueAx25(ax25Ui, sizeof(ax25Ui)));
    f.dispatcher.loop();
    f.clock.now = 200;
    f.dispatcher.loop();
    CHECK(f.radio.attempts == 2 && f.radio.no_lbt == 0 && f.dispatcher.getTotalAirTime() == 0);
    f.radio.accept = true;
    f.clock.now = 300;
    f.dispatcher.loop();
    f.radio.active = false;
    f.clock.now = 601;
    f.dispatcher.loop();
    CHECK(f.dispatcher.getTotalAirTime() == 100 && f.dispatcher.getNumSentAx25() == 0);
    CHECK(f.pool.getFreeCount() == 32 && f.radio.finished == 1);
}
TEST(dispatch_ax25_rx, "UNIT-DISPATCH-AX25-001", "AX.25 RX and bad FCS stay outside the MeshCore path") {
    Fixture f; f.begin();
    consoleLog.clear();
    static std::vector<std::vector<uint8_t>> ax25Bodies;
    ax25Bodies.clear();
    f.dispatcher.setAx25RxCallback([](const uint8_t* body, size_t length) {
        ax25Bodies.emplace_back(body, body + length);
    });

    // Independent reference-sender fixture A01, including the low-byte-first FCS.
    const std::vector<uint8_t> good = {
        0xb4, 0xa0, 0xa4, 0xb0, 0x40, 0x40, 0xe0, 0xb4, 0xa0, 0xa8, 0x8a, 0xa6, 0xa8, 0x61,
        0x03, 0xf0, 0x5a, 0x50, 0x52, 0x45, 0x46, 0x30, 0x37, 0x20, 0x41, 0x30, 0x31, 0xb1, 0xae,
    };
    auto badFcs = good;
    badFcs.back() ^= 1;
    auto badAddress = good;
    badAddress[0] |= 1; // An on-wire callsign octet must have bit zero clear.
    const uint16_t fcs = ax25_fcs(badAddress.data(), badAddress.size() - 2);
    badAddress[badAddress.size() - 2] = static_cast<uint8_t>(fcs);
    badAddress.back() = static_cast<uint8_t>(fcs >> 8);

    f.radio.incoming = {{0x3e, 0, 'M', '1'}, good, badFcs, badAddress, {0x3e, 0, 'M', '2'}};
    f.dispatcher.loop();
    CHECK(f.radio.incoming.empty() && f.dispatcher.received.size() == 2);
    CHECK(f.dispatcher.received[0].payload_len == 2 &&
          std::memcmp(f.dispatcher.received[0].payload, "M1", 2) == 0);
    CHECK(f.dispatcher.received[1].payload_len == 2 &&
          std::memcmp(f.dispatcher.received[1].payload, "M2", 2) == 0);
    CHECK(f.dispatcher.getNumRecvDirect() == 2 && f.dispatcher.getReceiveAirTime() == 200);
    CHECK(f.pool.getFreeCount() == 32 && f.radio.attempts == 0);
    CHECK(ax25Bodies == std::vector<std::vector<uint8_t>>{std::vector<uint8_t>(good.begin(), good.end() - 2)});
    CHECK(consoleLog == "AX25 RX src=ZPTEST-0 dst=ZPRX-0 via=0 len=29 info_len=11 rssi_dbm=-90 "
                        "snr_q4=-9 fcs=ok crc=aeb1\nAX25 DROP fcs=bad len=29 crc=afb1\n");
}
TEST(dispatch_ax25_link, "UNIT-DISPATCH-AX25-004", "Exclusive ingress and only tracked TX_DONE produces a successful verdict") {
	Fixture f;
	f.dispatcher.tx_band = {902000000, 928000000, 90};
	f.dispatcher.window = 10000;
	f.begin();
	static unsigned kissRx, linkRx;
	static std::vector<std::pair<bool, uint32_t>> sent;
	kissRx = linkRx = 0;
	sent.clear();
	f.dispatcher.setAx25RxCallback([](const uint8_t*, size_t) { ++kissRx; });
	f.dispatcher.setAx25LinkRx([](const ax25_frame&) { ++linkRx; });
	const auto done = +[](bool success, uint32_t now) { sent.emplace_back(success, now); };
	CHECK(!f.dispatcher.queueAx25(ax25Ui, sizeof(ax25Ui)));
	CHECK(f.dispatcher.queueAx25Link(ax25Ui, sizeof(ax25Ui), done));
	CHECK(!f.dispatcher.ax25TxIdle());
	CHECK(!f.dispatcher.queueAx25Link(ax25Ui, sizeof(ax25Ui), done));
	f.radio.accept = false;
	f.radio.incoming.emplace_back(ax25Ui, ax25Ui + sizeof(ax25Ui));
	f.dispatcher.loop();
	CHECK(sent.empty() && linkRx == 1 && kissRx == 0);
	f.clock.now = 200;
	f.radio.accept = true;
	f.dispatcher.loop();
	CHECK(sent.empty() && !f.dispatcher.ax25TxIdle());
	f.clock.now = 220;
	f.complete();
	CHECK(sent.size() == 1 && sent[0].first && sent[0].second == 220);
	CHECK(f.dispatcher.ax25TxIdle());
	CHECK(f.dispatcher.queueAx25Link(ax25Ui, sizeof(ax25Ui), done));
	f.dispatcher.cancelAx25LinkTx();
	CHECK(f.dispatcher.ax25TxIdle() && f.pool.getFreeCount() == 32 && sent.size() == 1);
	CHECK(f.dispatcher.queueAx25Link(ax25Ui, sizeof(ax25Ui), done));
	f.radio.frequency = 900000000;
	f.clock.now = 1242;
	f.dispatcher.loop();
	CHECK(sent.size() == 2 && !sent.back().first && f.dispatcher.ax25TxIdle());
	f.dispatcher.setAx25LinkRx(nullptr);
	f.radio.incoming.emplace_back(ax25Ui, ax25Ui + sizeof(ax25Ui));
	f.dispatcher.loop();
	CHECK(linkRx == 1 && kissRx == 1);
}
namespace {
std::vector<uint8_t> digiFrame(const ax25_address& first, const ax25_address& second, ax25_frame_type type = AX25_UI)
{
	ax25_frame frame{};
	frame.address_count = 4;
	frame.addresses[0] = {{'D','E','S','T'}, 4, 1, true};
	frame.addresses[1] = {{'S','R','C'}, 3, 0, false};
	frame.addresses[2] = first;
	frame.addresses[3] = second;
	frame.control.type = type;
	const uint8_t data[] = {0, 0xc0, 0xdb, 0xff};
	frame.control.poll_final = true;
	if (type == AX25_UI || type == AX25_I) {
		frame.control.send_sequence = type == AX25_I ? 7 : 0;
		frame.control.receive_sequence = type == AX25_I ? 5 : 0;
		frame.pid[0] = 0xff;
		frame.pid[1] = 0xf0;
		frame.pid_length = 2;
		frame.information = data;
		frame.information_length = sizeof(data);
	} else if (type == AX25_RR || type == AX25_REJ || type == AX25_RNR || type == AX25_SREJ) {
		frame.control.receive_sequence = 6;
	} else if (type == AX25_XID || type == AX25_FRMR) {
		static constexpr uint8_t xid[] = {0x82, 0x80, 0, 0};
		frame.information = type == AX25_XID ? xid : data;
		frame.information_length = type == AX25_XID ? sizeof(xid) : 3;
	}
	uint8_t bytes[AX25_MAX_FRAME_SIZE];
	size_t written;
	CHECK(ax25_encode(&frame, bytes, sizeof(bytes), &written) == AX25_OK);
	return {bytes, bytes + written};
}

constexpr ax25_address digi{{'D','I','G','I'}, 4, 15, false};
constexpr ax25_address previous{{'P','R','E','V'}, 4, 0, true};
}

TEST(dispatch_digipeat_ui, "UNIT-DISPATCH-AX25-010", "UI digipeating changes only the next VIA H bit and the FCS") {
	Fixture f;
	f.begin();
	f.dispatcher.digi_call = "DIGI-15";
	const auto input = digiFrame(previous, digi);
	auto expected = input;
	expected[27] |= 0x80;
	const uint16_t fcs = ax25_fcs(expected.data(), expected.size() - 2);
	expected[expected.size() - 2] = uint8_t(fcs);
	expected.back() = uint8_t(fcs >> 8);
	static std::vector<uint8_t> hostBytes;
	static std::vector<std::pair<bool, bool>> monitor;
	hostBytes.clear();
	monitor.clear();
	f.dispatcher.setAx25Monitor([](const ax25_frame& frame, bool sent) {
		CHECK(frame.control.type == AX25_UI && frame.address_count == 4);
		monitor.emplace_back(sent, frame.addresses[3].address_flag);
	});
	f.dispatcher.setAx25RxCallback([](const uint8_t* body, size_t length) {
		hostBytes.assign(body, body + length);
	});
	f.radio.incoming.push_back(input);
	auto bad = input;
	bad.back() ^= 1;
	f.radio.incoming.push_back(bad);
	f.radio.incoming.push_back({0x3e, 0, 'M'});
	f.dispatcher.loop();
	CHECK(hostBytes == std::vector<uint8_t>(input.begin(), input.end() - 2));
	CHECK(f.dispatcher.received.size() == 1 && f.dispatcher.received.front().payload[0] == 'M');
	CHECK(f.radio.sent == std::vector<std::vector<uint8_t>>{expected});
	CHECK(monitor.size() == 1 && monitor[0] == std::make_pair(false, false));
	f.complete();
	CHECK(monitor.size() == 2 && monitor[1] == std::make_pair(true, true));
	CHECK(f.dispatcher.getNumSentAx25() == 1 && f.dispatcher.getTotalAirTime() == 100);
	CHECK(f.pool.getFreeCount() == 32);
}

TEST(dispatch_digipeat_gate, "UNIT-DISPATCH-AX25-011", "Only an enabled matching first unused VIA in a valid UI frame repeats") {
	Fixture f;
	f.dispatcher.window = 10000;
	f.begin();
	const auto input = digiFrame(previous, digi);
	f.radio.incoming.push_back(input);
	f.dispatcher.loop();
	CHECK(f.radio.attempts == 0);

	f.dispatcher.digi_call = "DIGI-15";
	auto unused = previous;
	unused.address_flag = false;
	auto wrongSsid = digi;
	wrongSsid.ssid = 0;
	auto used = digi;
	used.address_flag = true;
	auto badFcs = input;
	badFcs.back() ^= 1;
	f.radio.incoming = {digiFrame(unused, digi), digiFrame(previous, wrongSsid),
		digiFrame(previous, used), badFcs,
		std::vector<uint8_t>(ax25Ui, ax25Ui + sizeof(ax25Ui))};
	f.dispatcher.loop();
	CHECK(f.radio.attempts == 0 && f.pool.getFreeCount() == 32);

	f.dispatcher.tx_band = {902000000, 928000000, 90};
	f.radio.frequency = 900000000;
	f.radio.incoming.push_back(input);
	f.dispatcher.loop();
	CHECK(f.radio.attempts == 0 && f.pool.getFreeCount() == 32);

	f.clock.now += 2000;
	f.radio.frequency = 915000000;
	f.dispatcher.setAx25LinkRx(+[](const ax25_frame&) {});
	CHECK(!f.dispatcher.queueAx25(input.data(), input.size()));
	f.radio.incoming.push_back(input);
	f.dispatcher.loop();
	CHECK(f.radio.attempts == 1);
	f.complete();
	CHECK(f.pool.getFreeCount() == 32);
}

TEST(dispatch_digipeat_connected, "UNIT-DISPATCH-AX25-012", "I, S and U frames and retransmissions keep every byte except VIA H and FCS") {
	Fixture f;
	f.begin();
	f.dispatcher.digi_call = "DIGI-15";
	const auto check = [&](const std::vector<uint8_t>& frame) {
		auto expected = frame;
		expected[27] |= 0x80;
		const uint16_t fcs = ax25_fcs(expected.data(), expected.size() - 2);
		expected[expected.size() - 2] = uint8_t(fcs);
		expected.back() = uint8_t(fcs >> 8);
		f.radio.incoming.push_back(frame);
		f.dispatcher.loop();
		CHECK(f.radio.sent.back() == expected);
		f.complete();
	};
	for (auto type : {AX25_SABM, AX25_UA, AX25_I, AX25_I, AX25_RR, AX25_RNR,
			  AX25_REJ, AX25_SREJ, AX25_DISC, AX25_DM, AX25_SABME, AX25_FRMR, AX25_XID, AX25_TEST}) {
		check(digiFrame(previous, digi, type));
	}
	auto extended = digiFrame(previous, digi, AX25_RR);
	extended[28] = 0x01;
	extended.insert(extended.begin() + 29, 0xc9);  // N(R)=100, P/F=1
	const auto fcs = ax25_fcs(extended.data(), extended.size() - 2);
	extended[extended.size() - 2] = uint8_t(fcs);
	extended.back() = uint8_t(fcs >> 8);
	ax25_frame decoded{};
	CHECK(ax25_decode_extended(extended.data(), extended.size(), &decoded) == AX25_OK);
	CHECK(decoded.control.receive_sequence == 100 && decoded.control.poll_final);
	check(extended);
	CHECK(f.radio.attempts == 15 && f.dispatcher.getNumSentAx25() == 15);
	CHECK(f.pool.getFreeCount() == 32);
}

TEST(dispatch_maintenance, "UNIT-DISPATCH-011", "Maintenance never consumes TX completion and reports CAD changes") {
    Fixture f; f.begin(); f.dispatcher.sendPacket(f.packet(), 0); f.dispatcher.loop();
    f.radio.completion = true; auto queries = f.radio.completion_queries;
    f.dispatcher.maintenanceLoop(); CHECK(f.radio.completion_queries == queries && f.radio.completion);
    f.radio.cad_offset = 2; f.dispatcher.maintenanceLoop(); f.dispatcher.maintenanceLoop();
    CHECK(f.dispatcher.offsets == std::vector<int8_t>({2}));
    CHECK(f.radio.cad_ticks == 3 && f.radio.radio_ticks == 3);
    f.dispatcher.loop(); CHECK(f.dispatcher.getNumSentFlood() == 1 && f.pool.getFreeCount() == 32);
}
TEST(dispatch_stall, "UNIT-DISPATCH-012", "Stall watchdog latches without perpetual immediate deadline") {
    Fixture f; f.begin(); f.radio.recv_mode = false; f.dispatcher.maintenanceLoop();
    CHECK(f.dispatcher.msUntilNextMaintenance() == 8000);
    f.clock.now += 8001; f.dispatcher.maintenanceLoop();
    CHECK((f.dispatcher.getErrFlags() & ERR_EVENT_STARTRX_TIMEOUT) != 0);
    CHECK(f.dispatcher.msUntilNextMaintenance() == mesh::MAINTENANCE_IDLE);
    f.radio.maintenance = 75; CHECK(f.dispatcher.msUntilNextMaintenance() == 75);
}
TEST(dispatch_invalid_send, "UNIT-DISPATCH-013", "Invalid outbound packet releases slot without queue wake") {
    Fixture f; f.begin();
    auto p = f.packet(); p->path_len = 0xC0; f.dispatcher.sendPacket(p, 0);
    p = f.packet(); p->payload_len = 185; f.dispatcher.sendPacket(p, 0);
    CHECK(f.pool.getFreeCount() == 32 && f.pool.getOutboundTotal() == 0 && f.dispatcher.wakes.empty());
    std::vector<mesh::Packet*> held;
    for (int i = 0; i < 32; ++i) held.push_back(f.packet());
    CHECK(f.dispatcher.obtainNewPacket() == nullptr);
    CHECK((f.dispatcher.getErrFlags() & ERR_EVENT_FULL) != 0);
    for (auto slot : held) f.dispatcher.releasePacket(slot);
    f.dispatcher.resetStats(); CHECK(f.dispatcher.getErrFlags() == 0);
}
TEST(dispatch_truncated_header, "UNIT-DISPATCH-014", "Dispatcher parser rejects incomplete route headers before reading") {
    Fixture f; f.begin();
    for (uint8_t header : {0x08, 0x09, 0x0A, 0x0B}) {
        unsigned required = (header == 0x08 || header == 0x0B) ? 6 : 2;
        for (unsigned len = 1; len < required; ++len) {
            std::vector<uint8_t> input(len, 0); if (len) input[0] = header;
            mesh::Packet p;
            CHECK(!f.dispatcher.tryParsePacket(&p, input.data(), len));
        }
    }
    mesh::Packet p;
    CHECK(!f.dispatcher.tryParsePacket(&p, nullptr, 0));
    CHECK(!f.dispatcher.tryParsePacket(&p, nullptr, -1));
    std::vector<uint8_t> oversized(256, 0);
    CHECK(!f.dispatcher.tryParsePacket(&p, oversized.data(), 256));
}
TEST(dispatch_airtime_reset, "UNIT-DISPATCH-015", "TX accounting uses modem airtime across stats reset while active") {
    Fixture f; f.begin();
    f.dispatcher.sendPacket(f.packet(PAYLOAD_TYPE_TXT_MSG, ROUTE_TYPE_DIRECT), 0);
    f.dispatcher.loop(); f.clock.now = 350;
    f.dispatcher.resetStats(); f.complete();
    CHECK(f.dispatcher.getNumSentDirect() == 1 && f.dispatcher.getNumSentFlood() == 0);
    CHECK(f.dispatcher.getTotalAirTime() == 100); // wall time was 250ms
    CHECK(f.radio.finished == 1 && f.pool.getFreeCount() == 32);
}
TEST(dispatch_clock_wrap, "UNIT-DISPATCH-016", "Delayed send and TX expiry operate across clock wrap") {
    Fixture f; f.clock.now = 0xFFFFFFF0u; f.begin();
    f.dispatcher.sendPacket(f.packet(), 1, 32);
    f.clock.now = 0x0Fu; f.dispatcher.loop(); CHECK(f.radio.attempts == 0);
    f.clock.now = 0x10u; f.dispatcher.loop(); CHECK(f.radio.attempts == 1);
    f.clock.now = 0x10u + 301u; f.dispatcher.loop(); CHECK(f.dispatcher.failures == 0);
    f.radio.active = false; f.dispatcher.loop();
    CHECK(f.dispatcher.failures == 1 && f.pool.getFreeCount() == 32);
}
TEST(dispatch_generated_rx, "UNIT-DISPATCH-017", "Generated dispatcher inputs obey version header and path bounds") {
    Fixture f; f.begin(); uint32_t seed = 0xD15CA7C4;
    for (unsigned len = 0; len <= 255; ++len) for (unsigned n = 0; n < 16; ++n) {
        std::vector<uint8_t> input(len);
        for (auto& b : input) b = nextRandom(seed) >> 24;
        mesh::Packet p;
        if (f.dispatcher.tryParsePacket(&p, input.data(), len)) {
            CHECK(p.getPayloadVer() == 0 && p.getPathHashSize() <= 3);
            CHECK(p.getPathByteLen() <= 64 && p.payload_len <= 184);
            CHECK(p.getRawLength() == int(len));
        }
    }
    // Retain the existing Dispatcher contract for a complete, empty-payload frame.
    // Packet::readFrom has a stricter nonempty-payload contract; don't conflate them.
    const uint8_t empty[] = {9, 0}; mesh::Packet p;
    CHECK(f.dispatcher.tryParsePacket(&p, empty, sizeof(empty)) && p.payload_len == 0);
}
TEST(dispatch_post_busy_hold, "UNIT-DISPATCH-018", "Busy deferral holds every transmit until the retry even after the channel clears") {
    Fixture f; f.begin(); f.radio.receiving = true;
    f.dispatcher.sendPacket(f.packet(), 0); f.dispatcher.loop();
    CHECK(f.radio.attempts == 0 && f.dispatcher.wakes.back() == 101);
    f.radio.receiving = false; f.clock.now = 150; f.dispatcher.loop();  // RX ended
    CHECK(f.radio.attempts == 0 && f.dispatcher.wakes.back() == 51);
    f.clock.now = 200; f.dispatcher.loop(); CHECK(f.radio.attempts == 1);
    f.complete(); CHECK(f.pool.getFreeCount() == 32);
}
TEST(dispatch_lbt_backoff_state, "UNIT-DISPATCH-019", "LBT refusals are counted, RX busy is not, a send resets the count") {
    Fixture f; f.begin(); f.radio.receiving = true;
    f.dispatcher.sendPacket(f.packet(), 0); f.dispatcher.loop();         // RX-busy deferral
    f.radio.receiving = false; f.radio.accept = false;
    f.clock.now = 200; f.dispatcher.loop();                              // LBT refusal 1
    f.clock.now = 300; f.dispatcher.loop();                              // LBT refusal 2
    CHECK(f.dispatcher.refusals_seen == std::vector<uint8_t>({0, 0, 1}));
    f.radio.accept = true; f.clock.now = 400; f.dispatcher.loop();
    CHECK(f.radio.sent.size() == 1 && f.dispatcher.getLbtStreakMaxMs() == 200);
    f.complete(); f.dispatcher.sendPacket(f.packet(), 0);
    f.radio.accept = false; f.clock.now = 500; f.dispatcher.loop();
    CHECK(f.dispatcher.refusals_seen.back() == 0);                       // the send reset it
    f.radio.accept = true; f.clock.now = 600; f.dispatcher.loop(); f.complete();
    CHECK(f.pool.getFreeCount() == 32);
}
TEST(dispatch_lbt_status, "UNIT-DISPATCH-020", "lbt.stats reports streaks, stays inside its buffer and clears with stats") {
    Fixture f; f.begin(); f.radio.accept = false;
    f.dispatcher.sendPacket(f.packet(), 0); f.dispatcher.loop();
    f.clock.now = 200; f.dispatcher.loop(); f.clock.now = 250;
    char buf[64];
    int n = f.dispatcher.formatLbtStatus(buf, sizeof(buf));
    CHECK(std::strcmp(buf, "streak:150ms max:150ms ref:2 ceil:0") == 0 && n == int(std::strlen(buf)));
    char tiny[8];
    n = f.dispatcher.formatLbtStatus(tiny, sizeof(tiny));
    CHECK(n == 7 && std::strlen(tiny) == 7);
    f.radio.accept = true; f.clock.now = 300; f.dispatcher.loop(); f.complete();
    CHECK(f.dispatcher.getLbtStreakMaxMs() == 200);
    f.dispatcher.resetStats(); CHECK(f.dispatcher.getLbtStreakMaxMs() == 0);
}
TEST(dispatch_rx_end_retry, "UNIT-DISPATCH-021", "A deferral retries one backoff after the reception ends, not on its own timer") {
    Fixture f; f.begin(); f.radio.receiving = true;
    f.dispatcher.sendPacket(f.packet(), 0); f.dispatcher.loop();       // hold-rx, fallback 200
    f.radio.receiving = false; f.radio.rx_end_seq = 1;
    f.clock.now = 150; f.dispatcher.loop();                            // reception ended
    CHECK(f.radio.attempts == 0 && f.dispatcher.wakes.back() == 101);
    f.clock.now = 200; f.dispatcher.loop(); CHECK(f.radio.attempts == 0);
    f.clock.now = 250; f.dispatcher.loop(); CHECK(f.radio.attempts == 1);
    f.complete();
    // An LBT refusal waits for the packet it heard the same way, and the
    // re-queued packet stays due so the end is noticed.
    f.radio.accept = false; f.dispatcher.sendPacket(f.packet(), 0);
    f.clock.now = 300; f.dispatcher.loop();                            // refused, retry 400
    CHECK(f.radio.attempts == 2 && f.pool.getOutboundCount(300) == 1);
    f.radio.accept = true; f.radio.rx_end_seq = 2;
    f.clock.now = 330; f.dispatcher.loop(); CHECK(f.radio.attempts == 2);
    f.clock.now = 400; f.dispatcher.loop(); CHECK(f.radio.attempts == 2);
    f.clock.now = 430; f.dispatcher.loop(); CHECK(f.radio.attempts == 3);
    f.complete(); CHECK(f.pool.getFreeCount() == 32);
}
TEST(dispatch_rx_stuck, "UNIT-DISPATCH-022", "Recovery needs 10 s of RX busy with no reception ending") {
    Fixture f; f.begin(); f.radio.receiving = true;
    f.dispatcher.sendPacket(f.packet(), 0); f.dispatcher.loop();       // busy since 100
    f.clock.now = 6000; f.radio.rx_end_seq = 1; f.dispatcher.loop();  // one ended, the next began
    f.clock.now = 6100; f.dispatcher.loop();                           // busy since 6100
    f.clock.now = 15000; f.dispatcher.loop();
    CHECK(f.radio.recoveries == 0 && f.radio.attempts == 0);
    f.clock.now = 16200; f.dispatcher.loop();
    CHECK(f.radio.recoveries == 1 && f.radio.attempts == 1);
    f.complete(); CHECK(f.pool.getFreeCount() == 32);
}
TEST(dispatch_rx_end_stamp, "UNIT-DISPATCH-023", "The retry counts from the stamped reception end, a stale stamp from now") {
    Fixture f; f.begin(); f.radio.receiving = true;
    f.dispatcher.sendPacket(f.packet(), 0); f.dispatcher.loop();       // hold at 100
    f.radio.receiving = false; f.radio.rx_end_seq = 1; f.radio.rx_end_ms = 150;
    f.clock.now = 190; f.dispatcher.loop();                            // noticed 40 ms late
    CHECK(f.radio.attempts == 0 && f.dispatcher.wakes.back() == 61);   // due 150 + 100
    f.clock.now = 249; f.dispatcher.loop(); CHECK(f.radio.attempts == 0);
    f.clock.now = 250; f.dispatcher.loop(); CHECK(f.radio.attempts == 1);
    f.complete();
    f.radio.receiving = true; f.dispatcher.sendPacket(f.packet(), 0);
    f.clock.now = 3000; f.dispatcher.loop();                           // hold
    f.radio.receiving = false; f.radio.rx_end_seq = 2; f.radio.rx_end_ms = 500;
    f.clock.now = 3010; f.dispatcher.loop();                           // stamp 2.5 s old: from now
    f.clock.now = 3109; f.dispatcher.loop(); CHECK(f.radio.attempts == 1);
    f.clock.now = 3110; f.dispatcher.loop(); CHECK(f.radio.attempts == 2);
    f.complete(); CHECK(f.pool.getFreeCount() == 32);
}
TEST(lbt_backoff, "UNIT-LBT-001", "LBT backoff delays fill whole slots of a fixed window") {
    using namespace mesh;
    std::set<uint32_t> seen;
    for (uint32_t rnd = 0; rnd < 1000; ++rnd) {
        uint32_t d = lbtBackoffDelayMs(398, 12, rnd * 2654435761u);
        CHECK(d >= 12 && d <= 396 && d % 12 == 0);
        seen.insert(d);
    }
    CHECK(seen.size() == 33);                                          // every slot reachable
    CHECK(lbtBackoffDelayMs(398, 0, 0) == 10);                         // fallback slot
    CHECK(lbtBackoffDelayMs(5, 12, 0) == 12 && lbtBackoffDelayMs(5, 12, 1) == 24);
    CHECK(lbtBackoffDelayMs(2500, 12, 0xFFFFFFFFu) <= 2500);          // slow preset: one packet
}
TEST(dispatch_hold_no_stale, "UNIT-DISPATCH-024", "A transmit hold ends at its time and does not return half a clock wrap later") {
    Fixture f; f.begin();                                              // boot at 100, never defers
    f.clock.now = 100u + 0x80000001u;                                  // 24.9 days of uptime
    f.dispatcher.sendPacket(f.packet(), 0); f.dispatcher.loop();
    CHECK(f.radio.attempts == 1); f.complete();
    Fixture g; g.begin(); g.radio.receiving = true;
    g.dispatcher.sendPacket(g.packet(), 0); g.dispatcher.loop();       // hold until 200
    g.radio.receiving = false; g.clock.now = 200; g.dispatcher.loop();
    CHECK(g.radio.attempts == 1); g.complete();
    g.clock.now = 200u + 0x80000001u;                                  // 24.9 days after that hold
    g.dispatcher.sendPacket(g.packet(), 0); g.dispatcher.loop();
    CHECK(g.radio.attempts == 2); g.complete();
    CHECK(g.pool.getFreeCount() == 32);
}
TEST(dispatch_budget_long_idle, "UNIT-DISPATCH-025", "Budget refill survives a long silence and keeps the division remainder") {
    Fixture f; f.dispatcher.window = 3600000; f.begin(10);             // 360 s budget
    f.radio.airtime = 400000;                                          // one send drains it
    f.dispatcher.sendPacket(f.packet(), 0); f.dispatcher.loop(); f.complete();
    CHECK(f.dispatcher.getRemainingTxBudget() == 0);
    f.radio.airtime = 100;
    f.clock.now = 100u + 429496800u;                                   // 4.97 days: elapsed * 10 passes 2^32
    f.dispatcher.sendPacket(f.packet(), 0); f.dispatcher.loop();
    CHECK(f.radio.attempts == 2 && f.dispatcher.getRemainingTxBudget() == 360000);
    f.complete();
    Fixture g; g.begin(10);                                            // 100 ms budget, 50 ms threshold
    g.dispatcher.sendPacket(g.packet(), 0); g.dispatcher.loop(); g.complete();
    g.dispatcher.sendPacket(g.packet(), 0); g.dispatcher.loop();       // budget 0: held
    g.clock.now = 115; g.dispatcher.loop(); CHECK(g.dispatcher.getRemainingTxBudget() == 1);
    g.clock.now = 130; g.dispatcher.loop(); CHECK(g.dispatcher.getRemainingTxBudget() == 3);  // 5 ms carried
    g.clock.now = 600; g.dispatcher.loop(); CHECK(g.radio.attempts == 2);
    g.complete(); CHECK(g.pool.getFreeCount() == 32);
    Fixture h; h.begin(11);                                            // 110 ms budget
    h.dispatcher.sendPacket(h.packet(), 0); h.dispatcher.loop(); h.complete();
    h.dispatcher.sendPacket(h.packet(), 0);
    for (uint32_t t = 100; t <= 200; t += 10) { h.clock.now = t; h.dispatcher.loop(); }
    CHECK(h.radio.attempts == 1 && h.dispatcher.getRemainingTxBudget() == 21);  // 10 + 11 % of 100 ms
    h.clock.now = 1000; h.dispatcher.loop(); h.complete(); CHECK(h.pool.getFreeCount() == 32);
}
TEST(dispatch_refusal_order, "UNIT-DISPATCH-026", "Refused or gated packet keeps its place ahead of equal priorities") {
    const std::vector<std::vector<uint8_t>> order({{9, 0, 0xAA}, {9, 0, 0xBB}});
    for (int gate = 0; gate < 2; ++gate) {
        Fixture f; f.begin();
        if (gate) f.radio.block_final_gate = true; else f.radio.accept = false;
        auto a = f.packet(), b = f.packet(); b->payload[0] = 0xBB;
        f.dispatcher.sendPacket(a, 3); f.dispatcher.sendPacket(b, 3);
        f.dispatcher.loop();                                           // a picked, refused / gated
        CHECK(f.radio.attempts == unsigned(1 - gate) && f.pool.getOutboundByIdx(0) == a);
        f.radio.accept = true; f.radio.block_final_gate = false;
        f.clock.now = 200; f.dispatcher.loop(); f.complete();
        f.dispatcher.loop(); f.complete();
        CHECK(f.radio.sent == order && f.pool.getFreeCount() == 32);
    }
}
TEST(dispatch_lbt_ceiling, "UNIT-DISPATCH-027", "cad.ceiling sends without LBT once the first refusal is that old") {
    Fixture f; f.begin(); f.radio.accept = false; f.dispatcher.ceiling = 1000;
    f.dispatcher.sendPacket(f.packet(), 1); f.dispatcher.loop();          // first refusal at 100
    for (uint32_t t = 200; t <= 1000; t += 100) { f.clock.now = t; f.dispatcher.loop(); }
    CHECK(f.radio.attempts == 10 && f.radio.no_lbt == 0 && f.radio.sent.empty());
    f.clock.now = 1100; f.dispatcher.loop();                               // 1000 ms after it
    CHECK(f.radio.no_lbt == 1 && f.radio.sent.size() == 1);
    CHECK(f.dispatcher.lbtStats().find("ref:10 ceil:1") != std::string::npos);  // streak not ended
    f.complete();
    f.dispatcher.sendPacket(f.packet(), 1);                                // a new packet: own clock
    f.clock.now = 1200; f.dispatcher.loop(); f.clock.now = 1300; f.dispatcher.loop();
    CHECK(f.radio.no_lbt == 1 && f.radio.sent.size() == 1);
    f.radio.accept = true; f.clock.now = 1400; f.dispatcher.loop(); f.complete();
    CHECK(f.radio.no_lbt == 1 && f.radio.sent.size() == 2 && f.pool.getFreeCount() == 32);
    CHECK(f.dispatcher.lbtStats().find("ref:0 ceil:1") != std::string::npos);   // a clear send ends it

    Fixture g; g.begin(); g.radio.accept = false;                          // no ceiling: never forced
    g.dispatcher.sendPacket(g.packet(), 1);
    for (uint32_t t = 100; t <= 5000; t += 100) { g.clock.now = t; g.dispatcher.loop(); }
    CHECK(g.radio.no_lbt == 0 && g.radio.sent.empty());
    g.radio.accept = true; g.clock.now = 5100; g.dispatcher.loop(); g.complete();
}
namespace {
// Hands every retransmit to a peer Dispatcher, as the forwarder role does.
struct HandoffDispatcher : test_support::Dispatcher {
    mesh::Dispatcher* peer = nullptr;
    using test_support::Dispatcher::Dispatcher;
    void queueRetransmit(mesh::Packet* pkt, uint8_t priority, uint32_t delay_millis) override {
        static_cast<HandoffDispatcher*>(peer)->acceptHandoff(pkt, priority, delay_millis);
    }
    void acceptHandoff(mesh::Packet* pkt, uint8_t priority, uint32_t delay_millis) {
        mesh::Dispatcher::queueRetransmit(pkt, priority, delay_millis);
    }
};
}
TEST(dispatch_retransmit_handoff, "UNIT-DISPATCH-028", "A retransmit handed to a peer Dispatcher goes out on the peer radio only") {
    Clock clock; Radio ra, rb;
    StaticPoolPacketManager pa, pb;
    HandoffDispatcher a(ra, clock, pa), b(rb, clock, pb);
    a.peer = &b; b.peer = &a;
    { auto p = pa.allocNew(); pa.free(p); }
    a.begin(); b.begin();
    a.action = ACTION_RETRANSMIT_DELAYED(1, 30);
    ra.incoming.push_back({0x09, 0x00, 0xAA});  // flood TXT_MSG, no path
    a.loop();
    CHECK(a.received.size() == 1 && pa.getOutboundTotal() == 0 && pb.getOutboundTotal() == 1);
    CHECK(b.wakes == std::vector<uint32_t>({30}) && a.wakes.empty());
    clock.now += 30; a.loop(); b.loop();
    CHECK(ra.attempts == 0 && rb.sent == std::vector<std::vector<uint8_t>>({{0x09, 0x00, 0xAA}}));
    rb.completion = true; b.loop();
    CHECK(pa.getFreeCount() == 32);
}
namespace {
struct PeerHoldDispatcher : test_support::Dispatcher {
    bool peer_receiving = false;
    using test_support::Dispatcher::Dispatcher;
    bool holdTxForOtherRadio(uint32_t) override { return peer_receiving; }
};
}
TEST(dispatch_peer_hold, "UNIT-DISPATCH-029", "A hold for another radio defers TX without counting toward RX-stuck recovery") {
    Clock clock; Radio radio; StaticPoolPacketManager pool;
    PeerHoldDispatcher d(radio, clock, pool);
    { auto p = pool.allocNew(); pool.free(p); }
    d.begin(); d.peer_receiving = true;
    auto p = d.obtainNewPacket(); p->header = ROUTE_TYPE_FLOOD | (PAYLOAD_TYPE_TXT_MSG << 2); p->payload_len = 1;
    d.sendPacket(p, 1);
    for (int i = 0; i < 100; i++) { clock.now += 100; d.loop(); }   // 10 s, past the stuck duration
    CHECK(radio.attempts == 0 && radio.recoveries == 0);
    CHECK((d.getErrFlags() & ERR_EVENT_CAD_TIMEOUT) == 0 && pool.getOutboundTotal() == 1);
    d.peer_receiving = false; clock.now += 100; d.loop();
    CHECK(radio.attempts == 1);
    radio.completion = true; d.loop(); CHECK(pool.getFreeCount() == 32);
}


namespace {
using State = Ax25Link::State;

struct Ax25TestNode : test_support::Fixture {
	Ax25TxPool txPool;
	Ax25Link link;
	Ax25TestNode(unsigned id, ax25_address address);
};
Ax25TestNode *nodes[2];

template<unsigned I> bool enqueue(uint8_t, const ax25_frame &frame, bool tracked, uint32_t lifetime)
{
	uint8_t bytes[184];
	size_t size;
	CHECK(ax25_encode(&frame, bytes, sizeof(bytes), &size) == AX25_OK);
	return nodes[I]->dispatcher.queueAx25Link(bytes, size, tracked ? +[](bool sent, uint32_t now) {
		nodes[I]->link.txComplete(sent, now);
	} : nullptr, lifetime);
}
template<unsigned I> bool cancel(uint8_t, bool queuedOnly) {
	return nodes[I]->dispatcher.cancelAx25LinkTx(queuedOnly);
}
template<unsigned I> void receive(const ax25_frame &frame) { nodes[I]->link.receive(frame, nodes[I]->clock.now); }

Ax25TestNode::Ax25TestNode(unsigned id, ax25_address address)
	: link(txPool, id ? enqueue<1> : enqueue<0>, id ? cancel<1> : cancel<0>, 0,
	       id ? +[] { return nodes[1]->dispatcher.txAirtimeHeld(); }
		  : +[] { return nodes[0]->dispatcher.txAirtimeHeld(); })
{
	nodes[id] = this;
	dispatcher.window = 3600000;
	begin(10);
	CHECK(link.configure(address));
	dispatcher.setAx25LinkRx(id ? receive<1> : receive<0>);
}

void checkUaTiming(bool lateRx)
{
	const ax25_address first{{'O','N','E'},3,1,false};
	const ax25_address second{{'T','W','O'},3,2,false};
	Ax25TestNode a(0, first), b(1, second);
	b.dispatcher.tx_band = {902000000, 928000000, 10};
	CHECK(a.link.connect(second));
	for (const uint32_t start : {100U, 10200U, 20300U}) {
		a.clock.now = start;
		a.link.expire(start);
		a.dispatcher.loop();
		CHECK(a.radio.active);
		a.clock.now += 100;
		a.complete();
	}
	CHECK(a.radio.sent.size() == 3 && a.clock.now == 20400);
	b.radio.airtime = lateRx ? 102 : 302;
	b.clock.now = lateRx ? 20051 : 0;
	b.dispatcher.sendPacket(b.packet(), 0);
	b.dispatcher.loop();
	b.clock.now += 102;
	b.complete();
	b.radio.airtime = 100;
	b.clock.now = lateRx ? 20460 : 400;
	b.radio.incoming.push_back(lateRx ? a.radio.sent.back() : a.radio.sent.front());
	b.dispatcher.loop();
	CHECK(b.link.state() == State::Accepting && b.radio.sent.size() == 1);

	b.clock.now = lateRx ? 30350 : 30290;
	b.dispatcher.loop();
	CHECK(b.radio.active && b.radio.sent.size() == 2);
	ax25_frame response{};
	CHECK(ax25_decode(b.radio.sent.back().data(), b.radio.sent.back().size(), &response) == AX25_OK);
	CHECK(response.control.type == AX25_UA);
	if (lateRx) {
		a.clock.now = 30400;
		a.link.expire(a.clock.now);
		CHECK(a.link.result() == Ax25Link::Result::Timeout);
		a.clock.now = b.clock.now = 30450;
		b.complete();
		a.radio.incoming.push_back(b.radio.sent.back());
		a.dispatcher.loop();
		CHECK(a.link.state() == State::Down && b.link.state() == State::Up);
		CHECK(a.radio.sent.size() == 4);
		ax25_frame recovery{};
		CHECK(ax25_decode(a.radio.sent.back().data(), a.radio.sent.back().size(), &recovery) == AX25_OK);
		CHECK(recovery.control.type == AX25_DM && !recovery.control.poll_final);
		CHECK(!recovery.addresses[0].address_flag && recovery.addresses[1].address_flag);
		a.clock.now = b.clock.now = 30550;
		a.complete();
		b.radio.incoming.push_back(a.radio.sent.back());
		b.dispatcher.loop();
		CHECK(a.link.state() == State::Down && b.link.state() == State::Down);
		CHECK(a.link.result() == Ax25Link::Result::Timeout);
		CHECK(b.link.result() == Ax25Link::Result::Released);
		CHECK(b.radio.sent.size() == 2 && b.dispatcher.ax25TxIdle());
	} else {
		a.clock.now = 30390;
		a.radio.incoming.push_back(b.radio.sent.back());
		a.dispatcher.loop();
		CHECK(a.link.state() == State::Up);
		b.clock.now = 30400;
		b.link.expire(b.clock.now);
		CHECK(b.link.state() == State::Accepting && b.link.waitingForTx());
		CHECK(b.link.nextWake(b.clock.now) == Ax25Link::NoWake);
		b.clock.now = 30401;
		b.complete();
		CHECK(a.link.state() == State::Up && b.link.state() == State::Up);
		CHECK(a.link.canSendData() && b.link.canSendData() && b.dispatcher.ax25TxIdle());
	}
}
}

TEST(dispatch_late_ua, "UNIT-DISPATCH-AX25-008", "A late UA after the third SABM converges through DM with Final clear") {
	checkUaTiming(true);
}

TEST(dispatch_ua_completion, "UNIT-DISPATCH-AX25-009", "The UA response deadline preserves a pending radio completion") {
	checkUaTiming(false);
}

TEST(dispatch_ax25_independent_slots, "UNIT-DISPATCH-AX25-013", "A cancellation or completion in one slot never releases another slot") {
	Fixture f;
	f.begin();
	f.dispatcher.setAx25LinkRx(+[](const ax25_frame &) {});
	static unsigned first, second;
	first = second = 0;
	auto done1 = +[](bool sent, uint32_t) { CHECK(sent); ++first; };
	auto done2 = +[](bool sent, uint32_t) { CHECK(sent); ++second; };
	CHECK(f.dispatcher.queueAx25Link(ax25Ui, sizeof(ax25Ui), done1, 0, 0));
	CHECK(!f.dispatcher.queueAx25Link(ax25Ui, sizeof(ax25Ui), done1, 0, 0));
	CHECK(f.dispatcher.queueAx25Link(ax25Ui, sizeof(ax25Ui), done2, 0, AX25_LINK_CONTEXTS - 1));
	f.dispatcher.loop();
	CHECK(!f.dispatcher.cancelAx25LinkTx(true, 0));
	CHECK(f.dispatcher.cancelAx25LinkTx(true, AX25_LINK_CONTEXTS - 1));
	CHECK(f.dispatcher.queueAx25Link(ax25Ui, sizeof(ax25Ui), done2, 0, AX25_LINK_CONTEXTS - 1));
	f.complete();
	CHECK(first == 1 && second == 0 && !f.dispatcher.ax25TxIdle());
	f.complete();
	CHECK(first == 1 && second == 1 && f.dispatcher.ax25TxIdle());
	CHECK(f.pool.getFreeCount() == 32);
}

TEST(dispatcher_segmented_pool_budget, "UNIT-AX25-DIGI-POOL", "Relay responses have distinct one-packet slots and leave room for MeshCore") {
	Fixture f;
	f.begin();
	f.dispatcher.setAx25DigiRx(+[](const ax25_frame &, bool) { return true; });
	const auto done = +[](bool, uint32_t) {};
	CHECK(f.dispatcher.queueAx25Link(ax25Ui, sizeof(ax25Ui), done, 0, AX25_DIGI_REPLY_BASE - 1));
	CHECK(f.dispatcher.queueAx25Link(ax25Ui, sizeof(ax25Ui), done, 0, AX25_DIGI_REFUSAL_SLOT - 1));
	CHECK(!f.dispatcher.queueAx25Link(ax25Ui, sizeof(ax25Ui), done, 0, AX25_DIGI_REFUSAL_SLOT - 1));
	CHECK(!f.dispatcher.queueAx25Link(ax25Ui, sizeof(ax25Ui), done, 0, AX25_TX_CONTEXTS));
	std::vector<mesh::Packet *> held;
	while (f.pool.getFreeCount() > 5) held.push_back(f.dispatcher.obtainNewPacket());
	CHECK(!f.dispatcher.queueAx25Link(ax25Ui, sizeof(ax25Ui), done, 0, AX25_DIGI_REFUSAL_SLOT));
	CHECK(f.dispatcher.queueAx25Link(ax25Ui, sizeof(ax25Ui), done, 0, AX25_LINK_CONTEXTS + 2));
	CHECK(!f.dispatcher.queueAx25Link(ax25Ui, sizeof(ax25Ui), done, 0, AX25_LINK_CONTEXTS + 3));
	CHECK(f.pool.getFreeCount() == 4);
	auto *meshPacket = f.packet();
	f.dispatcher.sendPacket(meshPacket, 0);
	CHECK(f.pool.getFreeCount() == 3);
	for (auto *packet : held) f.dispatcher.releasePacket(packet);
}

TEST(dispatcher_segmented_cold_pool, "UNIT-AX25-DIGI-COLD", "A relay can answer before the first MeshCore packet initializes the pool") {
	Clock clock;
	Radio radio;
	StaticPoolPacketManager pool;
	test_support::Dispatcher dispatcher(radio, clock, pool);
	dispatcher.begin();
	dispatcher.setAx25DigiRx(+[](const ax25_frame &, bool) { return true; });
	CHECK(pool.getFreeCount() == ZC_PACKET_QUEUE_SIZE);
	CHECK(dispatcher.queueAx25Link(ax25Ui, sizeof(ax25Ui), +[](bool, uint32_t) {}, 0, AX25_LINK_CONTEXTS));
	CHECK(pool.getFreeCount() == ZC_PACKET_QUEUE_SIZE - 1);
	CHECK(dispatcher.cancelAx25LinkTx(false, AX25_LINK_CONTEXTS));
}

namespace {
const ax25_address reviewA{{'R', 'E', 'V', 'A'}, 4, 1, false};
const ax25_address reviewB{{'R', 'E', 'V', 'B'}, 4, 2, false};
const ax25_address reviewRelay{{'D', 'I', 'G', 'I'}, 4, 7, false};
const uint8_t reviewData[]{0x00, 0xc0, 0xdb, 0xff};

void injectReviewFrame(Fixture &node, bool forward, ax25_frame_type type, bool command,
		       bool pf, uint8_t nr = 0, bool routed = false, uint8_t ns = 0)
{
	ax25_frame frame{};
	frame.address_count = routed ? 3 : 2;
	frame.addresses[0] = forward ? reviewB : reviewA;
	frame.addresses[1] = forward ? reviewA : reviewB;
	frame.addresses[0].address_flag = command;
	frame.addresses[1].address_flag = !command;
	if (routed) frame.addresses[2] = reviewRelay;
	frame.control.type = type;
	frame.control.poll_final = pf;
	frame.control.receive_sequence = nr;
	frame.control.send_sequence = ns;
	if (type == AX25_I) {
		frame.pid[0] = 0xf0;
		frame.pid_length = 1;
		frame.information = reviewData;
		frame.information_length = sizeof(reviewData);
	}
	uint8_t bytes[AX25_MAX_FRAME_SIZE];
	size_t written;
	CHECK(ax25_encode(&frame, bytes, sizeof(bytes), &written) == AX25_OK);
	node.radio.incoming.emplace_back(bytes, bytes + written);
	node.dispatcher.loop();
}

ax25_control lastReviewTx(const Fixture &node)
{
	CHECK(!node.radio.sent.empty());
	const auto &bytes = node.radio.sent.back();
	ax25_frame frame{};
	CHECK(ax25_decode(bytes.data(), bytes.size(), &frame) == AX25_OK);
	return frame.control;
}

void openReviewEndpoint(Ax25TestNode &node)
{
	injectReviewFrame(node, false, AX25_SABM, true, true);
	CHECK(node.link.state() == State::Accepting && node.radio.active);
	CHECK(lastReviewTx(node).type == AX25_UA);
	node.clock.now += 100;
	node.complete();
	CHECK(node.link.state() == State::Up);
}
}

TEST(review_ax25_completion_after_cancel, "REVIEW-AX25-21-30-001", "Old completion or timeout after cancel cannot settle a reused Dispatcher slot") {
	for (bool oldTxDone : {true, false}) {
		for (bool reset : {true, false}) {
			Ax25TestNode node(0, reviewA);
			openReviewEndpoint(node);
			CHECK(node.link.sendData(reviewData, sizeof(reviewData)));
			node.dispatcher.loop();
			CHECK(node.radio.active && lastReviewTx(node).type == AX25_I);
			CHECK(!node.dispatcher.cancelAx25LinkTx(true, 0));
			node.clock.now += 20;

			// A radio receive cannot run inside Dispatcher::loop() while a TX
			// is owned. Injecting here would falsely test impossible ordering.
			// A host DISC can force cancellation while the I frame is in flight.
			if (reset) {
				// Exercise the link's receive/reset boundary while the
				// old packet is still registered with the Dispatcher.
				ax25_frame sabm{};
				sabm.address_count = 2;
				sabm.addresses[0] = reviewA;
				sabm.addresses[1] = reviewB;
				sabm.addresses[0].address_flag = true;
				sabm.control.type = AX25_SABM;
				sabm.control.poll_final = true;
				node.link.receive(sabm, node.clock.now);
			} else {
				CHECK(node.link.disconnect());
			}
			const auto closing = reset ? State::Releasing : State::Disconnecting;
			CHECK(node.link.state() == closing && node.link.waitingForTx());
			CHECK(!node.link.timerRunning() && node.link.txSequence() == 0 && node.txPool.used() == 0);
			CHECK(node.pool.getFreeCount() == 30);

			node.clock.now += 400;
			if (oldTxDone) {
				node.complete();
			} else {
				node.radio.active = false;
				node.dispatcher.loop();
			}
			CHECK(node.link.state() == closing && node.link.waitingForTx());
			CHECK(!node.link.timerRunning() && node.link.attempts() == 0);
			CHECK(node.radio.active && node.pool.getFreeCount() == 31);
			CHECK(lastReviewTx(node).type == (reset ? AX25_DM : AX25_DISC));

			node.clock.now += 100;
			node.complete();
			if (!reset) {
				CHECK(node.link.timerRunning() && node.link.attempts() == 1);
				injectReviewFrame(node, false, AX25_UA, false, true);
			}
			CHECK(node.link.state() == State::Down && node.pool.getFreeCount() == 32);
			openReviewEndpoint(node);
			CHECK(node.link.sendData(reviewData, sizeof(reviewData)));
			node.dispatcher.loop();
			node.clock.now += 100;
			node.complete();
			CHECK(lastReviewTx(node).send_sequence == 0 && node.link.txOutstanding() == 1);
			injectReviewFrame(node, false, AX25_RR, false, false, 1);
			CHECK(node.link.dataAcknowledged() == 1 && node.txPool.used() == 0);
		}
	}

	// At the real RX boundary a SABM can replace a queued I frame before
	// handoff. The Dispatcher sends only DM for the old session.
	Ax25TestNode node(0, reviewA);
	openReviewEndpoint(node);
	CHECK(node.link.sendData(reviewData, sizeof(reviewData)));
	CHECK(node.radio.sent.size() == 1 && node.pool.getOutboundTotal() == 1);
	injectReviewFrame(node, false, AX25_SABM, true, true);
	CHECK(node.link.state() == State::Releasing && node.link.result() == Ax25Link::Result::Reset);
	CHECK(node.radio.sent.size() == 2 && lastReviewTx(node).type == AX25_DM);
	CHECK(node.pool.getOutboundTotal() == 0 && node.txPool.used() == 0);
	node.clock.now += 100;
	node.complete();
	CHECK(node.link.state() == State::Down && node.pool.getFreeCount() == 32);
	openReviewEndpoint(node);
}

TEST(review_ax25_airtime_admission, "REVIEW-AX25-21-30-002", "Accepted I data and recovery survive a paced full packet queue") {
	for (unsigned scenario = 0; scenario < 3; ++scenario) {
		const bool full = scenario != 0;
		const bool recovery = scenario == 2;
		Ax25TestNode node(0, reviewA);
		openReviewEndpoint(node);
		node.dispatcher.tx_band = {902000000, 928000000, 1};
		node.link.setMaxFrame(2);
		CHECK(node.link.sendData(reviewData, sizeof(reviewData)));
		const uint8_t second[]{0x70, 0x71};
		CHECK(node.link.sendData(second, sizeof(second)));
		node.dispatcher.loop();
		CHECK(node.radio.active && lastReviewTx(node).type == AX25_I);
		CHECK(node.link.txBuffered() == 2 && node.txPool.used() == 2);
		if (full) {
			while (node.pool.getFreeCount()) node.dispatcher.sendPacket(node.packet(), 1);
			CHECK(node.pool.getOutboundTotal() == 31);
		}
		node.clock.now += 100;
		const auto firstDone = node.clock.now;
		node.complete();
		if (full) {
			CHECK(node.pool.getFreeCount() == 1);
			node.dispatcher.sendPacket(node.packet(), 1);
		}
		CHECK(!node.radio.active && node.radio.sent.size() == 2);
		node.clock.now += 1;
		if (!recovery) injectReviewFrame(node, false, AX25_RR, false, false, 1);
		CHECK(node.link.txOutstanding() == unsigned(recovery));
		CHECK(node.link.waitingForTx() == !full);
		const auto silence = (node.radio.airtime + 1) * 999;
		const auto resume = firstDone + silence;
		for (node.clock.now = firstDone + Ax25Link::T2Ms; node.clock.now < resume;
		     node.clock.now += Ax25Link::T2Ms) {
			node.dispatcher.loop();
			node.link.expire(node.clock.now, 0);
			CHECK(node.radio.sent.size() == 2 && node.link.state() == State::Up);
			CHECK(node.txPool.used() == (recovery ? 2 : 1) && node.link.dataRetries() == 0);
			if (node.clock.now >= firstDone + Ax25Link::T1Ms) CHECK(!node.link.timerRunning());
		}
		node.clock.now = resume - 1;
		node.dispatcher.loop();
		CHECK(node.radio.sent.size() == 2);
		node.clock.now = resume;
		node.dispatcher.loop();
		CHECK(node.radio.active && node.radio.sent.size() == 3);
		if (full) {
			CHECK(node.radio.sent.back().size() == 3);
			node.clock.now += 100;
			node.complete();
			CHECK(node.pool.getFreeCount() == 1);
			node.clock.now = firstDone + silence + Ax25Link::T2Ms;
			node.link.expire(node.clock.now, 0);
			CHECK(node.link.waitingForTx() && !node.link.timerRunning());
			node.clock.now = resume + 100 + silence;
			node.dispatcher.loop();
		}
		if (recovery) {
			CHECK(lastReviewTx(node).type == AX25_RR && lastReviewTx(node).poll_final);
			CHECK(node.link.dataRetries() == 1 && !node.link.timerRunning());
			node.clock.now += 100;
			node.complete();
			CHECK(node.link.timerRunning());
			injectReviewFrame(node, false, AX25_RR, false, true, 1);
			CHECK(node.link.waitingForTx() && node.link.dataAcknowledged() == 1);
			node.clock.now += silence;
			node.dispatcher.loop();
		}
		CHECK(node.radio.active);
		const auto &bytes = node.radio.sent.back();
		ax25_frame frame{};
		CHECK(ax25_decode(bytes.data(), bytes.size(), &frame) == AX25_OK);
		CHECK(frame.control.type == AX25_I && frame.control.send_sequence == 1);
		CHECK(frame.information_length == sizeof(second) && !memcmp(frame.information, second, sizeof(second)));
		node.clock.now += 100;
		node.complete();
		injectReviewFrame(node, false, AX25_RR, false, false, 2);
		CHECK(node.link.state() == State::Up && node.link.dataAcknowledged() == 2 && node.txPool.used() == 0);
		while (node.pool.getOutboundTotal()) node.dispatcher.releasePacket(node.pool.removeOutboundByIdx(0));
		CHECK(node.pool.getFreeCount() == 32);
	}

	// A Final for the first poll can arrive while a further poll still waits
	// for local admission. Its replay takes priority over that obsolete poll.
	Ax25TestNode late(0, reviewA);
	openReviewEndpoint(late);
	CHECK(late.link.sendData(reviewData, sizeof(reviewData)));
	late.dispatcher.loop();
	late.clock.now += 100;
	late.complete();
	late.dispatcher.tx_band = {902000000, 928000000, 1};
	late.clock.now += Ax25Link::T1Ms;
	late.link.expire(late.clock.now, 0);
	late.dispatcher.loop();
	CHECK(lastReviewTx(late).type == AX25_RR && lastReviewTx(late).poll_final);
	while (late.pool.getFreeCount()) late.dispatcher.sendPacket(late.packet(), 1);
	late.clock.now += 100;
	late.complete();
	late.dispatcher.sendPacket(late.packet(), 1);
	const auto pollDone = late.clock.now;
	late.clock.now += Ax25Link::T1Ms;
	late.link.expire(late.clock.now, 0);
	CHECK(!late.link.waitingForTx() && late.link.dataRetries() == 1);
	++late.clock.now;
	injectReviewFrame(late, false, AX25_RR, false, true);
	late.dispatcher.releasePacket(late.pool.removeOutboundByIdx(0));
	late.clock.now = pollDone + Ax25Link::T1Ms + Ax25Link::T2Ms;
	late.link.expire(late.clock.now, 0);
	CHECK(late.link.waitingForTx() && late.link.dataRetries() == 1);
	late.clock.now = pollDone + (late.radio.airtime + 1) * 999;
	late.dispatcher.loop();
	CHECK(late.radio.active && lastReviewTx(late).type == AX25_I && lastReviewTx(late).send_sequence == 0);
	late.clock.now += 100;
	late.complete();
	injectReviewFrame(late, false, AX25_RR, false, false, 1);
	CHECK(late.link.dataRepeated() == 1 && late.link.dataAcknowledged() == 1 && late.txPool.used() == 0);
	while (late.pool.getOutboundTotal()) late.dispatcher.releasePacket(late.pool.removeOutboundByIdx(0));
}

namespace {
struct ReviewRelayNode : Fixture {
	static ReviewRelayNode *current;
	Ax25TxPool txPool;
	Ax25Digis bank{txPool,
		[](uint8_t segment, const ax25_frame &frame, bool tracked, uint32_t lifetime) {
			auto routed = frame;
			current->bank[segment / 2].addPath(segment % 2, routed);
			uint8_t bytes[AX25_MAX_FRAME_SIZE];
			size_t written;
			CHECK(ax25_encode(&routed, bytes, sizeof(bytes), &written) == AX25_OK);
			const auto slot = (tracked ? AX25_LINK_CONTEXTS : AX25_DIGI_REPLY_BASE) + segment;
			const auto noop = +[](bool, uint32_t) {};
			const auto up = +[](bool sent, uint32_t now) { current->bank.txComplete(0, sent, now); };
			const auto down = +[](bool sent, uint32_t now) { current->bank.txComplete(1, sent, now); };
			CHECK(segment < 2);
			return current->dispatcher.queueAx25Link(bytes, written, tracked ? (segment ? down : up) : noop,
								 lifetime, slot);
		},
		[](uint8_t segment, bool queuedOnly) {
			return current->dispatcher.cancelAx25LinkTx(queuedOnly, AX25_LINK_CONTEXTS + segment);
		},
		[](uint8_t segment) {
			current->dispatcher.cancelAx25LinkTx(false, AX25_DIGI_REPLY_BASE + segment);
			current->dispatcher.cancelAx25LinkTx(false, AX25_DIGI_REPLY_BASE + segment + 1);
		},
		[] { return current->dispatcher.txAirtimeHeld(); },
	};
	ReviewRelayNode()
	{
		current = this;
		dispatcher.window = 3600000;
		begin(10);
		bank.setT3Interval(0);
		dispatcher.setAx25DigiRx([](const ax25_frame &frame, bool extended) {
			return current->bank.receive(frame, reviewRelay, extended, current->clock.now);
		});
	}
	void rx(bool forward, ax25_frame_type type, bool command, bool pf, uint8_t nr = 0, uint8_t ns = 0)
	{
		injectReviewFrame(*this, forward, type, command, pf, nr, true, ns);
	}
	void finishTx()
	{
		CHECK(radio.active);
		clock.now += radio.airtime;
		complete();
	}
	void advanceTo(uint32_t now)
	{
		CHECK(now >= clock.now);
		clock.now = now;
		dispatcher.loop();
		bank.expire(now);
	}
};
ReviewRelayNode *ReviewRelayNode::current;
}

TEST(review_ax25_drain_under_airtime, "REVIEW-AX25-21-30-004", "The 30-second relay drain bounds retention even while the next TX is legally paced") {
	for (uint16_t duty : {1U, 50U}) {
		ReviewRelayNode node;
		node.rx(true, AX25_SABM, true, true);
		CHECK(lastReviewTx(node).type == AX25_UA);
		node.finishTx();
		CHECK(lastReviewTx(node).type == AX25_SABM);
		node.finishTx();
		node.rx(false, AX25_UA, false, true);
		CHECK(node.bank[0].up().state() == State::Up && node.bank[0].down().state() == State::Up);

		node.rx(true, AX25_I, true, true);
		CHECK(lastReviewTx(node).type == AX25_I && lastReviewTx(node).send_sequence == 0);
		node.finishTx();
		CHECK(lastReviewTx(node).type == AX25_RR && lastReviewTx(node).receive_sequence == 1);
		node.finishTx();
		node.rx(false, AX25_RNR, false, false);
		node.rx(true, AX25_I, true, true, 0, 1);
		CHECK(node.bank[0].up().hasRxData() && node.bank[0].down().txOutstanding() == 1);

		node.dispatcher.tx_band = {902000000, 928000000, duty};
		node.clock.now += Ax25Link::T2Ms;
		node.bank.expire(node.clock.now);
		node.dispatcher.loop();
		CHECK(lastReviewTx(node).type == AX25_RNR && lastReviewTx(node).receive_sequence == 2 &&
		      lastReviewTx(node).poll_final);
		node.finishTx();
		const auto silence = ((node.radio.airtime + 1) * (1000U - duty) + duty - 1) / duty;
		const auto resume = node.clock.now + silence;
		const auto beforeDisc = node.radio.sent.size();
		const auto discReceived = ++node.clock.now;
		node.rx(true, AX25_DISC, true, true);

		// The peer clears RNR and acknowledges the first I. The relay can admit
		// the second I to the Dispatcher, but the radio is still paced.
		++node.clock.now;
		node.rx(false, AX25_RR, false, false, 1);
		CHECK(!node.bank[0].up().hasRxData() && node.bank[0].down().waitingForTx());
		CHECK(!node.bank[0].down().timerRunning() && node.txPool.used() == 1);
		CHECK(node.radio.sent.size() == beforeDisc);
		if (duty == 1) {
			const auto deadline = discReceived + Ax25Link::SetupRetryWindowMs;
			CHECK(resume > deadline);
			node.advanceTo(discReceived + Ax25Link::T1Ms);
			CHECK(node.bank[0].up().state() == State::Down);
			node.advanceTo(deadline - 1);
			CHECK(node.bank[0].down().state() == State::Up && node.txPool.used() == 1);
			CHECK(node.bank.nextWake(node.clock.now) == 1);
			node.advanceTo(deadline);
			CHECK(node.bank[0].down().state() == State::Disconnecting && node.txPool.used() == 0);
			CHECK(node.radio.sent.size() == beforeDisc && node.pool.getOutboundTotal() == 1);
			node.advanceTo(resume);
			CHECK(node.radio.sent.size() == beforeDisc + 1 && lastReviewTx(node).type == AX25_DISC);
		} else {
			node.advanceTo(resume);
			CHECK(node.radio.sent.size() == beforeDisc + 1 && lastReviewTx(node).type == AX25_UA);
			node.finishTx();
			node.advanceTo(node.clock.now + silence);
			const auto &bytes = node.radio.sent.back();
			ax25_frame forwarded{};
			CHECK(ax25_decode(bytes.data(), bytes.size(), &forwarded) == AX25_OK);
			CHECK(forwarded.control.type == AX25_I && forwarded.control.send_sequence == 1);
			CHECK(forwarded.information_length == sizeof(reviewData) &&
			      !memcmp(forwarded.information, reviewData, sizeof(reviewData)));
			node.finishTx();
			node.rx(false, AX25_RR, false, false, 2);
			CHECK(node.txPool.used() == 0);
			node.advanceTo(node.clock.now + silence);
			CHECK(lastReviewTx(node).type == AX25_DISC);
			CHECK(node.clock.now < discReceived + Ax25Link::SetupRetryWindowMs);
		}
		node.finishTx();
		node.rx(false, AX25_UA, false, true);
		CHECK(node.bank.active() == 0 && node.bank.buffered() == 0 && node.txPool.used() == 0);
		CHECK(node.pool.getFreeCount() == 32);
	}
}
