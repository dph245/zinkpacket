/* SPDX-License-Identifier: MIT */
#include "test.h"
#include <app/Ax25Link.h>
#include <optional>

namespace {
using State = Ax25Link::State;
using Result = Ax25Link::Result;
const ax25_address local{{'L', 'O', 'C'}, 3, 1, false};
const ax25_address peer{{'P', 'E', 'E', 'R'}, 4, 2, false};
const ax25_address other{{'O', 'T', 'H'}, 3, 3, false};
std::vector<ax25_frame> outgoing;
std::vector<std::vector<uint8_t>> outgoingData;
unsigned cancelled;
bool queueAvailable;
bool inRadio;

Ax25TxPool txPool;

struct TestLink : Ax25Link {
	explicit TestLink(bool makeConnected = false);
};

TestLink link() { return TestLink(); }

ax25_frame inbound(ax25_frame_type type, bool command, bool pf, ax25_address source = peer)
{
	ax25_frame frame{};
	frame.address_count = 2;
	frame.addresses[0] = local;
	frame.addresses[1] = source;
	frame.addresses[0].address_flag = command;
	frame.addresses[1].address_flag = !command;
	frame.control.type = type;
	frame.control.poll_final = pf;
	return frame;
}

void checkReply(ax25_frame_type type, bool pf, uint8_t ssid)
{
	auto &frame = outgoing.back();
	CHECK(frame.address_count == 2 && frame.addresses[0].ssid == ssid && frame.addresses[1].ssid == local.ssid);
	CHECK(!frame.addresses[0].address_flag && frame.addresses[1].address_flag);
	CHECK(frame.control.type == type && frame.control.poll_final == pf);
}

const uint8_t payload[] = {0, 0xc0, 0xdb, 0xff};

ax25_frame information(uint8_t ns, uint8_t nr = 0, bool poll = false)
{
	auto frame = inbound(AX25_I, true, poll);
	frame.control.send_sequence = ns;
	frame.control.receive_sequence = nr;
	frame.pid[0] = 0xf0;
	frame.pid_length = 1;
	frame.information = payload;
	frame.information_length = sizeof(payload);
	return frame;
}

ax25_frame supervisory(ax25_frame_type type, uint8_t nr, bool pf = false, bool command = false)
{
	auto frame = inbound(type, command, pf);
	frame.control.receive_sequence = nr;
	return frame;
}

TestLink::TestLink(bool makeConnected)
	: Ax25Link(txPool, [](uint8_t, const ax25_frame &frame, bool tracked, uint32_t lifetime) {
		CHECK(tracked == (frame.addresses[0].address_flag || lifetime));
		if (!queueAvailable) return false;
		outgoing.push_back(frame);
		outgoingData.emplace_back();
		if (frame.information_length) {
			outgoingData.back().assign(frame.information, frame.information + frame.information_length);
		}
		return true;
	}, [](uint8_t, bool queuedOnly) {
		if (queuedOnly && inRadio) return false;
		++cancelled;
		return true;
	})
{
	outgoing.clear();
	outgoingData.clear();
	cancelled = 0;
	queueAvailable = true;
	inRadio = false;
	CHECK(configure(::local));
	if (makeConnected) {
		receive(inbound(AX25_SABM, true, true), 0);
		txComplete(true, 1);
		CHECK(state() == State::Up);
		outgoing.clear();
	}
}

TestLink connected() { return TestLink(true); }
}

TEST(ax25_link_outgoing, "UNIT-AX25-LINK-001", "Outgoing setup and release require a matching Final after TX") {
	auto a = link();
	CHECK(a.connect(peer) && a.waitingForTx());
	CHECK(outgoing.at(0).control.type == AX25_SABM && outgoing.at(0).control.poll_final);
	a.receive(inbound(AX25_UA, false, true), 0);
	CHECK(a.state() == State::Connecting && !a.timerRunning());
	a.txComplete(true, 4000);
	CHECK(a.remaining(4001) == 9999 && a.attempts() == 1);
	a.receive(inbound(AX25_UA, false, false), 0);
	a.receive(inbound(AX25_DM, false, true, other), 0);
	a.receive(inbound(AX25_UA, true, true), 0);
	CHECK(a.state() == State::Connecting && a.timerRunning());
	a.receive(inbound(AX25_UA, false, true), 0);
	CHECK(a.state() == State::Up && !a.timerRunning());
	CHECK(a.disconnect() && outgoing.back().control.type == AX25_DISC && outgoing.back().control.poll_final);
	a.txComplete(true, 7000);
	a.receive(inbound(AX25_DM, false, true), 0);
	CHECK(a.state() == State::Down && a.result() == Result::Released && !a.timerRunning());
}

TEST(ax25_link_incoming, "UNIT-AX25-LINK-002", "One direct peer, mirrored P/F, duplicate SABM and DM when busy or down") {
	auto a = link();
	auto via = inbound(AX25_SABM, true, true);
	via.address_count = 3;
	a.receive(via, 0);
	auto wrong = inbound(AX25_SABM, true, true);
	wrong.addresses[0].ssid = 4;
	a.receive(wrong, 0);
	CHECK(outgoing.empty());
	a.receive(inbound(AX25_DISC, true, false), 0);
	checkReply(AX25_DM, false, peer.ssid);
	a.receive(inbound(AX25_SABM, true, false), 0);
	checkReply(AX25_UA, false, peer.ssid);
	CHECK(a.state() == State::Accepting);
	a.txComplete(true, 1);
	CHECK(a.state() == State::Up && !a.configure({}) && !a.connect(other));
	a.receive(inbound(AX25_SABM, true, true), 0);
	checkReply(AX25_UA, true, peer.ssid);
	a.receive(inbound(AX25_SABM, true, true, other), 0);
	checkReply(AX25_DM, true, other.ssid);
	a.receive(inbound(AX25_DISC, true, true), 0);
	checkReply(AX25_UA, true, peer.ssid);
	CHECK(a.state() == State::Releasing);
	a.txComplete(true, 1);
	CHECK(a.state() == State::Down && a.result() == Result::Released);
	a.receive(inbound(AX25_DISC, true, true), 0);
	checkReply(AX25_DM, true, peer.ssid);
}

TEST(ax25_link_retry, "UNIT-AX25-LINK-003", "T1 waits for TX_DONE, handles clock wrap and permits N2 retransmissions") {
	for (const bool release : {false, true}) {
		auto a = link();
		if (release) {
			a.receive(inbound(AX25_SABM, true, true), 0);
			a.txComplete(true, 1);
		}
		CHECK(release ? a.disconnect() : a.connect(peer));
		const auto type = release ? AX25_DISC : AX25_SABM;
		const auto before = outgoing.size() - 1;
		uint32_t now = UINT32_MAX - 1000;
		for (unsigned attempt = 0; attempt <= Ax25Link::N2; ++attempt) {
			a.expire(now);
			CHECK(a.waitingForTx() && !a.timerRunning());
			CHECK(outgoing.size() == before + attempt + 1 && outgoing.back().control.type == type);
			a.txComplete(true, now);
			a.expire(now + Ax25Link::T1Ms - 1);
			CHECK(a.timerRunning() && a.attempts() == attempt + 1);
			a.expire(now + Ax25Link::T1Ms);
			now += Ax25Link::T1Ms + 7000;
		}
		CHECK(a.state() == State::Down && a.result() == Result::Timeout && !a.timerRunning());
	}
}

TEST(ax25_link_late_reply, "UNIT-AX25-LINK-004", "Crossed SABM, late Final cancels unsent retry, TX failure stays distinct") {
	auto a = link();
	CHECK(a.connect(peer));
	a.receive(inbound(AX25_SABM, true, true), 0);
	checkReply(AX25_UA, true, peer.ssid);
	CHECK(a.state() == State::Connecting);
	a.txComplete(true, 0);
	a.expire(Ax25Link::T1Ms);
	CHECK(a.waitingForTx());
	a.receive(inbound(AX25_DM, false, true), 0);
	CHECK(a.state() == State::Down && a.result() == Result::Refused && cancelled == 1);
	CHECK(a.connect(peer));
	a.txComplete(false, 0);
	CHECK(a.state() == State::Down && a.result() == Result::TxFailed && !a.timerRunning());
	queueAvailable = false;
	a.receive(inbound(AX25_SABM, true, true), 0);
	CHECK(a.state() == State::Accepting && !a.connect(peer));
	a.expire(Ax25Link::SetupRetryWindowMs);
	CHECK(a.state() == State::Down && a.result() == Result::Timeout);
}

TEST(ax25_data_window, "UNIT-AX25-DATA-001", "MAXFRAME one and modulo-8 transmit wrap with valid N(R) only") {
	auto a = connected();
	for (uint32_t i = 0; i < 9; ++i) {
		const uint8_t ns = i & 7;
		const uint8_t nr = (i + 1) & 7;
		CHECK(a.sendData(payload, sizeof(payload)));
		CHECK(!a.sendData(payload, sizeof(payload)) && a.waitingForTx());
		CHECK(outgoing.back().control.type == AX25_I && outgoing.back().control.send_sequence == ns);
		CHECK(outgoing.back().pid[0] == 0xf0);
		a.receive(supervisory(AX25_RR, nr), i); // cannot acknowledge an unsent I frame
		CHECK(a.txAcknowledged() == ns && a.txSequence() == ns && !a.timerRunning());
		a.txComplete(true, i);
		CHECK(a.txSequence() == nr && a.remaining(i) == Ax25Link::T1Ms);
		a.receive(supervisory(AX25_RR, (nr + 1) & 7), i);
		CHECK(a.dataPending() && a.txAcknowledged() == ns);
		a.receive(supervisory(AX25_RR, nr), i);
		CHECK(!a.dataPending() && a.txAcknowledged() == nr && !a.timerRunning());
	}
	CHECK(a.dataSent() == 9 && a.dataRepeated() == 0);
}

TEST(ax25_data_cumulative, "UNIT-AX25-DATA-008", "Seven queued I frames use a cumulative modulo-8 window and keep the oldest T1") {
	auto a = connected();
	a.setMaxFrame(7);
	for (uint8_t i = 0; i < 7; ++i) CHECK(a.sendData(&i, 1));
	CHECK(a.txBuffered() == 7 && a.txOutstanding() == 0);
	CHECK(!a.sendData(payload, sizeof(payload)));
	a.receive(supervisory(AX25_RR, 1), 2);
	CHECK(a.txOutstanding() == 0 && a.txBuffered() == 7);
	for (uint8_t i = 0; i < 7; ++i) {
		CHECK(outgoing.back().control.send_sequence == i);
		CHECK(outgoingData.back() == std::vector<uint8_t>{i});
		a.txComplete(true, 10 + i);
	}
	CHECK(a.remaining(16) == Ax25Link::T1Ms - 6);
	a.receive(supervisory(AX25_RR, 6), 20);
	CHECK(a.txOutstanding() == 1 && a.txBuffered() == 1);
	for (uint8_t i = 7; i < 9; ++i) CHECK(a.sendData(&i, 1));
	a.receive(supervisory(AX25_RR, 0), 21); // N(S)=7 has not completed TX
	CHECK(a.txAcknowledged() == 6);
	a.txComplete(true, 30);
	CHECK(a.txSequence() == 0 && outgoing.back().control.send_sequence == 0);
	CHECK(outgoingData.back() == std::vector<uint8_t>{8});
	a.receive(information(0, 0), 31); // cumulative piggybacked ACK across wrap
	CHECK(a.txBuffered() == 1 && a.txOutstanding() == 0 && a.hasRxData());
	a.txComplete(true, 32);
	a.receive(supervisory(AX25_RR, 1), 33);
	CHECK(!a.dataPending() && !a.timerRunning());
}

TEST(ax25_data_replay_window, "UNIT-AX25-DATA-009", "REJ and T1 Final replay only unacknowledged I frames before sending new data") {
	auto a = connected();
	a.setMaxFrame(7);
	for (uint8_t i = 0; i < 5; ++i) CHECK(a.sendData(&i, 1));
	for (uint8_t i = 0; i < 4; ++i) a.txComplete(true, 10 + i);
	CHECK(outgoing.back().control.send_sequence == 4);
	a.receive(supervisory(AX25_REJ, 1), 14);
	CHECK(cancelled == 1 && outgoing.back().control.send_sequence == 1);
	a.receive(supervisory(AX25_RR, 2), 15); // ACK cancels the queued retry only
	CHECK(cancelled == 2 && outgoing.back().control.send_sequence == 2);
	a.txComplete(true, 16);
	CHECK(outgoing.back().control.send_sequence == 3);
	a.receive(supervisory(AX25_RNR, 3), 17);
	CHECK(cancelled == 3 && a.peerIsBusy() && !a.waitingForTx());
	a.expire(17 + Ax25Link::T1Ms);
	CHECK(outgoing.back().control.type == AX25_RR && outgoing.back().control.poll_final);
	a.txComplete(true, 10020);
	a.receive(supervisory(AX25_RNR, 3, true), 10021);
	CHECK(a.peerIsBusy() && !a.waitingForTx() && a.txOutstanding() == 1);
	a.receive(supervisory(AX25_RR, 3), 10022);
	CHECK(outgoing.back().control.send_sequence == 3 && outgoingData.back() == std::vector<uint8_t>{3});
	a.txComplete(true, 10023);
	CHECK(outgoing.back().control.send_sequence == 4 && outgoingData.back() == std::vector<uint8_t>{4});
	a.txComplete(true, 10024);
	CHECK(a.txOutstanding() == 2 && a.dataRepeated() == 2);
	a.expire(10023 + Ax25Link::T1Ms);
	a.txComplete(true, 20024);
	a.receive(supervisory(AX25_RR, 4, true), 20025);
	CHECK(outgoing.back().control.send_sequence == 4 && a.txOutstanding() == 1);
	a.txComplete(true, 20026);
	a.receive(supervisory(AX25_RR, 5), 20027);
	CHECK(!a.dataPending() && a.dataRepeated() == 3);
}

TEST(ax25_data_queued_drain, "UNIT-AX25-DATA-010", "A lowered window and local queue pressure preserve accepted data until an ordered DISC") {
	auto a = connected();
	a.setMaxFrame(3);
	for (uint8_t i = 0; i < 3; ++i) CHECK(a.sendData(&i, 1));
	a.setMaxFrame(2);
	queueAvailable = false;
	a.txComplete(true, 10);
	CHECK(a.txBuffered() == 3 && a.txOutstanding() == 1 && !a.waitingForTx());
	CHECK(a.nextWake(10) == Ax25Link::T2Ms);
	queueAvailable = true;
	a.expire(10 + Ax25Link::T2Ms);
	a.txComplete(true, 1011);
	CHECK(a.txOutstanding() == 2 && !a.waitingForTx());
	CHECK(a.disconnectAfterData() && !a.canSendData());
	a.receive(supervisory(AX25_RR, 2), 1012);
	CHECK(outgoing.back().control.type == AX25_I && outgoing.back().control.send_sequence == 2);
	a.txComplete(true, 1013);
	a.receive(supervisory(AX25_RR, 3), 1014);
	CHECK(outgoing.back().control.type == AX25_DISC && a.state() == State::Disconnecting);
}

TEST(ax25_data_oldest_t1, "UNIT-AX25-DATA-011", "An expired oldest T1 replaces a newer queued I but awaits an in-flight TX result") {
	for (const bool started : {false, true}) {
		auto a = connected();
		a.setMaxFrame(2);
		CHECK(a.sendData(payload, sizeof(payload)));
		CHECK(a.sendData(payload, sizeof(payload)));
		a.txComplete(true, 10);
		CHECK(a.nextWake(10) == Ax25Link::T1Ms);
		inRadio = started;
		const auto deadline = 10 + Ax25Link::T1Ms;
		a.expire(deadline);
		if (started) {
			CHECK(a.nextWake(deadline) == Ax25Link::NoWake);
			CHECK(a.waitingForTx() && cancelled == 0);
			a.txComplete(true, deadline + 1);
			CHECK(a.nextWake(deadline + 1) == 0);
			a.expire(deadline + 1);
		} else {
			CHECK(cancelled == 1 && a.txSequence() == 1);
		}
		CHECK(outgoing.back().control.type == AX25_RR && outgoing.back().control.poll_final);
		a.txComplete(true, deadline + 2);
		a.receive(supervisory(AX25_RR, 1, true), deadline + 3);
		CHECK(outgoing.back().control.type == AX25_I && outgoing.back().control.send_sequence == 1);
		CHECK(a.txOutstanding() == unsigned(started));
	}
}

TEST(ax25_data_rx, "UNIT-AX25-DATA-002", "T2, one delivery per N(S), REJ exception and RNR until the mailbox is drained") {
	auto a = connected();
	const uint32_t first = UINT32_MAX - 100;
	a.receive(information(0), first);
	CHECK(a.dataReceived() == 1 && a.rxSequence() == 1 && outgoing.empty());
	CHECK(a.nextWake(first) == Ax25Link::T2Ms);
	a.expire(first + Ax25Link::T2Ms - 1);
	CHECK(outgoing.empty());
	a.expire(first + Ax25Link::T2Ms);
	checkReply(AX25_RR, false, peer.ssid);
	CHECK(outgoing.back().control.receive_sequence == 1);

	a.receive(information(0, 0, true), 1100);
	checkReply(AX25_RR, true, peer.ssid);
	CHECK(a.duplicates() == 1 && a.dataReceived() == 1);
	a.receive(information(2), 1200);
	checkReply(AX25_REJ, false, peer.ssid);
	const auto count = outgoing.size();
	a.receive(information(2), 1300);
	CHECK(outgoing.size() == count);
	a.receive(information(1), 1400);
	checkReply(AX25_RNR, false, peer.ssid);
	CHECK(a.rxSequence() == 1);
	a.receive(supervisory(AX25_RR, 0, true, true), 1450);
	checkReply(AX25_RNR, true, peer.ssid);

	uint8_t bytes[2];
	size_t length;
	bool more;
	CHECK(a.readData(bytes, sizeof(bytes), length, more, 1500) && more);
	CHECK(length == 2 && bytes[0] == 0 && bytes[1] == 0xc0);
	CHECK(a.readData(bytes, sizeof(bytes), length, more, 1600) && !more);
	CHECK(length == 2 && bytes[0] == 0xdb && bytes[1] == 0xff);
	checkReply(AX25_RR, false, peer.ssid);
	CHECK(!a.readData(bytes, sizeof(bytes), length, more, 1700));
	a.receive(information(1), 1800);
	CHECK(a.rxSequence() == 2 && a.dataReceived() == 2);
}

TEST(ax25_data_recovery, "UNIT-AX25-DATA-003", "Poll after T1, retransmit missing I after Final and retain N(S)") {
	auto a = connected();
	CHECK(a.sendData(payload, sizeof(payload)));
	a.expire(Ax25Link::T1Ms + 1);
	CHECK(a.waitingForTx() && outgoing.size() == 1);
	a.txComplete(true, 20000);
	a.expire(20000 + Ax25Link::T1Ms);
	CHECK(outgoing.back().control.type == AX25_RR && outgoing.back().control.poll_final);
	a.receive(supervisory(AX25_RR, 0, true), 31000); // poll not sent yet
	CHECK(outgoing.size() == 2 && !a.timerRunning());
	a.txComplete(true, 32000);
	a.receive(supervisory(AX25_RR, 0, true), 33000);
	CHECK(outgoing.back().control.type == AX25_I && outgoing.back().control.send_sequence == 0);
	CHECK(a.txSequence() == 1 && !a.timerRunning() && a.waitingForTx());
	a.txComplete(true, 34000);
	CHECK(a.dataRepeated() == 1 && a.dataSent() == 2 && a.txSequence() == 1);
	a.receive(supervisory(AX25_RR, 1), 35000);
	CHECK(!a.dataPending() && !a.timerRunning());
}

TEST(ax25_data_busy_and_rej, "UNIT-AX25-DATA-004", "RNR suppresses I until ready, and REJ requests the outstanding I") {
	auto a = connected();
	CHECK(a.sendData(payload, sizeof(payload)));
	a.txComplete(true, 1);
	a.receive(supervisory(AX25_RNR, 1), 10);
	CHECK(a.peerIsBusy() && !a.dataPending());
	CHECK(a.sendData(payload, sizeof(payload)));
	CHECK(outgoing.back().control.type == AX25_RR);
	a.txComplete(true, 100);
	a.receive(supervisory(AX25_RNR, 1, true), 200);
	CHECK(a.dataPending() && a.txSequence() == 1 && a.nextWake(200) == Ax25Link::T1Ms - 100);
	a.receive(supervisory(AX25_RR, 1), 300);
	CHECK(!a.peerIsBusy() && outgoing.back().control.type == AX25_I);
	CHECK(outgoing.back().control.send_sequence == 1);
	a.txComplete(true, 400);
	a.receive(supervisory(AX25_REJ, 1), 500);
	CHECK(outgoing.back().control.type == AX25_I && outgoing.back().control.send_sequence == 1);
	a.receive(supervisory(AX25_RR, 2), 600); // original I was accepted, retry still in CAD
	CHECK(!a.dataPending() && !a.waitingForTx() && cancelled == 1);
}

TEST(ax25_data_n2, "UNIT-AX25-DATA-005", "N2 limits recovery polls, and an unavailable response queue preserves T2") {
	auto a = connected();
	a.receive(information(0), 0);
	queueAvailable = false;
	a.expire(Ax25Link::T2Ms);
	CHECK(outgoing.empty() && a.nextWake(Ax25Link::T2Ms) == Ax25Link::T2Ms);
	queueAvailable = true;
	a.expire(2 * Ax25Link::T2Ms);
	checkReply(AX25_RR, false, peer.ssid);
	CHECK(a.sendData(payload, sizeof(payload)));
	uint32_t now = 5000;
	a.txComplete(true, now);
	for (unsigned i = 0; i < Ax25Link::N2; ++i) {
		now += Ax25Link::T1Ms;
		a.expire(now);
		CHECK(outgoing.back().control.type == AX25_RR && outgoing.back().control.poll_final);
		CHECK(!a.timerRunning() && a.waitingForTx());
		a.txComplete(true, ++now);
	}
	a.expire(now + Ax25Link::T1Ms);
	CHECK(a.state() == State::Down && a.result() == Result::Timeout);
	CHECK(outgoing.size() == 2 + Ax25Link::N2);
}

TEST(ax25_data_busy_before_tx, "UNIT-AX25-DATA-006", "RNR replaces an unsent I with a poll and RR resumes the same sequence") {
	auto a = connected();
	CHECK(a.sendData(payload, sizeof(payload)));
	a.receive(supervisory(AX25_RNR, 0), 100);
	CHECK(cancelled == 1 && a.waitingForTx() && a.dataPending());
	CHECK(outgoing.back().control.type == AX25_RR);
	a.txComplete(true, 200);
	a.receive(supervisory(AX25_RR, 0, true), 300);
	CHECK(outgoing.back().control.type == AX25_I && outgoing.back().control.send_sequence == 0);
	a.txComplete(true, 400);
	CHECK(a.dataSent() == 1 && a.dataRepeated() == 0);
}

TEST(ax25_data_rx_wrap, "UNIT-AX25-DATA-007", "Receive sequence wraps and I can acknowledge the reverse direction") {
	auto a = connected();
	uint8_t data[sizeof(payload)];
	size_t length;
	bool more;
	for (uint32_t i = 0; i < 9; ++i) {
		a.receive(information(i & 7, 0, true), i);
		CHECK(a.rxSequence() == ((i + 1) & 7));
		CHECK(outgoing.back().control.receive_sequence == a.rxSequence());
		CHECK(a.readData(data, sizeof(data), length, more, i) && !more && length == sizeof(payload));
		if (i == 7) {
			a.receive(information(7, 0, true), i);
			CHECK(!a.readData(data, sizeof(data), length, more, i));
			CHECK(a.duplicates() == 1 && outgoing.back().control.receive_sequence == 0);
		}
	}
	CHECK(a.sendData(payload, sizeof(payload)));
	a.txComplete(true, 20);
	a.receive(information(1, 1, true), 30);
	CHECK(a.txAcknowledged() == 1 && !a.dataPending() && a.rxSequence() == 2);
}

TEST(ax25_link_delayed_answer, "UNIT-AX25-LINK-005", "A queued SABM answer cannot open a link after its deadline") {
	auto a = link();
	const uint32_t start = UINT32_MAX - 100;
	a.receive(inbound(AX25_SABM, true, true), start);
	CHECK(a.state() == State::Accepting && !a.timerRunning());
	a.expire(start + Ax25Link::SetupRetryWindowMs - 1);
	CHECK(a.waitingForTx());
	a.expire(start + Ax25Link::SetupRetryWindowMs);
	CHECK(a.state() == State::Down && a.result() == Result::Timeout && cancelled == 1);
	a.txComplete(true, start + Ax25Link::SetupRetryWindowMs + 1);
	CHECK(a.state() == State::Down);
	a.receive(inbound(AX25_SABM, true, true), start + Ax25Link::SetupRetryWindowMs + 2);
	a.txComplete(true, start + Ax25Link::SetupRetryWindowMs + 3);
	CHECK(a.state() == State::Up);
}

TEST(ax25_link_release_pool, "UNIT-AX25-LINK-006", "DISC survives a temporary full pool and releases after a bounded wait") {
	for (bool frees : {true, false}) {
		auto a = connected();
		queueAvailable = false;
		a.receive(inbound(AX25_DISC, true, true), 0);
		CHECK(a.state() == State::Releasing && !a.waitingForTx() && !a.canSendData());
		CHECK(a.nextWake(0) == Ax25Link::T2Ms);
		queueAvailable = frees;
		a.expire(Ax25Link::T2Ms);
		if (frees) {
			checkReply(AX25_UA, true, peer.ssid);
			a.txComplete(true, Ax25Link::T2Ms + 1);
		} else {
			CHECK(outgoing.empty());
			a.expire(Ax25Link::T1Ms);
		}
		CHECK(a.state() == State::Down && a.result() == Result::Released);
	}
}

TEST(ax25_link_dm_poll, "UNIT-AX25-LINK-007", "A disconnected station answers only commands with Poll set") {
	auto a = link();
	a.receive(supervisory(AX25_RR, 0), 0);
	a.receive(supervisory(AX25_RR, 0, true), 0);
	a.receive(supervisory(AX25_RR, 0, false, true), 0);
	CHECK(outgoing.empty());
	for (auto type : {AX25_RR, AX25_RNR, AX25_REJ, AX25_UI}) {
		a.receive(inbound(type, true, true), 0);
		checkReply(AX25_DM, true, peer.ssid);
	}
	CHECK(a.state() == State::Down && !a.timerRunning());
}


TEST(ax25_link_via_endpoint, "UNIT-AX25-LINK-008", "Only fully repeated frames reach the endpoint and the return route is reversed") {
	auto a = link();
	const ax25_address hop1{{'D','I','G','I','1'}, 5, 1, true};
	const ax25_address hop2{{'D','I','G','I','2'}, 5, 2, true};
	const auto addPath = [&](ax25_frame frame, bool repeated) {
		frame.address_count = 4;
		frame.addresses[2] = hop1;
		frame.addresses[3] = hop2;
		frame.addresses[3].address_flag = repeated;
		return frame;
	};
	const auto checkReverse = [&](ax25_frame_type type) {
		const auto& frame = outgoing.back();
		CHECK(frame.control.type == type && frame.address_count == 4);
		CHECK(frame.addresses[2].ssid == 2 && frame.addresses[3].ssid == 1);
		CHECK(!frame.addresses[2].address_flag && !frame.addresses[3].address_flag);
	};

	a.receive(addPath(inbound(AX25_SABM, true, true), false), 0);
	CHECK(outgoing.empty() && a.state() == State::Down);
	a.receive(addPath(inbound(AX25_SABM, true, true), true), 1);
	checkReverse(AX25_UA);
	a.txComplete(true, 2);
	CHECK(a.state() == State::Up);
	a.receive(information(0), 3);
	a.receive(addPath(information(0), false), 3);
	CHECK(!a.hasRxData());
	a.receive(addPath(information(0, 0, true), true), 4);
	CHECK(a.hasRxData());
	checkReverse(AX25_RR);
	CHECK(a.sendData(payload, sizeof(payload)));
	checkReverse(AX25_I);
	a.txComplete(true, 5);
	a.receive(addPath(supervisory(AX25_RR, 1), true), 6);
	CHECK(!a.dataPending());
	a.receive(addPath(inbound(AX25_DISC, true, true), true), 7);
	checkReverse(AX25_UA);
	a.txComplete(true, 8);
	CHECK(a.state() == State::Down);

	CHECK(a.connect("PEER-2 VIA DIGI2-2,DIGI1-1"));
	checkReverse(AX25_SABM);
	a.txComplete(true, 9);
	a.receive(inbound(AX25_UA, false, true), 10);
	CHECK(a.state() == State::Connecting);
	a.receive(addPath(inbound(AX25_UA, false, true), true), 11);
	CHECK(a.state() == State::Up);
}

TEST(ax25_link_contexts, "UNIT-AX25-LINK-009", "Eight bounded contexts maintain distinct peers and refuse a ninth") {
	static std::vector<std::pair<uint8_t, ax25_frame>> emitted;
	emitted.clear();
	Ax25Links bank(txPool, [](uint8_t slot, const ax25_frame &frame, bool, uint32_t) {
		emitted.emplace_back(slot, frame);
		return true;
	}, [](uint8_t, bool) { return true; });
	CHECK(bank.configure(local));
	CHECK(bank.idle());
	for (unsigned slot = 0; slot < AX25_LINK_CONTEXTS; ++slot) {
		ax25_address source = peer;
		source.ssid = slot + 1;
		bank.receive(inbound(AX25_SABM, true, true, source), 100 + slot);
		CHECK(bank[slot].state() == State::Accepting && emitted.back().first == slot);
		CHECK(emitted.back().second.control.type == AX25_UA);
		bank[slot].txComplete(true, 200 + slot);
	}
	CHECK(!bank.idle() && !bank.configure(other));
	bank.receive(inbound(AX25_SABM, true, true, other), 200);
	CHECK(emitted.back().second.control.type == AX25_DM && emitted.back().second.control.poll_final);
	CHECK(emitted.back().second.addresses[0].ssid == other.ssid);
	CHECK(bank[0].peerAddress().ssid == 1 && bank[7].peerAddress().ssid == 8);

	bank.receive(inbound(AX25_DISC, true, true, peer), 300);
	CHECK(emitted.back().first == 1 && bank[1].state() == State::Releasing);
	bank[1].txComplete(true, 301);
	CHECK(!bank.connect(1, "PEER-1"));
	bank.receive(inbound(AX25_SABM, true, true, other), 302);
	CHECK(emitted.back().first == 1 && bank[1].state() == State::Accepting);
	CHECK(bank[0].state() == State::Up && bank[2].state() == State::Up && bank[7].state() == State::Up);
}

TEST(ax25_tx_pool_quota, "UNIT-AX25-DATA-012", "All twenty-four segments retain one reserved entry when the shared quota is exhausted") {
	Ax25TxPool pool;
	std::optional<Ax25Link> links[AX25_LINK_CONTEXTS + AX25_DIGI_SEGMENTS];
	queueAvailable = true;
	for (auto &entry : links) {
		auto &link = entry.emplace(pool, [](uint8_t, const ax25_frame &, bool, uint32_t) {
			return queueAvailable;
		}, [](uint8_t, bool) { return true; });
		CHECK(link.configure(local));
		link.receive(inbound(AX25_SABM, true, true), 0);
		link.txComplete(true, 1);
		link.setMaxFrame(7);
	}
	queueAvailable = false;
	CHECK(!links[0]->sendData(payload, sizeof(payload)) && pool.used() == 0);
	queueAvailable = true;
	for (unsigned i = 0; i < 4; ++i) {
		for (unsigned j = 0; j < 7; ++j) CHECK(links[i]->sendData(payload, sizeof(payload)));
	}
	CHECK(pool.used() == 28 && pool.sharedUsed() == 24);
	for (unsigned i = 4; i < std::size(links); ++i) {
		CHECK(links[i]->sendData(payload, sizeof(payload)));
		CHECK(!links[i]->sendData(payload, sizeof(payload)));
		CHECK(links[i]->txBuffered() == 1);
	}
	CHECK(pool.used() == 48);
	links[0]->txComplete(true, 2);
	links[0]->receive(supervisory(AX25_RR, 1), 3);
	CHECK(pool.used() == 47 && pool.sharedUsed() == 23);
	CHECK(links[23]->sendData(payload, sizeof(payload)) && pool.used() == 48);
	links[0]->receive(inbound(AX25_SABM, true, true), 4);
	CHECK(links[0]->state() == State::Releasing && pool.used() == 42);
	links[0]->txComplete(true, 5);
	CHECK(links[0]->result() == Result::Reset);
	links[1]->txComplete(false, 6);
	CHECK(links[1]->result() == Result::TxFailed && pool.used() == 35);
	for (unsigned i = 2; i < std::size(links); ++i) {
		links[i]->receive(inbound(AX25_DISC, true, true), 7);
		links[i]->txComplete(true, 8);
		CHECK(links[i]->result() == Result::Released);
	}
	CHECK(pool.used() == 0 && pool.sharedUsed() == 0);
}

TEST(ax25_link_context_independence, "UNIT-AX25-LINK-010", "Link timers, acknowledgements and receive backpressure are independent") {
	static std::vector<std::pair<uint8_t, ax25_frame>> emitted;
	emitted.clear();
	Ax25Links bank(txPool, [](uint8_t slot, const ax25_frame &frame, bool, uint32_t) {
		emitted.emplace_back(slot, frame);
		return true;
	}, [](uint8_t, bool) { return true; });
	CHECK(bank.configure(local));
	CHECK(bank.connect(0, "PEER-2"));
	CHECK(bank.connect(1, "OTH-3"));
	bank[0].txComplete(true, 100);
	bank[1].txComplete(true, 300);
	bank.expire(100 + Ax25Link::T1Ms);
	CHECK(bank[0].waitingForTx() && bank[1].timerRunning());
	CHECK(bank.nextWake(100 + Ax25Link::T1Ms) == 200);
	CHECK(emitted.back().first == 0 && emitted.back().second.control.type == AX25_SABM);
	bank.receive(inbound(AX25_UA, false, true), 10101);
	bank.receive(inbound(AX25_UA, false, true, other), 10102);
	CHECK(bank[0].state() == State::Up && bank[1].state() == State::Up);

	CHECK(bank[0].sendData(payload, sizeof(payload)));
	const uint8_t second[] = {'B'};
	CHECK(bank[1].sendData(second, sizeof(second)));
	bank[1].txComplete(true, 10200);
	bank[0].txComplete(true, 10300);
	auto ack = supervisory(AX25_RR, 1);
	ack.addresses[1] = other;
	ack.addresses[1].address_flag = true;
	bank.receive(ack, 10350);
	CHECK(bank[0].dataPending() && !bank[1].dataPending());

	bank.receive(information(0, 0, true), 10400);
	bank.receive(information(1, 0, true), 10401);
	auto info = information(0, 1, true);
	info.addresses[1] = other;
	info.addresses[1].address_flag = false;
	info.information = second;
	info.information_length = sizeof(second);
	bank.receive(info, 10402);
	CHECK(bank[0].localIsBusy() && !bank[1].localIsBusy());
	CHECK(emitted.back().first == 1 && emitted.back().second.control.type == AX25_RR);
	uint8_t bytes[sizeof(payload)]{};
	size_t length;
	bool more;
	CHECK(bank[1].readData(bytes, sizeof(bytes), length, more, 10403));
	CHECK(length == 1 && bytes[0] == 'B' && !more && bank[0].hasRxData());
}

TEST(ax25_link_first_data_after_busy_polls, "UNIT-AX25-LINK-011", "A first I frame gets its own recovery budget after busy polling") {
	auto a = connected();
	a.receive(supervisory(AX25_RNR, 0), 2);
	CHECK(a.peerIsBusy() && a.sendData(payload, sizeof(payload)));
	CHECK(outgoing.back().control.type == AX25_RR && outgoing.back().control.poll_final);
	uint32_t now = 3;
	a.txComplete(true, now);
	for (unsigned retry = 1; retry <= Ax25Link::N2; ++retry) {
		now += Ax25Link::T1Ms;
		a.expire(now++);
		CHECK(a.dataRetries() == retry && a.waitingForTx());
		a.txComplete(true, now);
	}
	a.receive(supervisory(AX25_RR, 0, true), ++now);
	CHECK(outgoing.back().control.type == AX25_I && a.waitingForTx());
	a.txComplete(true, ++now);
	CHECK(a.dataRetries() == 0 && a.txSequence() == 1 && a.txAcknowledged() == 0);
	a.expire(now + Ax25Link::T1Ms);
	CHECK(a.state() == State::Up && a.waitingForTx() && a.dataRetries() == 1);
}

TEST(ax25_link_t3_final, "UNIT-AX25-LINK-012", "T3 keeps an idle link up after a valid Final and respects TX_DONE") {
	auto a = connected();
	constexpr uint32_t interval = 18000;
	const auto rr = supervisory(AX25_RR, 0, true);
	a.receive(rr, 1000); // Unsolicited Final.
	a.receive(supervisory(AX25_RR, 1), 2000); // Invalid N(R).
	a.receive(inbound(AX25_RR, true, false, other), 3000);
	CHECK(a.nextWake(interval, interval) == 1);
	a.expire(interval, interval);
	CHECK(outgoing.empty());
	a.expire(interval + 1, interval);
	CHECK(a.waitingForTx() && !a.timerRunning());
	CHECK(outgoing.size() == 1 && outgoing.back().control.type == AX25_RR);
	CHECK(outgoing.back().control.poll_final && outgoing.back().addresses[0].address_flag);
	a.receive(rr, interval + 2);
	a.expire(interval + 2 * Ax25Link::T1Ms, interval);
	CHECK(outgoing.size() == 1 && a.waitingForTx());

	const auto done = interval + 2 * Ax25Link::T1Ms + 1;
	a.txComplete(true, done);
	a.receive(supervisory(AX25_RR, 0, true, true), done + 2);
	checkReply(AX25_RR, true, peer.ssid);
	a.receive(supervisory(AX25_RR, 0), done + 3);
	CHECK(a.remaining(done + 3) == Ax25Link::T1Ms - 3);
	a.expire(done + Ax25Link::T1Ms, interval);
	CHECK(a.waitingForTx() && a.dataRetries() == 1);
	a.receive(rr, done + Ax25Link::T1Ms + 1); // Late Final may cancel the queued retry.
	const auto finalAt = done + Ax25Link::T1Ms + 1;
	CHECK(!a.timerRunning() && !a.waitingForTx() && a.state() == State::Up);
	CHECK(cancelled == 1 && a.dataRetries() == 0 && a.nextWake(finalAt, interval) == interval);
	a.expire(finalAt + interval, interval);
	CHECK(a.dataRetries() == 0 && a.waitingForTx());
}

TEST(ax25_link_t3_silent, "UNIT-AX25-LINK-013", "A queued T3 poll uses N2 retries after TX_DONE before releasing a silent peer") {
	auto a = connected();
	constexpr uint32_t interval = 18000;
	queueAvailable = false;
	a.expire(interval + 1, interval);
	CHECK(a.state() == State::Up && outgoing.empty() && a.nextWake(interval + 1, interval) == interval);
	queueAvailable = true;
	a.expire(2 * interval + 1, interval);
	auto now = 2 * interval + 2;
	for (unsigned attempt = 0; attempt <= Ax25Link::N2; ++attempt) {
		CHECK(outgoing.size() == attempt + 1 && a.dataRetries() == attempt);
		CHECK(outgoing.back().control.type == AX25_RR && outgoing.back().control.poll_final);
		CHECK(a.waitingForTx() && !a.timerRunning());
		a.txComplete(true, now);
		CHECK(a.nextWake(now, interval) == Ax25Link::T1Ms);
		now += Ax25Link::T1Ms;
		a.expire(now, interval);
	}
	CHECK(a.state() == State::Down && a.result() == Result::Timeout && a.nextWake(now, interval) == Ax25Link::NoWake);
}

TEST(ax25_adaptive_data_recovery, "UNIT-AX25-LINK-014", "Adaptive data T1 and MAXFRAME use clean ACKs, back off on loss and retain the accepted window") {
	TestLink f(true);
	CHECK(f.adaptation() == Ax25Link::Adaptation::Off && f.dataT1Ms() == Ax25Link::T1Ms);
	f.setAdaptation(Ax25Link::Adaptation::Both);
	uint32_t now = UINT32_MAX - 100;
	for (unsigned i = 0; i < 8; ++i) {
		CHECK(f.maxFrame() == 1 && f.sendData(payload, sizeof(payload)));
		f.txComplete(true, now);
		f.receive(supervisory(AX25_RR, (i + 1) & 7), now + 500);
		now += 800;
	}
	CHECK(f.dataAcknowledged() == 8 && f.smoothedRttMs() == 500 && f.maxFrame() == 2);
	CHECK(f.dataT1Ms() == Ax25Link::MinAdaptiveT1Ms);
	CHECK(f.sendData(payload, sizeof(payload)) && f.sendData(payload, sizeof(payload)));
	f.txComplete(true, now);
	f.txComplete(true, now + 50);
	CHECK(f.txOutstanding() == 2 && f.remaining(now + 50) == 2950);
	f.expire(now + 2999);
	CHECK(!f.waitingForTx());
	f.expire(now + 3000);
	CHECK(outgoing.back().control.type == AX25_RR && outgoing.back().control.poll_final);
	CHECK(f.maxFrame() == 1 && f.txBuffered() == 2 && f.dataT1Ms() == 6000);
	CHECK(!f.sendData(payload, sizeof(payload)));
	f.txComplete(true, now + 3100);
	CHECK(f.remaining(now + 3100) == 6000);
	f.receive(supervisory(AX25_RR, 1, true), now + 3300);
	CHECK(outgoing.back().control.type == AX25_I && outgoing.back().control.send_sequence == 1);
	f.txComplete(true, now + 3400);
	f.receive(supervisory(AX25_RR, 2), now + 3500);
	CHECK(f.dataAcknowledged() == 10 && f.smoothedRttMs() == 500 && f.dataRepeated() == 1);
	CHECK(f.maxFrame() == 1 && f.txBuffered() == 0 && txPool.used() == 0);
}

TEST(ax25_manual_window_rtt, "UNIT-AX25-LINK-015", "Manual MAXFRAME overrides automatic sizing and cumulative ACKs still measure RTT") {
	TestLink f(true);
	f.setAdaptation(Ax25Link::Adaptation::MaxFrame);
	f.setMaxFrame(7);
	CHECK(f.maxFrame() == 7 && f.configuredMaxFrame() == 7);
	CHECK(f.sendData(payload, sizeof(payload)) && f.sendData(payload, sizeof(payload)));
	f.txComplete(true, 100);
	f.txComplete(true, 500);
	f.receive(supervisory(AX25_RR, 2), 1500);
	CHECK(f.dataAcknowledged() == 2 && f.smoothedRttMs() == 1000 && f.dataT1Ms() == Ax25Link::T1Ms);

	CHECK(f.sendData(payload, sizeof(payload)));
	f.txComplete(true, 1600);
	f.receive(supervisory(AX25_RNR, 2), 1800);
	f.receive(supervisory(AX25_RR, 3), 2000);
	CHECK(f.maxFrame() == 7 && f.dataAcknowledged() == 3 && f.smoothedRttMs() == 1000);
	CHECK(f.disconnect());
	f.txComplete(true, 2100);
	CHECK(f.remaining(2100) == Ax25Link::T1Ms);
	f.receive(inbound(AX25_UA, false, true), 2200);
	CHECK(f.state() == State::Down && txPool.used() == 0);
	f.receive(inbound(AX25_SABM, true, true), 2300);
	f.txComplete(true, 2400);
	CHECK(f.state() == State::Up && f.maxFrame() == 1 && f.smoothedRttMs() == 0);
}

TEST(ax25_adaptive_t1_only, "UNIT-AX25-LINK-016", "T1-only policy leaves manual MAXFRAME intact and bounds recovery backoff") {
	TestLink f(true);
	f.setAdaptation(Ax25Link::Adaptation::T1);
	f.setMaxFrame(2);
	CHECK(f.sendData(payload, sizeof(payload)));
	f.txComplete(true, 100);
	f.receive(supervisory(AX25_RR, 1), 8100);
	CHECK(f.dataAcknowledged() == 1 && f.smoothedRttMs() == 8000);
	CHECK(f.dataT1Ms() == 24000 && f.maxFrame() == 2);
	CHECK(f.sendData(payload, sizeof(payload)));
	f.txComplete(true, 8200);
	f.expire(32199);
	CHECK(!f.waitingForTx());
	f.expire(32200);
	CHECK(f.waitingForTx() && f.dataT1Ms() == Ax25Link::MaxAdaptiveT1Ms);
	f.txComplete(true, 32300);
	CHECK(f.remaining(32300) == Ax25Link::MaxAdaptiveT1Ms);
	f.receive(supervisory(AX25_RNR, 1, true), 32400);
	CHECK(f.maxFrame() == 2 && f.txOutstanding() == 1);
}
