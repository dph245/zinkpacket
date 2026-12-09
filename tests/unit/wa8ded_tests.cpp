/* SPDX-License-Identifier: MIT */
#include "test.h"
#include <app/Wa8dedHost.h>
#include <deque>
#include <string>

namespace {
class TestStream : public Stream {
public:
	std::deque<uint8_t> in;
	std::vector<uint8_t> out;
	int room = 1024;
	int available() override { return in.size(); }
	int availableForWrite() override { return room - out.size(); }
	int peek() override { return in.empty() ? -1 : in.front(); }
	int read() override {
		const int value = peek();
		if (!in.empty()) in.pop_front();
		return value;
	}
	size_t write(uint8_t byte) override { return write(&byte, 1); }
	size_t write(const uint8_t *bytes, size_t length) override {
		CHECK(length <= size_t(availableForWrite()));
		out.insert(out.end(), bytes, bytes + length);
		return length;
	}
};

Ax25Links *activeLinks;
unsigned availableBlocks;
std::vector<uint8_t> radio;
const ax25_address local{{'L','O','C'}, 3, 1, false};
const ax25_address peer{{'P','E','E','R'}, 4, 2, false};

struct Fixture {
	TestStream stream;
	Ax25TxPool txPool;
	Ax25Links links{txPool, [](uint8_t, const ax25_frame &frame, bool, uint32_t) {
		uint8_t bytes[255];
		size_t length;
		CHECK(ax25_encode(&frame, bytes, sizeof(bytes), &length) == AX25_OK);
		radio.assign(bytes, bytes + length);
		return true;
	}, [](uint8_t, bool) { return true; }};
	Ax25Link &link = links[0];
	Wa8dedHost host{stream, links, [](const ax25_address &address) { return activeLinks->configure(address); },
		[]() { return availableBlocks; }};
	Fixture() { activeLinks = &links; availableBlocks = 256; radio.clear(); }
	void feed(std::initializer_list<uint8_t> bytes) {
		stream.in.insert(stream.in.end(), bytes);
		host.poll(100);
	}
	void cmd(uint8_t channel, const char *line) {
		const std::string text(line);
		stream.in.insert(stream.in.end(), {channel, 1, uint8_t(text.size() - 1)});
		stream.in.insert(stream.in.end(), text.begin(), text.end());
		host.poll(100);
	}
	void reply(std::initializer_list<uint8_t> expected) {
		CHECK(stream.out == std::vector<uint8_t>(expected));
		stream.out.clear();
	}
	void reply(uint8_t channel, uint8_t code, const char *text) {
		const std::string body(text);
		std::vector<uint8_t> expected{channel, code};
		expected.insert(expected.end(), body.begin(), body.end());
		expected.push_back(0);
		CHECK(stream.out == expected);
		stream.out.clear();
	}
	void enter() {
		feed({27, 'J', 'H', 'O', 'S', 'T', '1', 13});
		reply({'*'});
	}
	void incoming(ax25_frame_type type, bool command, const uint8_t *info = nullptr, size_t length = 0,
		      uint8_t ns = 0, ax25_address source = peer, uint8_t nr = 0, bool pf = true) {
		ax25_frame frame{};
		frame.address_count = 2;
		frame.addresses[0] = local;
		frame.addresses[1] = source;
		frame.addresses[0].address_flag = command;
		frame.addresses[1].address_flag = !command;
		frame.control.type = type;
		frame.control.poll_final = pf;
		frame.control.receive_sequence = nr;
		if (type == AX25_I) {
			frame.control.send_sequence = ns;
			frame.pid[0] = 0xf0;
			frame.pid_length = 1;
			frame.information = info;
			frame.information_length = length;
		}
		links.receive(frame, 100);
		host.observeLinks();
	}
};
}

TEST(wa8ded_boot, "UNIT-WA8DED-001", "Fragmented startup and WA8DED status, normal polling and terminal exit") {
	Fixture f;
	f.feed({27, 'E', '1', 13, 24, 27});
	f.reply({'*', '*', '*', '*'});
	f.feed({'J','H','O'});
	f.reply({});
	f.feed({'S','T','1',13, 0,1,0});
	f.reply({});
	f.feed({'G'});
	f.reply({0, 0});
	f.cmd(255, "G");
	f.reply({255, 0});
	f.cmd(0, "L");
	f.reply(0, 1, "0 0");
	f.cmd(1, "L");
	f.reply(1, 1, "0 0 0 0 0 0");
	f.cmd(1, "C");
	f.reply(1, 1, "CHANNEL NOT CONNECTED");
	f.cmd(0, "JHOST0");
	f.reply({0, 0});
	f.feed({27});
	f.reply({'*'});
}

TEST(wa8ded_link, "UNIT-WA8DED-002", "Host control uses the existing link and status events wait for a suitable poll") {
	Fixture f;
	f.enter();
	f.cmd(0, "I LOC-1");
	f.reply({0, 0});
	f.cmd(1, "I");
	f.reply(1, 1, "LOC-1");
	f.cmd(1, "C PEER-2");
	f.reply({1, 0});
	CHECK(radio[14] == 0x3f && f.link.state() == Ax25Link::State::Connecting);
	f.link.txComplete(true, 100);
	f.incoming(AX25_UA, false);
	f.cmd(1, "G0");
	f.reply({1, 0});
	f.cmd(1, "L");
	f.reply(1, 1, "1 0 0 0 0 4");
	f.cmd(1, "G1");
	f.reply(1, 3, "(1) CONNECTED to PEER-2");
	f.cmd(1, "D");
	f.reply({1, 0});
	CHECK(radio[14] == 0x53);
	f.link.txComplete(true, 100);
	f.incoming(AX25_UA, false);
	f.cmd(1, "G");
	f.reply(1, 3, "(1) DISCONNECTED fm PEER-2");
	f.cmd(1, "G");
	f.reply({1, 0});
}

TEST(wa8ded_maxframe, "UNIT-WA8DED-010", "XPacket can request MAXFRAME after connect on each channel") {
	Fixture f;
	f.enter();
	CHECK(f.links.configure(local));
	f.cmd(0, "O");
	f.reply(0, 1, "1");
	f.cmd(1, "C PEER-2");
	f.reply({1, 0});
	f.links[0].txComplete(true, 100);
	f.incoming(AX25_UA, false);
	f.cmd(1, "G");
	f.reply(1, 3, "(1) CONNECTED to PEER-2");
	f.feed({1, 1, 1, 'O', '2'});
	f.reply({1, 0});

	const ax25_address other{{'O','T','H','E','R'}, 5, 3, false};
	f.cmd(2, "C OTHER-3");
	f.reply({2, 0});
	f.links[1].txComplete(true, 100);
	f.incoming(AX25_UA, false, nullptr, 0, 0, other);
	f.cmd(2, "G");
	f.reply(2, 3, "(2) CONNECTED to OTHER-3");
	f.feed({2, 1, 1, 'O', '2'});
	f.reply({2, 0});
	f.cmd(2, "O 7");
	f.reply({2, 0});
	f.cmd(1, "O");
	f.reply(1, 1, "2");
	f.cmd(2, "O");
	f.reply(2, 1, "7");
	f.cmd(0, "O3");
	f.reply({0, 0});
	f.cmd(0, "O");
	f.reply(0, 1, "3");
	f.cmd(1, "O");
	f.reply(1, 1, "2");
	f.cmd(2, "O");
	f.reply(2, 1, "7");
	f.cmd(3, "O");
	f.reply(3, 1, "3");
	f.cmd(2, "O0");
	f.reply(2, 2, "INVALID PARAMETER");
	f.cmd(1, "O8");
	f.reply(1, 2, "INVALID PARAMETER");
	f.cmd(1, "O22");
	f.reply(1, 2, "INVALID PARAMETER");
	f.cmd(9, "O2");
	f.reply(9, 2, "INVALID CHANNEL");

	f.feed({2, 0, 0, 'A'});
	f.reply({2, 0});
	f.feed({2, 0, 0, 'B'});
	f.reply({2, 0});
	f.cmd(2, "L");
	f.reply(2, 1, "0 0 2 0 0 4");
	f.links[1].txComplete(true, 101);
	f.cmd(2, "L");
	f.reply(2, 1, "0 0 1 1 0 6");
	f.feed({1, 0, 0, 'C'});
	f.reply({1, 0});
	f.incoming(AX25_DISC, true, nullptr, 0, 0, other);
	f.links[1].txComplete(true, 102);
	f.cmd(2, "O");
	f.reply(2, 1, "3");
}

TEST(wa8ded_drain, "UNIT-WA8DED-011", "First D drains accepted data and a second D forces release") {
	for (auto completion : {AX25_RR, AX25_I, AX25_DISC}) {
		Fixture f;
		f.enter();
		CHECK(f.links.configure(local));
		f.incoming(AX25_SABM, true);
		f.link.txComplete(true, 101);
		f.cmd(1, "G");
		f.reply(1, 3, "(1) CONNECTED to PEER-2");
		f.feed({1, 0, 1, 'A', 'B'});
		f.reply({1, 0});
		CHECK(f.link.dataPending() && radio[14] == 0x00);

		f.cmd(1, "D");
		f.reply({1, 0});
		CHECK(f.link.state() == Ax25Link::State::Up && f.link.dataPending() && radio[14] == 0x00);
		f.feed({1, 0, 0, 'C'});
		f.reply(1, 2, "TNC BUSY - LINE IGNORED");
		if (completion == AX25_DISC) {
			f.cmd(1, "D");
			f.reply({1, 0});
		} else {
			f.link.txComplete(true, 102);
			CHECK(f.link.dataPending() && radio[14] == 0x00);
			f.incoming(AX25_RNR, false, nullptr, 0, 0, peer, 0, false);
			CHECK(f.link.state() == Ax25Link::State::Up && f.link.dataPending() && radio[14] == 0x00);
			const uint8_t reverse[] = {'R'};
			f.incoming(completion, completion == AX25_I, reverse, sizeof(reverse), 0, peer, 1, false);
		}
		CHECK(f.link.state() == Ax25Link::State::Disconnecting && !f.link.dataPending() && radio[14] == 0x53);
		CHECK(f.txPool.used() == 0 && f.txPool.sharedUsed() == 0);
		CHECK(f.link.dataReceived() == 0);
		f.link.txComplete(true, 103);
		f.incoming(AX25_UA, false);
		f.cmd(1, "G");
		f.reply(1, 3, "(1) DISCONNECTED fm PEER-2");
	}
}

TEST(wa8ded_reset_pending, "UNIT-WA8DED-019", "Peer reset aborts explicitly and frees TX credit while preserving acknowledged RX data") {
	Fixture f;
	f.enter();
	CHECK(f.links.configure(local));
	f.incoming(AX25_SABM, true);
	f.link.txComplete(true, 101);
	f.cmd(1, "G");
	f.reply(1, 3, "(1) CONNECTED to PEER-2");
	const uint8_t reverse[] = {'R'};
	f.incoming(AX25_I, true, reverse, sizeof(reverse));
	f.feed({1, 0, 0, 'A'});
	f.reply({1, 0});
	CHECK(f.txPool.used() == 1);
	f.incoming(AX25_SABM, true);
	CHECK(radio[14] == 0x1f && f.txPool.used() == 0);
	f.link.txComplete(true, 102);
	f.cmd(1, "G1");
	f.reply(1, 3, "(1) LINK FAILURE with PEER-2");
	f.cmd(1, "G0");
	f.reply({1, 7, 0, 'R'});
}

TEST(wa8ded_data, "UNIT-WA8DED-003", "Binary data remain opaque and one write requires capacity for its whole reply") {
	Fixture f;
	f.enter();
	CHECK(f.links.configure(local));
	f.incoming(AX25_SABM, true);
	f.link.txComplete(true, 101);
	const uint8_t data[] = {0, 0x1b, 0xc0, 0xff};
	f.incoming(AX25_I, true, data, sizeof(data));
	f.stream.room = 1;
	f.cmd(1, "G0");
	f.reply({});
	CHECK(f.link.hasRxData());
	f.stream.room = 1024;
	f.host.poll(100);
	f.reply({1, 7, 3, 0, 0x1b, 0xc0, 0xff});
	f.cmd(1, "G1");
	f.reply(1, 3, "(1) CONNECTED to PEER-2");
	f.feed({1, 0, 3, 0, 0x1b, 0xc0, 0xff});
	f.reply({1, 0});
	CHECK(radio.size() == 22 && radio[15] == 0xf0);
	CHECK(radio[16] == 0 && radio[17] == 0x1b && radio[18] == 0xc0 && radio[19] == 0xff);
	f.cmd(0, "@B");
	f.reply(0, 1, "256");
	f.feed({1, 0, 0, 'X'});
	f.reply(1, 2, "TNC BUSY - LINE IGNORED");
}

TEST(wa8ded_rx_after_disc, "UNIT-WA8DED-012", "Acknowledged receive data survive ordered, forced and remote disconnect") {
	enum class Release { Ordered, Forced, Remote };
	for (const auto release : {Release::Ordered, Release::Forced, Release::Remote}) {
		Fixture f;
		f.enter();
		CHECK(f.links.configure(local));
		f.incoming(AX25_SABM, true);
		f.link.txComplete(true, 101);
		f.cmd(1, "G1");
		f.reply(1, 3, "(1) CONNECTED to PEER-2");
		f.feed({1, 0, 0, 'A'});
		f.reply({1, 0});
		f.link.txComplete(true, 102);
		if (release != Release::Remote) {
			f.cmd(1, "D");
			f.reply({1, 0});
			CHECK(f.link.state() == Ax25Link::State::Up && f.link.dataPending());
		}

		const uint8_t reverse[] = {'R', 0x00, 0xff};
		f.incoming(AX25_I, true, reverse, sizeof(reverse));
		CHECK(radio[14] == 0x31 && f.link.rxSequence() == 1); // RR/F, N(R)=1
		f.incoming(AX25_I, true, reverse, sizeof(reverse), 1);
		CHECK(radio[14] == 0x35 && f.link.localIsBusy()); // RNR/F, N(R)=1
		if (release == Release::Remote) {
			f.incoming(AX25_DISC, true);
			CHECK(f.link.state() == Ax25Link::State::Releasing && radio[14] == 0x73);
		} else {
			if (release == Release::Ordered) f.incoming(AX25_RR, false, nullptr, 0, 0, peer, 1, false);
			else {
				f.cmd(1, "D");
				f.reply({1, 0});
			}
			CHECK(f.link.state() == Ax25Link::State::Disconnecting && radio[14] == 0x53);
		}
		CHECK(f.link.hasRxData());
		f.link.txComplete(true, 103);
		if (release == Release::Remote) f.host.observeLinks();
		else f.incoming(AX25_UA, false);
		CHECK(f.link.state() == Ax25Link::State::Down && !f.link.dataPending());
		const auto lastFrame = radio;
		f.cmd(1, "G");
		f.reply(1, 3, "(1) DISCONNECTED fm PEER-2");
		f.cmd(1, "G0");
		f.reply({1, 7, 2, 'R', 0x00, 0xff});
		f.cmd(1, "G");
		f.reply({1, 0});
		CHECK(radio == lastFrame);
	}
}

TEST(wa8ded_counts, "UNIT-WA8DED-004", "The full WA8DED count is consumed before rejecting overlength data") {
	Fixture f;
	f.enter();
	CHECK(f.links.configure(local));
	f.incoming(AX25_SABM, true);
	f.link.txComplete(true, 101);
	f.feed({1, 0, 255});
	for (int i = 0; i < 255; ++i) f.feed({0});
	f.reply({});
	f.feed({0});
	f.reply(1, 2, "FRAME TOO LONG");
	f.cmd(1, "G1");
	f.reply(1, 3, "(1) CONNECTED to PEER-2");
}

TEST(wa8ded_session_mailbox, "UNIT-WA8DED-005", "Unread data cannot cross a disconnect and a new peer on channel 1") {
	Fixture f;
	f.enter();
	CHECK(f.links.configure(local));
	f.incoming(AX25_SABM, true);
	f.link.txComplete(true, 101);
	f.cmd(1, "G");
	f.reply(1, 3, "(1) CONNECTED to PEER-2");
	const uint8_t oldData[] = {'A'};
	f.incoming(AX25_I, true, oldData, sizeof(oldData));
	f.incoming(AX25_DISC, true);
	f.link.txComplete(true, 102);
	f.host.observeLinks();
	const ax25_address next{{'N','E','X','T'}, 4, 3, false};
	f.incoming(AX25_SABM, true, nullptr, 0, 0, next);
	f.link.txComplete(true, 103);
	f.cmd(1, "G");
	f.reply(1, 3, "(1) DISCONNECTED fm PEER-2");
	f.cmd(1, "G");
	f.reply(1, 3, "(1) CONNECTED to NEXT-3");
	f.cmd(1, "G");
	f.reply({1, 0});
	const uint8_t newData[] = {'B'};
	f.incoming(AX25_I, true, newData, sizeof(newData), 0, next);
	f.cmd(1, "G");
	f.reply({1, 7, 0, 'B'});
}

TEST(wa8ded_local_busy, "UNIT-WA8DED-006", "Status L reports local busy until the host drains the data") {
	Fixture f;
	f.enter();
	CHECK(f.links.configure(local));
	f.incoming(AX25_SABM, true);
	f.link.txComplete(true, 101);
	const uint8_t data[] = {'A'};
	f.incoming(AX25_I, true, data, sizeof(data));
	f.incoming(AX25_I, true, data, sizeof(data), 1);
	f.cmd(1, "L");
	f.reply(1, 1, "1 1 0 0 0 7");
	f.cmd(1, "G0");
	f.reply({1, 7, 0, 'A'});
	f.cmd(1, "L");
	f.reply(1, 1, "1 0 0 0 0 4");
}


TEST(wa8ded_rej_local_busy, "UNIT-WA8DED-007", "Status L reports 13 when local busy overlaps an open REJ") {
	Fixture f;
	f.enter();
	CHECK(f.links.configure(local));
	f.incoming(AX25_SABM, true);
	f.link.txComplete(true, 101);
	const uint8_t payload[] = {'A'};
	f.incoming(AX25_I, true, payload, sizeof(payload), 0);
	f.incoming(AX25_I, true, payload, sizeof(payload), 2);
	ax25_frame response{};
	CHECK(ax25_decode(radio.data(), radio.size(), &response) == AX25_OK);
	CHECK(response.control.type == AX25_REJ);
	f.incoming(AX25_I, true, payload, sizeof(payload), 1);
	CHECK(ax25_decode(radio.data(), radio.size(), &response) == AX25_OK);
	CHECK(response.control.type == AX25_RNR && f.link.localIsBusy() && f.link.rxSequence() == 1);
	f.cmd(1, "L");
	f.reply(1, 1, "1 1 0 0 0 13");
}


TEST(wa8ded_connect_via, "UNIT-WA8DED-008", "Host C accepts an explicit VIA address and emits a routed SABM") {
	Fixture f;
	f.enter();
	CHECK(f.links.configure(local));
	f.cmd(1, "C PEER-2 VIA");
	f.reply(1, 2, "CANNOT CONNECT");
	f.cmd(1, "C PEER-2 VIA DIGI-7");
	f.reply({1, 0});
	ax25_frame frame{};
	CHECK(ax25_decode(radio.data(), radio.size(), &frame) == AX25_OK);
	CHECK(frame.control.type == AX25_SABM && frame.control.poll_final);
	CHECK(frame.address_count == 3 && frame.addresses[2].ssid == 7 && !frame.addresses[2].address_flag);
}

TEST(wa8ded_independent_channels, "UNIT-WA8DED-009", "Status and connected data use the selected WA8DED channel") {
	Fixture f;
	f.enter();
	CHECK(f.links.configure(local));
	f.cmd(0, "Y");
	f.reply(0, 1, "8");
	f.cmd(0, "Y8");
	f.reply({0, 0});
	f.cmd(0, "Y9");
	f.reply(0, 2, "INVALID PARAMETER");
	f.cmd(1, "C PEER-2");
	f.reply({1, 0});
	f.cmd(2, "C NEXT-3");
	f.reply({2, 0});
	f.links[0].txComplete(true, 100);
	f.links[1].txComplete(true, 100);
	const ax25_address next{{'N','E','X','T'}, 4, 3, false};
	f.incoming(AX25_UA, false);
	f.incoming(AX25_UA, false, nullptr, 0, 0, next);
	f.cmd(2, "G1");
	f.reply(2, 3, "(2) CONNECTED to NEXT-3");
	f.cmd(1, "G1");
	f.reply(1, 3, "(1) CONNECTED to PEER-2");
	const uint8_t one[] = {'a'}, two[] = {'b'};
	f.incoming(AX25_I, true, one, sizeof(one));
	f.incoming(AX25_I, true, two, sizeof(two), 0, next);
	f.cmd(2, "G0");
	f.reply({2, 7, 0, 'b'});
	f.cmd(1, "G0");
	f.reply({1, 7, 0, 'a'});
	f.feed({1, 0, 0, 'X'});
	f.reply({1, 0});
	f.cmd(1, "@B");
	f.reply(1, 1, "256");
	availableBlocks = 80;
	f.cmd(0, "@B");
	f.reply(0, 1, "80");
	f.cmd(1, "D");
	f.reply({1, 0});
	f.links[0].txComplete(true, 100);
	f.incoming(AX25_RR, false, nullptr, 0, 0, peer, 1, false);
	f.links[0].txComplete(true, 101);
	f.incoming(AX25_UA, false);
	f.cmd(1, "G1");
	f.reply(1, 3, "(1) DISCONNECTED fm PEER-2");
	f.cmd(2, "L");
	f.reply(2, 1, "0 0 0 0 0 4");
}

TEST(wa8ded_monitor_wire, "UNIT-WA8DED-013", "Channel zero emits WA8DED monitor headers and separate binary data") {
	Fixture f;
	f.enter();
	f.cmd(0, "M");
	f.reply(0, 1, "N");
	f.cmd(0, "M UISC");
	f.reply({0, 0});
	f.cmd(2, "M");
	f.reply(2, 1, "IUSC");
	f.cmd(0, "M IX");
	f.reply(0, 2, "INVALID PARAMETER");

	ax25_frame frame{};
	frame.address_count = 4;
	frame.addresses[0] = local;
	frame.addresses[1] = peer;
	frame.addresses[2] = {{'F','I','R','S','T'}, 5, 15, true};
	frame.addresses[3] = {{'L','A','S','T'}, 4, 0, true};
	frame.addresses[0].address_flag = true;
	frame.control = {AX25_I, 2, 5, true};
	frame.pid[0] = 0xff;
	frame.pid[1] = 0x42;
	frame.pid_length = 2;
	uint8_t payload[] = {0, 0xc0, 0xdb, 0xff};
	frame.information = payload;
	frame.information_length = sizeof(payload);
	f.host.observeFrame(frame, false);
	payload[0] = 0xff;
	frame.addresses[0].address_flag = false;
	frame.addresses[1].address_flag = true;
	frame.control = {AX25_RR, 0, 5, true};
	frame.pid_length = frame.information_length = 0;
	f.host.observeFrame(frame, true);

	f.cmd(0, "L");
	f.reply(0, 1, "0 2");
	f.cmd(1, "G");
	f.reply({1, 0});
	f.cmd(0, "G1");
	f.reply({0, 0});
	f.cmd(0, "G0");
	f.reply(0, 5, "fm PEER-2 to LOC-1 via FIRST-15 LAST* ctl I25 P pid FF42 rx");
	f.cmd(0, "G");
	f.reply({0, 6, 3, 0, 0xc0, 0xdb, 0xff});
	f.cmd(0, "G");
	f.reply(0, 4, "fm PEER-2 to LOC-1 via FIRST-15 LAST* ctl RR5 F tx");
	f.cmd(0, "G");
	f.reply({0, 0});
}

TEST(wa8ded_monitor_filter, "UNIT-WA8DED-014", "Monitor class flags, connected override and mode transitions are independent of link delivery") {
	Fixture f;
	f.enter();
	CHECK(f.links.configure(local));
	f.cmd(0, "M U");
	f.reply({0, 0});
	ax25_frame frame{};
	frame.address_count = 2;
	frame.addresses[0] = local;
	frame.addresses[1] = peer;
	frame.control.type = AX25_SABM;
	f.host.observeFrame(frame, false);
	frame.control.type = AX25_I;
	f.host.observeFrame(frame, false);
	frame.control.type = AX25_UI;
	frame.pid[0] = 0xf0;
	frame.pid_length = 1;
	f.host.observeFrame(frame, false);
	f.cmd(0, "G");
	f.reply(0, 4, "fm PEER-2 to LOC-1 ctl UI pid F0 rx"); // Empty UI has no second response.
	f.cmd(0, "G");
	f.reply({0, 0});

	f.incoming(AX25_SABM, true);
	f.link.txComplete(true, 101);
	f.host.observeFrame(frame, false);
	f.cmd(0, "G");
	f.reply({0, 0});
	f.cmd(0, "M SC");
	f.reply({0, 0});
	f.host.observeFrame(frame, false);
	frame.control.type = AX25_DISC;
	frame.pid_length = 0;
	f.host.observeFrame(frame, true);
	f.cmd(0, "G");
	f.reply(0, 4, "fm PEER-2 to LOC-1 ctl DISC tx");
	f.cmd(0, "G");
	f.reply({0, 0});

	f.cmd(0, "M IC");
	f.reply({0, 0});
	const uint8_t info[] = {'A'};
	f.incoming(AX25_I, true, info, sizeof(info));
	frame.control.type = AX25_I;
	frame.pid_length = 1;
	frame.information = info;
	frame.information_length = sizeof(info);
	f.host.observeFrame(frame, false);
	f.cmd(0, "G");
	f.reply(0, 5, "fm PEER-2 to LOC-1 ctl I00 pid F0 rx");
	f.cmd(1, "G0");
	f.reply({1, 7, 0, 'A'});
	f.host.observeFrame(frame, false);
	f.cmd(0, "MN");
	f.reply({0, 0});
	f.cmd(0, "G");
	f.reply({0, 6, 0, 'A'}); // An already advertised body is still delivered.
	f.host.observeFrame(frame, false);
	f.cmd(0, "G");
	f.reply({0, 0});
	f.host.reset();
	f.enter();
	f.cmd(0, "M");
	f.reply(0, 1, "N");
}

TEST(wa8ded_monitor_overflow, "UNIT-WA8DED-015", "Full monitor FIFO preserves advertised data and UART replies wait for capacity") {
	Fixture f;
	f.enter();
	f.cmd(0, "MS");
	f.reply({0, 0});
	ax25_frame frame{};
	frame.address_count = 2;
	frame.addresses[0] = local;
	frame.addresses[1] = peer;
	frame.control.type = AX25_TEST;
	uint8_t payload[AX25_MAX_FRAME_SIZE - AX25_MIN_FRAME_SIZE]{};
	frame.information = payload;
	frame.information_length = sizeof(payload);
	f.host.observeFrame(frame, false);
	f.cmd(0, "G");
	f.reply(0, 5, "fm PEER-2 to LOC-1 ctl TEST rx");
	for (uint8_t marker = 1; marker <= 8; ++marker) {
		payload[0] = marker;
		frame.information_length = 1;
		f.host.observeFrame(frame, false);
	}
	f.cmd(0, "L");
	f.reply(0, 1, "0 4");
	f.stream.room = sizeof(payload) + 2;
	f.cmd(0, "G");
	f.reply({});
	f.stream.room = sizeof(payload) + 3;
	f.host.poll(100);
	CHECK(f.stream.out.size() == sizeof(payload) + 3);
	CHECK(f.stream.out[0] == 0 && f.stream.out[1] == 6 && f.stream.out[2] == sizeof(payload) - 1);
	for (size_t i = 3; i < f.stream.out.size(); ++i) CHECK(f.stream.out[i] == 0);
	f.stream.out.clear();
	for (uint8_t marker = 1; marker <= 3; ++marker) {
		f.cmd(0, "G");
		f.reply(0, 5, "fm PEER-2 to LOC-1 ctl TEST rx");
		f.cmd(0, "G");
		f.reply({0, 6, 0, marker});
	}
	f.cmd(0, "G");
	f.reply({0, 0});
}

TEST(wa8ded_extended_poll, "UNIT-WA8DED-016", "Extended poll lists monitor, status and unread data without consuming them") {
	Fixture f;
	f.enter();
	CHECK(f.links.configure(local));
	f.cmd(255, "G");
	f.reply({255, 0});
	f.cmd(255, "G1");
	f.reply(255, 2, "INVALID CHANNEL");
	f.feed({255, 255, 1, 0, 'G'});
	f.reply(255, 2, "INVALID CHANNEL");
	f.cmd(9, "I PROBE");
	f.reply(9, 2, "INVALID CHANNEL");
	f.cmd(0, "I");
	f.reply(0, 1, "LOC-1");

	f.cmd(8, "C PEER-2");
	f.reply({8, 0});
	f.links[7].txComplete(true, 101);
	f.incoming(AX25_UA, false);
	const uint8_t payload[] = {'A'};
	f.incoming(AX25_I, true, payload, sizeof(payload));
	f.cmd(0, "M UC");
	f.reply({0, 0});
	ax25_frame ui{};
	ui.address_count = 2;
	ui.addresses[0] = local;
	ui.addresses[1] = peer;
	ui.control.type = AX25_UI;
	ui.information = payload;
	ui.information_length = sizeof(payload);
	f.host.observeFrame(ui, false);
	f.cmd(255, "G");
	f.reply({255, 1, 1, 9, 0});
	f.cmd(8, "G1");
	f.reply(8, 3, "(8) CONNECTED to PEER-2");
	f.cmd(0, "G");
	f.reply(0, 5, "fm PEER-2 to LOC-1 ctl UI rx");
	f.cmd(255, "G");
	f.reply({255, 1, 1, 9, 0});
	f.cmd(8, "G0");
	f.reply({8, 7, 0, 'A'});
	f.cmd(255, "G");
	f.reply({255, 1, 1, 0});
	f.cmd(0, "G");
	f.reply({0, 6, 0, 'A'});
	f.cmd(255, "G");
	f.reply({255, 0});
}

TEST(wa8ded_connect_text, "UNIT-WA8DED-017", "CTEXT survives disabling and host exit and is sent after incoming UA once") {
	for (const auto *mode : {"U0", "U1", "U2"}) {
		Fixture f;
		f.enter();
		CHECK(f.links.configure(local));
		f.cmd(0, "U");
		f.reply(0, 1, "");
		f.cmd(0, "U 1 Welcome to LOC-1");
		f.reply({0, 0});
		f.cmd(0, "U0");
		f.reply({0, 0});
		f.cmd(0, "U 0 changed");
		f.reply(0, 2, "INVALID PARAMETER");
		f.cmd(0, "U12");
		f.reply(0, 2, "INVALID PARAMETER");
		f.cmd(0, "U");
		f.reply(0, 1, "Welcome to LOC-1");
		f.cmd(0, mode);
		f.reply({0, 0});
		f.cmd(0, "JHOST0");
		f.reply({0, 0});

		f.incoming(AX25_SABM, true);
		f.host.sendConnectTexts();
		CHECK(radio[14] == 0x73 && !f.link.dataPending());
		f.link.txComplete(true, 101);
		f.host.observeLinks();
		f.host.sendConnectTexts();
		if (mode[1] == '0') CHECK(!f.link.dataPending() && radio[14] == 0x73);
		else {
			CHECK(f.link.dataPending() && radio[14] == 0 && radio[15] == 0xf0);
			CHECK(std::string(radio.begin() + 16, radio.end() - 2) == "Welcome to LOC-1");
			f.link.txComplete(true, 102);
			f.incoming(AX25_RR, false, nullptr, 0, 0, peer, 1, false);
		}
		f.host.sendConnectTexts();
		CHECK(!f.link.dataPending());
		f.incoming(AX25_SABM, true);
		f.link.txComplete(true, 103);
		f.host.observeLinks();
		f.host.sendConnectTexts();
		CHECK(radio[14] == 0x73 && !f.link.dataPending());
	}

	Fixture f;
	f.enter();
	CHECK(f.links.configure(local));
	f.cmd(0, "U1 Welcome");
	f.reply({0, 0});
	f.cmd(1, "C PEER-2");
	f.reply({1, 0});
	f.link.txComplete(true, 101);
	f.incoming(AX25_UA, false);
	f.host.sendConnectTexts();
	CHECK(!f.link.dataPending() && radio[14] == 0x3f);
}

TEST(wa8ded_t3, "UNIT-WA8DED-018", "WA8DED @T3 reads and sets the link-bank interval in ten-millisecond units") {
	Fixture f;
	f.enter();
	f.cmd(0, "@T3");
	f.reply(0, 1, "18000");
	f.cmd(0, "@T3 65536");
	f.reply(0, 2, "INVALID PARAMETER");
	f.cmd(0, "@T3 -1");
	f.reply(0, 2, "INVALID PARAMETER");
	f.cmd(0, "@T3 1s");
	f.reply(0, 2, "INVALID PARAMETER");
	f.cmd(0, "@T3 1250");
	f.reply({0, 0});
	f.cmd(4, "@T3");
	f.reply(4, 1, "1250");
	CHECK(f.links.configure(local));
	f.incoming(AX25_SABM, true);
	f.link.txComplete(true, 101);
	CHECK(f.links.nextWake(101) == 12500);
	f.cmd(0, "@T3 0");
	f.reply({0, 0});
	CHECK(f.links.nextWake(101) == Ax25Link::NoWake);
}
