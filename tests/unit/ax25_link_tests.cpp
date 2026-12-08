/* SPDX-License-Identifier: MIT */
#include "test.h"
#include <app/Ax25Link.h>

namespace {
using State = Ax25Link::State;
using Result = Ax25Link::Result;
const ax25_address local{{'L', 'O', 'C'}, 3, 1, false};
const ax25_address peer{{'P', 'E', 'E', 'R'}, 4, 2, false};
const ax25_address other{{'O', 'T', 'H'}, 3, 3, false};
std::vector<ax25_frame> outgoing;
unsigned cancelled;
bool queueAvailable;

Ax25Link link()
{
	outgoing.clear();
	cancelled = 0;
	queueAvailable = true;
	Ax25Link result([](const ax25_frame &frame, bool tracked) {
		CHECK(tracked == frame.addresses[0].address_flag);
		if (!queueAvailable) return false;
		outgoing.push_back(frame);
		return true;
	}, [] { ++cancelled; });
	CHECK(result.configure(local));
	return result;
}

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
}

TEST(ax25_link_outgoing, "UNIT-AX25-LINK-001", "Outgoing setup and release require a matching Final after TX") {
	auto a = link();
	CHECK(a.connect(peer) && a.waitingForTx());
	CHECK(outgoing.at(0).control.type == AX25_SABM && outgoing.at(0).control.poll_final);
	a.receive(inbound(AX25_UA, false, true));
	CHECK(a.state() == State::Connecting && !a.timerRunning());
	a.txComplete(true, 4000);
	CHECK(a.remaining(4001) == 9999 && a.attempts() == 1);
	a.receive(inbound(AX25_UA, false, false));
	a.receive(inbound(AX25_DM, false, true, other));
	a.receive(inbound(AX25_UA, true, true));
	CHECK(a.state() == State::Connecting && a.timerRunning());
	a.receive(inbound(AX25_UA, false, true));
	CHECK(a.state() == State::Up && !a.timerRunning());
	CHECK(a.disconnect() && outgoing.back().control.type == AX25_DISC && outgoing.back().control.poll_final);
	a.txComplete(true, 7000);
	a.receive(inbound(AX25_DM, false, true));
	CHECK(a.state() == State::Down && a.result() == Result::Released && !a.timerRunning());
}

TEST(ax25_link_incoming, "UNIT-AX25-LINK-002", "One direct peer, mirrored P/F, duplicate SABM and DM when busy or down") {
	auto a = link();
	auto via = inbound(AX25_SABM, true, true);
	via.address_count = 3;
	a.receive(via);
	auto wrong = inbound(AX25_SABM, true, true);
	wrong.addresses[0].ssid = 4;
	a.receive(wrong);
	CHECK(outgoing.empty());
	a.receive(inbound(AX25_DISC, true, false));
	checkReply(AX25_DM, false, peer.ssid);
	a.receive(inbound(AX25_SABM, true, false));
	checkReply(AX25_UA, false, peer.ssid);
	CHECK(a.state() == State::Up && !a.configure({}) && !a.connect(other));
	a.receive(inbound(AX25_SABM, true, true));
	checkReply(AX25_UA, true, peer.ssid);
	a.receive(inbound(AX25_SABM, true, true, other));
	checkReply(AX25_DM, true, other.ssid);
	a.receive(inbound(AX25_DISC, true, true));
	checkReply(AX25_UA, true, peer.ssid);
	CHECK(a.state() == State::Down && a.result() == Result::Released);
	a.receive(inbound(AX25_DISC, true, true));
	checkReply(AX25_DM, true, peer.ssid);
}

TEST(ax25_link_retry, "UNIT-AX25-LINK-003", "T1 waits for TX_DONE, handles clock wrap and permits N2 retransmissions") {
	for (const bool release : {false, true}) {
		auto a = link();
		if (release) a.receive(inbound(AX25_SABM, true, true));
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
	a.receive(inbound(AX25_SABM, true, true));
	checkReply(AX25_UA, true, peer.ssid);
	CHECK(a.state() == State::Connecting);
	a.txComplete(true, 0);
	a.expire(Ax25Link::T1Ms);
	CHECK(a.waitingForTx());
	a.receive(inbound(AX25_DM, false, true));
	CHECK(a.state() == State::Down && a.result() == Result::Refused && cancelled == 1);
	CHECK(a.connect(peer));
	a.txComplete(false, 0);
	CHECK(a.state() == State::Down && a.result() == Result::TxFailed && !a.timerRunning());
	queueAvailable = false;
	a.receive(inbound(AX25_SABM, true, true));
	CHECK(a.state() == State::Down && !a.connect(peer));
}
