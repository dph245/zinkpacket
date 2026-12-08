/* SPDX-License-Identifier: MIT */
#include "test.h"
#include <app/Ax25Digi.h>
#include <cstring>

namespace {
using State = Ax25Link::State;
const ax25_address origin{{'O', 'R', 'I', 'G'}, 4, 1, false};
const ax25_address target{{'D', 'E', 'S', 'T'}, 4, 2, false};
const ax25_address relay{{'D', 'I', 'G', 'I'}, 4, 7, false};
const ax25_address before{{'P', 'R', 'E'}, 3, 3, false};
const ax25_address after{{'P', 'O', 'S', 'T'}, 4, 4, false};
const uint8_t payload[] = {'t', 'e', 's', 't'};

ax25_frame incoming(ax25_frame_type type, bool forward, bool command, bool pf = true)
{
	ax25_frame frame{};
	frame.address_count = 5;
	frame.addresses[0] = forward ? target : origin;
	frame.addresses[1] = forward ? origin : target;
	frame.addresses[0].address_flag = command;
	frame.addresses[1].address_flag = !command;
	frame.addresses[2] = forward ? before : after;
	frame.addresses[2].address_flag = true;
	frame.addresses[3] = relay;
	frame.addresses[4] = forward ? after : before;
	frame.control.type = type;
	frame.control.poll_final = pf;
	if (type == AX25_I || type == AX25_UI) {
		frame.pid[0] = 0xf0;
		frame.pid_length = 1;
		frame.information = payload;
		frame.information_length = sizeof(payload);
	}
	return frame;
}

struct Fixture {
	struct Packet {
		ax25_frame frame;
		uint8_t segment;
		bool tracked;
	};
	std::vector<Packet> sent;
	bool accept = true;
	static Fixture *current;
	Ax25Digi digi{
		[](uint8_t segment, const ax25_frame &frame, bool tracked, uint32_t) {
			if (!current->accept) return false;
			auto routed = frame;
			current->digi.addPath(segment, routed);
			current->sent.push_back({routed, segment, tracked});
			return true;
		},
		[](uint8_t, bool) { return true; },
	};
	Fixture() { current = this; }
	void receive(ax25_frame_type type, bool forward, bool command, uint32_t now)
	{
		CHECK(digi.receive(incoming(type, forward, command), relay, false, now));
	}
	void verify(ax25_frame_type type, uint8_t segment, bool command, bool pf)
	{
		CHECK(!sent.empty());
		const auto &packet = sent.back();
		auto expected = incoming(type, segment == 1, command, pf);
		expected.addresses[3].address_flag = true;
		uint8_t expectedWire[AX25_MAX_FRAME_SIZE], actualWire[AX25_MAX_FRAME_SIZE];
		size_t expectedSize, actualSize;
		CHECK(packet.segment == segment);
		CHECK(ax25_encode(&expected, expectedWire, sizeof(expectedWire), &expectedSize) == AX25_OK);
		CHECK(ax25_encode(&packet.frame, actualWire, sizeof(actualWire), &actualSize) == AX25_OK);
		CHECK(expectedSize == actualSize && memcmp(expectedWire, actualWire, expectedSize) == 0);
	}
};
Fixture *Fixture::current;
}

TEST(ax25_digi_setup_and_release, "UNIT-AX25-SEGMENT-001", "Segment setup preserves both endpoints and the full directed VIA path") {
	Fixture f;
	auto invalid = incoming(AX25_SABM, true, true);
	invalid.addresses[4].address_flag = true;
	CHECK(!f.digi.receive(invalid, relay, false, 0));
	CHECK(!f.digi.receive(incoming(AX25_UI, true, true), relay, false, 0));
	CHECK(!f.digi.receive(incoming(AX25_SABM, true, true), relay, true, 0));
	f.receive(AX25_SABM, true, true, 1);
	f.verify(AX25_UA, 0, false, true);
	CHECK(f.sent.size() == 1 && f.sent.back().tracked);
	CHECK(f.digi.up().state() == State::Accepting && f.digi.down().state() == State::Down);
	f.digi.txComplete(0, true, 2);
	f.verify(AX25_SABM, 1, true, true);
	CHECK(f.digi.up().state() == State::Up && !f.digi.down().timerRunning());
	f.digi.txComplete(1, true, 3);
	auto wrong = incoming(AX25_UA, false, false);
	wrong.addresses[4].ssid = 8;
	CHECK(!f.digi.receive(wrong, relay, false, 5));
	f.digi.expire(3 + Ax25Link::T1Ms);
	CHECK(f.sent.size() == 3);
	f.verify(AX25_SABM, 1, true, true);
	f.digi.txComplete(1, true, 4 + Ax25Link::T1Ms);
	f.receive(AX25_UA, false, false, 5 + Ax25Link::T1Ms);
	CHECK(f.digi.down().state() == State::Up && f.digi.down().attempts() == 2);
	CHECK(!f.digi.receive(incoming(AX25_UI, true, true), relay, false, 5 + Ax25Link::T1Ms));
	f.receive(AX25_I, true, true, 6 + Ax25Link::T1Ms);
	f.verify(AX25_RNR, 0, false, true);
	auto alternateProtocol = incoming(AX25_I, false, true);
	alternateProtocol.pid[0] = 0xcf;
	CHECK(f.digi.receive(alternateProtocol, relay, false, 7 + Ax25Link::T1Ms));
	f.verify(AX25_RNR, 1, false, true);
	f.receive(AX25_RR, false, true, 8 + Ax25Link::T1Ms);
	f.verify(AX25_RNR, 1, false, true);
	CHECK(!f.digi.up().hasRxData() && !f.digi.down().hasRxData());
	f.receive(AX25_DISC, true, true, 9 + Ax25Link::T1Ms);
	f.verify(AX25_UA, 0, false, true);
	f.digi.txComplete(0, true, 10 + Ax25Link::T1Ms);
	f.verify(AX25_DISC, 1, true, true);
	f.digi.txComplete(1, true, 11 + Ax25Link::T1Ms);
	f.receive(AX25_UA, false, false, 12 + Ax25Link::T1Ms);
	CHECK(!f.digi.active());
}

TEST(ax25_digi_unreachable, "UNIT-AX25-SEGMENT-002", "Only downstream retries setup and upstream closes after final failure") {
	Fixture f;
	f.receive(AX25_SABM, true, true, 1);
	f.digi.txComplete(0, true, 2);
	uint32_t now = 3;
	for (unsigned i = 0; i <= Ax25Link::N2; ++i) {
		f.verify(AX25_SABM, 1, true, true);
		f.digi.txComplete(1, true, now);
		now += Ax25Link::T1Ms;
		f.digi.expire(now - 1);
		CHECK(f.sent.size() == 2 + i && f.digi.up().state() == State::Up);
		if (i == Ax25Link::N2) f.accept = false;
		f.digi.expire(now++);
	}
	CHECK(f.digi.down().result() == Ax25Link::Result::Timeout);
	CHECK(f.digi.nextWake(now) == Ax25Link::T2Ms - 1);
	f.accept = true;
	now += Ax25Link::T2Ms;
	f.digi.expire(now++);
	f.verify(AX25_DISC, 0, true, true);
	f.digi.txComplete(0, true, now++);
	f.receive(AX25_UA, true, false, now++);
	CHECK(!f.digi.active());
	auto newDigiCall = relay;
	++newDigiCall.ssid;
	CHECK(!f.digi.receive(incoming(AX25_UA, false, false), newDigiCall, false, now));
	f.receive(AX25_UA, false, false, now);
	f.verify(AX25_DM, 1, false, false);
}

TEST(ax25_digi_local_ua_failed, "UNIT-AX25-SEGMENT-003", "A failed local UA never opens a downstream link") {
	Fixture f;
	f.receive(AX25_SABM, true, true, 1);
	f.digi.txComplete(0, false, 2);
	CHECK(!f.digi.active() && f.sent.size() == 1);
}
