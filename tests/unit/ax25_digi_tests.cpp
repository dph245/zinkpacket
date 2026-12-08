/* SPDX-License-Identifier: MIT */
#include "test.h"
#include <app/Ax25Digi.h>
#include <algorithm>
#include <cstring>
#include <mesh/MeshCore.h>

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
		std::vector<uint8_t> information;
	};
	std::vector<Packet> sent;
	bool accept = true;
	bool acceptInformation = true;
	static Fixture *current;
	Ax25Digi digi{
		[](uint8_t segment, const ax25_frame &frame, bool tracked, uint32_t) {
			if (!current->accept || (!current->acceptInformation && frame.control.type == AX25_I)) return false;
			auto routed = frame;
			current->digi.addPath(segment, routed);
			Packet packet{routed, segment, tracked, {}};
			if (frame.information_length) {
				packet.information.assign(frame.information, frame.information + frame.information_length);
			}
			current->sent.push_back(packet);
			return true;
		},
		[](uint8_t, bool) { return true; },
	};
	Fixture() { current = this; }
	void receive(ax25_frame_type type, bool forward, bool command, uint32_t now)
	{
		CHECK(digi.receive(incoming(type, forward, command), relay, false, now));
	}
	void verifyPoll(size_t from, uint8_t segment)
	{
		const auto emitted = std::find_if(sent.begin() + from, sent.end(), [](const auto &packet) {
			return packet.frame.control.type == AX25_RR && packet.frame.control.poll_final &&
				packet.frame.addresses[0].address_flag;
		});
		CHECK(emitted != sent.end() && emitted->segment == segment);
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
	f.receive(AX25_I, true, true, 5 + Ax25Link::T1Ms);
	f.verify(AX25_RNR, 0, false, true);
	CHECK(!f.digi.up().hasRxData() && f.digi.up().rxSequence() == 0);
	f.receive(AX25_UA, false, false, 6 + Ax25Link::T1Ms);
	f.verify(AX25_RR, 0, false, false);
	CHECK(f.digi.down().state() == State::Up && f.digi.down().attempts() == 2);
	CHECK(!f.digi.receive(incoming(AX25_UI, true, true), relay, false, 7 + Ax25Link::T1Ms));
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

TEST(ax25_digi_segment_data, "UNIT-AX25-SEGMENT-004", "The two windows apply backpressure independently and preserve order and PID") {
	Fixture f;
	f.receive(AX25_SABM, true, true, 1);
	f.digi.txComplete(0, true, 2);
	f.digi.txComplete(1, true, 3);
	f.receive(AX25_UA, false, false, 4);
	CHECK(f.digi.receive(incoming(AX25_I, true, true, false), relay, false, 5));
	CHECK(f.sent.back().segment == 1 && f.sent.back().frame.control.type == AX25_I);
	CHECK(f.sent.back().information == std::vector<uint8_t>(payload, payload + sizeof(payload)));
	CHECK(f.digi.up().rxSequence() == 1 && f.digi.down().rxSequence() == 0);
	f.digi.txComplete(1, true, 6);
	f.receive(AX25_I, true, true, 7);
	CHECK(f.sent.back().segment == 0 && f.sent.back().frame.control.type == AX25_RR);
	CHECK(f.sent.back().frame.control.receive_sequence == 1 && f.digi.up().duplicates() == 1);

	const uint8_t returnData[] = {0, 0xff, 0xc0, 0xdb};
	auto returning = incoming(AX25_I, false, true, false);
	returning.pid[0] = 0xff;
	returning.pid[1] = 0xcf;
	returning.pid_length = 2;
	returning.information = returnData;
	returning.information_length = sizeof(returnData);
	CHECK(f.digi.receive(returning, relay, false, 8));
	CHECK(f.sent.back().segment == 0 && f.sent.back().frame.control.type == AX25_I);
	CHECK(f.sent.back().frame.pid_length == 2 && f.sent.back().frame.pid[1] == 0xcf);
	CHECK(f.sent.back().information == std::vector<uint8_t>(returnData, returnData + sizeof(returnData)));
	CHECK(f.digi.down().rxSequence() == 1);
	f.digi.txComplete(0, true, 9);
	CHECK(f.digi.receive(incoming(AX25_RNR, false, false, false), relay, false, 10));

	const uint8_t second[] = {'2', 0x00, 0xff};
	auto next = incoming(AX25_I, true, true, false);
	next.control.send_sequence = 1;
	next.information = second;
	next.information_length = sizeof(second);
	CHECK(f.digi.receive(next, relay, false, 11));
	CHECK(f.digi.up().hasRxData() && f.digi.up().rxSequence() == 2);
	next.control.send_sequence = 2;
	CHECK(f.digi.receive(next, relay, false, 12));
	CHECK(f.sent.back().frame.control.type == AX25_RNR && f.sent.back().frame.control.receive_sequence == 2);
	CHECK(f.digi.up().dataReceived() == 2 && f.digi.down().peerIsBusy());

	auto rr = incoming(AX25_RR, false, false, false);
	rr.control.receive_sequence = 1;
	const auto beforeRelease = f.sent.size();
	CHECK(f.digi.receive(rr, relay, false, 13));
	CHECK(f.sent.size() == beforeRelease + 2);
	const auto &resumed = f.sent[beforeRelease];
	CHECK(resumed.segment == 1 && resumed.frame.control.type == AX25_I && resumed.frame.control.send_sequence == 1);
	CHECK(resumed.information == std::vector<uint8_t>(second, second + sizeof(second)));
	CHECK(f.sent.back().segment == 0 && f.sent.back().frame.control.type == AX25_RR);
	CHECK(f.sent.back().frame.control.receive_sequence == 2 && !f.digi.up().hasRxData());
	f.digi.txComplete(1, true, 14);
	auto reject = incoming(AX25_REJ, false, false, false);
	reject.control.receive_sequence = 1;
	CHECK(f.digi.receive(reject, relay, false, 15));
	CHECK(f.sent.back().segment == 1 && f.sent.back().frame.control.type == AX25_I);
	CHECK(f.sent.back().frame.control.send_sequence == 1);
	CHECK(f.sent.back().information == std::vector<uint8_t>(second, second + sizeof(second)));
	CHECK(f.digi.up().dataReceived() == 2 && f.digi.up().rxSequence() == 2);
}

TEST(ax25_digi_queue_admission, "UNIT-AX25-SEGMENT-005", "A forward queue failure retains the mailbox until retry and oversized frames stay unacknowledged") {
	Fixture f;
	f.receive(AX25_SABM, true, true, 1);
	f.digi.txComplete(0, true, 2);
	f.digi.txComplete(1, true, 3);
	f.receive(AX25_UA, false, false, 4);
	auto frame = incoming(AX25_I, true, true, false);
	uint8_t oversized[MAX_PACKET_PAYLOAD]{};
	frame.information = oversized;
	frame.information_length = sizeof(oversized);
	const auto sentBefore = f.sent.size();
	CHECK(f.digi.receive(frame, relay, false, 5));
	CHECK(f.digi.up().rxSequence() == 0 && f.sent.size() == sentBefore);

	frame.information_length = 0;
	f.acceptInformation = false;
	CHECK(f.digi.receive(frame, relay, false, 6));
	CHECK(f.digi.up().rxSequence() == 1 && f.digi.up().hasRxData() && !f.digi.down().dataPending());
	CHECK(f.digi.nextWake(6) == Ax25Link::T2Ms);
	f.digi.expire(6 + Ax25Link::T2Ms);
	CHECK(f.sent.back().frame.control.type == AX25_RNR && f.sent.back().frame.control.receive_sequence == 1);
	f.acceptInformation = true;
	f.digi.expire(6 + 2 * Ax25Link::T2Ms);
	CHECK(f.digi.down().dataPending() && !f.digi.up().hasRxData());
	CHECK(f.sent[f.sent.size() - 2].frame.control.type == AX25_I);
	CHECK(f.sent[f.sent.size() - 2].information.empty());
	CHECK(f.sent.back().frame.control.type == AX25_RR && f.sent.back().frame.control.receive_sequence == 1);
}

TEST(ax25_digi_segment_loss, "UNIT-AX25-SEGMENT-006", "I-frame loss and lost ACK recovery stay on their respective egress segment") {
	for (const bool forward : {true, false}) {
		for (const bool lostData : {true, false}) {
			Fixture f;
			f.receive(AX25_SABM, true, true, 1);
			f.digi.txComplete(0, true, 2);
			f.digi.txComplete(1, true, 3);
			f.receive(AX25_UA, false, false, 4);
			const uint8_t egress = forward ? 1 : 0;
			const auto &ingress = forward ? f.digi.up() : f.digi.down();
			f.sent.clear();
			CHECK(f.digi.receive(incoming(AX25_I, forward, true, false), relay, false, 5));
			CHECK(f.sent.back().segment == egress && f.sent.back().frame.control.type == AX25_I);
			f.digi.txComplete(egress, true, 6);
			const auto beforePoll = f.sent.size();
			f.digi.expire(6 + Ax25Link::T1Ms);
			f.verifyPoll(beforePoll, egress);
			CHECK(!ingress.timerRunning());
			f.digi.txComplete(egress, true, 7 + Ax25Link::T1Ms);
			auto reply = incoming(AX25_RR, !forward, false);
			reply.control.receive_sequence = lostData ? 0 : 1;
			const auto beforeFinal = f.sent.size();
			CHECK(f.digi.receive(reply, relay, false, 8 + Ax25Link::T1Ms));
			CHECK(f.sent.size() == beforeFinal + (lostData ? 1 : 0));
			if (lostData) {
				CHECK(f.sent.back().segment == egress && f.sent.back().frame.control.type == AX25_I);
				CHECK(f.sent.back().frame.control.send_sequence == 0);
				CHECK(f.sent.back().information == std::vector<uint8_t>(payload, payload + sizeof(payload)));
			}
			const auto beforeDuplicate = f.sent.size();
			f.receive(AX25_I, forward, true, 9 + Ax25Link::T1Ms);
			CHECK(ingress.dataReceived() == 1 && ingress.duplicates() == 1);
			CHECK(f.sent.size() == beforeDuplicate + 1);
			CHECK(f.sent.back().segment != egress && f.sent.back().frame.control.type == AX25_RR);
		}
	}
}

TEST(ax25_digi_data_failure_releases_pair, "UNIT-AX25-SEGMENT-007", "Permanent data failure frees both segments and permits a fresh pair") {
	for (const bool forward : {true, false}) {
		Fixture f;
		const uint8_t egress = forward ? 1 : 0;
		const auto &ingress = forward ? f.digi.up() : f.digi.down();
		const auto &failed = forward ? f.digi.down() : f.digi.up();
		f.receive(AX25_SABM, true, true, 1);
		f.digi.txComplete(0, true, 2);
		f.digi.txComplete(1, true, 3);
		f.receive(AX25_UA, false, false, 4);
		CHECK(f.digi.receive(incoming(AX25_I, forward, true, false), relay, false, 5));
		f.digi.txComplete(egress, true, 6);
		auto queued = incoming(AX25_I, forward, true, false);
		queued.control.send_sequence = 1;
		CHECK(f.digi.receive(queued, relay, false, 7));
		CHECK(ingress.hasRxData() && failed.dataPending());
		uint32_t now = 6;
		for (unsigned i = 0; i < Ax25Link::N2; ++i) {
			now += Ax25Link::T1Ms;
			const auto beforePoll = f.sent.size();
			f.digi.expire(now++);
			f.verifyPoll(beforePoll, egress);
			f.digi.txComplete(egress, true, now);
		}
		// Exhaustion occurs while the shared pool cannot admit either DISC.
		f.accept = false;
		now += Ax25Link::T1Ms;
		f.digi.expire(now);
		CHECK(f.digi.active() && f.digi.nextWake(now) == Ax25Link::T2Ms);
		CHECK(failed.state() == State::Down && failed.result() == Ax25Link::Result::Timeout);
		CHECK(!failed.dataPending() && !ingress.hasRxData());
		f.accept = true;
		now += Ax25Link::T2Ms;
		const auto beforeClose = f.sent.size();
		f.digi.expire(now++);
		CHECK(f.sent.size() == beforeClose + 2);
		CHECK(f.sent[beforeClose].segment == 0 && f.sent.back().segment == 1);
		CHECK(f.sent[beforeClose].frame.control.type == AX25_DISC && f.sent.back().frame.control.type == AX25_DISC);
		CHECK(!ingress.hasRxData() && !failed.dataPending());
		f.digi.txComplete(0, true, now++);
		f.digi.txComplete(1, true, now++);
		f.receive(AX25_UA, true, false, now++);
		f.receive(AX25_UA, false, false, now++);
		CHECK(!f.digi.active());
		f.receive(AX25_SABM, true, true, now++);
		f.digi.txComplete(0, true, now++);
		f.digi.txComplete(1, true, now++);
		f.receive(AX25_UA, false, false, now++);
		CHECK(f.digi.up().state() == State::Up && f.digi.down().state() == State::Up);
		CHECK(f.digi.up().rxSequence() == 0 && f.digi.down().rxSequence() == 0);
		CHECK(!f.digi.up().hasRxData() && !f.digi.down().hasRxData());
	}
}
