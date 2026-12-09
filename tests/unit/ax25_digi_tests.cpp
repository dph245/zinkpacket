/* SPDX-License-Identifier: MIT */
#include "test.h"
#include "dispatcher_fixture.h"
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
	Ax25TxPool txPool;
	Ax25Digi digi{txPool,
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

TEST(ax25_digi_disc_drains_accepted_data, "UNIT-AX25-SEGMENT-021", "An orderly relay DISC drains accepted data or closes at the deadline") {
	for (bool forward : {true, false}) {
		for (bool ready : {true, false}) {
			Fixture f;
			const uint8_t requester = forward ? 0 : 1;
			const uint8_t next = 1 - requester;
			const auto &in = forward ? f.digi.up() : f.digi.down();
			const auto &out = forward ? f.digi.down() : f.digi.up();
			f.receive(AX25_SABM, true, true, 1);
			f.digi.txComplete(0, true, 2);
			f.digi.txComplete(1, true, 3);
			f.receive(AX25_UA, false, false, 4);
			f.receive(AX25_I, forward, true, 5);
			f.digi.txComplete(next, true, 6);
			CHECK(f.digi.receive(incoming(AX25_RNR, !forward, false, false), relay, false, 7));
			auto second = incoming(AX25_I, forward, true);
			const uint8_t secondPayload[]{0x00, 0xc0, 0xdb, 0xff};
			second.control.send_sequence = 1;
			second.information = secondPayload;
			CHECK(f.digi.receive(second, relay, false, 8));
			f.digi.expire(8 + Ax25Link::T2Ms);
			CHECK(f.sent.back().segment == requester && f.sent.back().frame.control.type == AX25_RNR &&
			      f.sent.back().frame.control.receive_sequence == 2);

			const auto discAt = 9 + Ax25Link::T2Ms;
			f.receive(AX25_DISC, forward, true, discAt);
			const auto ua = f.sent.size();
			CHECK(f.sent.back().segment == requester && f.sent.back().frame.control.type == AX25_UA &&
			      f.sent.back().frame.control.poll_final);
			f.digi.txComplete(requester, true, discAt + 1);
			CHECK(f.sent.size() == ua && in.state() == State::Down && out.state() == State::Up);
			CHECK(in.hasRxData() && out.dataPending() && out.peerIsBusy());

			uint32_t closedAt;
			if (ready) {
				auto rr = incoming(AX25_RR, !forward, false, false);
				rr.control.receive_sequence = 1;
				CHECK(f.digi.receive(rr, relay, false, discAt + 2));
				CHECK(f.sent.back().segment == next && f.sent.back().frame.control.type == AX25_I &&
				      f.sent.back().frame.control.send_sequence == 1);
				CHECK(f.sent.back().information == std::vector<uint8_t>(secondPayload, secondPayload + sizeof(secondPayload)));
				f.digi.txComplete(next, true, discAt + 3);
				CHECK(!in.hasRxData() && out.dataPending());
				rr.control.receive_sequence = 2;
				closedAt = discAt + 4;
				CHECK(f.digi.receive(rr, relay, false, closedAt));
			} else {
				const auto deadline = discAt + Ax25Link::SetupRetryWindowMs;
				// A repeated busy response can keep the segment alive past the drain deadline.
				f.digi.expire(6 + Ax25Link::T1Ms);
				CHECK(f.sent.back().frame.control.poll_final && f.sent.back().frame.addresses[0].address_flag);
				f.digi.txComplete(next, true, deadline - 2);
				f.receive(AX25_RNR, !forward, false, deadline - 1);
				CHECK(f.digi.nextWake(deadline - 1) == 1);
				f.digi.expire(deadline);
				closedAt = deadline;
			}
			CHECK(f.sent.back().segment == next && f.sent.back().frame.control.type == AX25_DISC);
			CHECK(f.digi.buffered() == 0);
			f.digi.txComplete(next, true, closedAt + 1);
			f.receive(AX25_UA, !forward, false, closedAt + 2);
			CHECK(!f.digi.active() && f.digi.buffered() == 0);
		}
	}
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

namespace {
struct DigiBankFixture {
	struct Transmission {
		uint8_t segment;
		ax25_frame frame;
		uint32_t lifetime;
	};
	std::vector<Transmission> sent;
	std::vector<uint8_t> cleared;
	static DigiBankFixture *current;
	Ax25TxPool txPool;
	Ax25Digis bank{txPool,
		[](uint8_t segment, const ax25_frame &frame, bool, uint32_t lifetime) {
			auto routed = frame;
			if (segment < AX25_DIGI_SEGMENTS) {
				current->bank[segment / 2].addPath(segment % 2, routed);
			}
			current->sent.push_back({segment, routed, lifetime});
			return true;
		},
		[](uint8_t, bool) { return true; },
		[](uint8_t first) { current->cleared.push_back(first); },
	};
	DigiBankFixture() { current = this; }
	void receive(ax25_frame_type type, uint8_t ssid, bool forward, bool command, uint32_t now)
	{
		auto frame = incoming(type, forward, command);
		frame.addresses[forward ? 0 : 1].ssid = ssid;
		CHECK(bank.receive(frame, relay, false, now));
	}
	void connect(uint8_t slot, uint8_t ssid, uint32_t now)
	{
		receive(AX25_SABM, ssid, true, true, now);
		CHECK(sent.back().segment == 2 * slot && sent.back().frame.control.type == AX25_UA);
		bank.txComplete(2 * slot, true, now + 1);
		CHECK(sent.back().segment == 2 * slot + 1 && sent.back().frame.control.type == AX25_SABM);
		bank.txComplete(2 * slot + 1, true, now + 2);
		receive(AX25_UA, ssid, false, false, now + 3);
		CHECK(bank[slot].up().state() == State::Up && bank[slot].down().state() == State::Up);
	}
};
DigiBankFixture *DigiBankFixture::current;
}

TEST(ax25_digi_window, "UNIT-AX25-SEGMENT-019", "MAXFRAME two buffers one direction independently of traffic and acknowledgements in reverse") {
	DigiBankFixture f;
	f.bank.setMaxFrame(2);
	f.connect(0, 2, 0);
	const auto &pair = f.bank[0];
	CHECK(pair.up().maxFrame() == 2 && pair.down().maxFrame() == 2);
	for (uint8_t sequence = 0; sequence < 3; ++sequence) {
		auto frame = incoming(AX25_I, true, true, false);
		frame.control.send_sequence = sequence;
		CHECK(f.bank.receive(frame, relay, false, 5 + sequence));
	}
	CHECK(pair.down().txBuffered() == 2 && pair.up().hasRxData());
	f.bank.txComplete(1, true, 10);
	f.bank.txComplete(1, true, 11);
	CHECK(pair.down().txOutstanding() == 2 && f.bank.buffered() == 3);
	CHECK(f.bank.receive(incoming(AX25_I, false, true, false), relay, false, 12));
	f.bank.txComplete(0, true, 13);
	CHECK(pair.up().txOutstanding() == 1 && pair.down().txOutstanding() == 2);
	auto ack = incoming(AX25_RR, true, false, false);
	ack.control.receive_sequence = 1;
	CHECK(f.bank.receive(ack, relay, false, 14));
	CHECK(pair.up().txOutstanding() == 0 && pair.down().txOutstanding() == 2);
	ack = incoming(AX25_RR, false, false, false);
	ack.control.receive_sequence = 2;
	CHECK(f.bank.receive(ack, relay, false, 15));
	CHECK(!pair.up().hasRxData() && pair.down().txBuffered() == 1);
	f.bank.txComplete(1, true, 16);
	ack.control.receive_sequence = 3;
	CHECK(f.bank.receive(ack, relay, false, 17));
	CHECK(f.bank.buffered() == 0);
}

TEST(ax25_digi_tx_pool_pressure, "UNIT-AX25-SEGMENT-020", "An intelligent relay holds its mailbox until a different link releases shared TX credit") {
	DigiBankFixture f;
	const auto enqueue = +[](uint8_t, const ax25_frame &, bool, uint32_t) { return true; };
	const auto cancel = +[](uint8_t, bool) { return true; };
	Ax25Link one(f.txPool, enqueue, cancel), two(f.txPool, enqueue, cancel),
		three(f.txPool, enqueue, cancel), four(f.txPool, enqueue, cancel);
	auto setup = incoming(AX25_SABM, true, true);
	setup.address_count = 2;
	for (auto *local : {&one, &two, &three, &four}) {
		CHECK(local->configure(target));
		local->receive(setup, 0);
		local->txComplete(true, 1);
		local->setMaxFrame(7);
		for (unsigned i = 0; i < 7; ++i) CHECK(local->sendData(payload, sizeof(payload)));
	}
	f.bank.setMaxFrame(7);
	f.connect(0, 2, 2);
	f.receive(AX25_I, 2, true, true, 6);
	f.bank.txComplete(1, true, 7);
	auto held = incoming(AX25_I, true, true, false);
	held.control.send_sequence = 1;
	CHECK(f.bank.receive(held, relay, false, 8));
	const auto &pair = f.bank[0];
	CHECK(pair.up().hasRxData() && pair.down().txOutstanding() == 1);
	CHECK(f.txPool.used() == 29 && f.txPool.sharedUsed() == 24);
	f.bank.expire(8 + Ax25Link::T2Ms);
	CHECK(f.sent.back().frame.control.type == AX25_RNR);
	CHECK(pair.up().hasRxData());
	one.txComplete(true, 1010);
	auto ack = incoming(AX25_RR, true, false, false);
	ack.address_count = 2;
	ack.control.receive_sequence = 1;
	one.receive(ack, 1011);
	CHECK(f.txPool.sharedUsed() == 23);
	f.bank.expire(8 + 2 * Ax25Link::T2Ms);
	CHECK(!pair.up().hasRxData() && pair.down().txBuffered() == 2);
	CHECK(f.txPool.sharedUsed() == 24 && f.sent.back().frame.control.type == AX25_RR);
}

TEST(ax25_digi_bank_capacity, "UNIT-AX25-SEGMENT-008", "Eight route pairs isolate SABM repeats and refuse a ninth on the reverse path") {
	DigiBankFixture f;
	f.receive(AX25_SABM, 2, true, true, 1);
	f.receive(AX25_SABM, 2, true, true, 2);
	CHECK(f.bank.active() == 1 && f.cleared == std::vector<uint8_t>{0});
	CHECK(f.sent.back().segment == 0 && f.sent.back().frame.control.type == AX25_UA);
	f.bank.txComplete(0, true, 3);
	f.bank.txComplete(1, true, 4);
	f.receive(AX25_UA, 2, false, false, 5);
	for (uint8_t slot = 1; slot < AX25_DIGI_CONTEXTS; ++slot) f.connect(slot, 2 + slot, 10 + 4 * slot);
	CHECK(f.bank.active() == AX25_DIGI_CONTEXTS);
	f.receive(AX25_SABM, 3, true, true, 42);
	CHECK(f.sent.back().segment == 2 && f.sent.back().frame.control.type == AX25_UA);
	f.bank.txComplete(2, true, 43);
	CHECK(f.bank[1].down().state() == State::Up && f.cleared.size() == AX25_DIGI_CONTEXTS);

	auto ninth = incoming(AX25_SABM, true, true, false);
	ninth.addresses[0].ssid = 10;
	CHECK(f.bank.receive(ninth, relay, false, 44));
	const auto &dm = f.sent.back();
	CHECK(dm.segment == AX25_DIGI_SEGMENTS && dm.frame.control.type == AX25_DM && !dm.frame.control.poll_final);
	CHECK(dm.frame.addresses[0].ssid == 1 && dm.frame.addresses[1].ssid == 10);
	CHECK(!dm.frame.addresses[0].address_flag && dm.frame.addresses[1].address_flag);
	CHECK(dm.frame.addresses[2].ssid == after.ssid && dm.frame.addresses[2].address_flag);
	CHECK(dm.frame.addresses[3].ssid == relay.ssid && dm.frame.addresses[3].address_flag);
	CHECK(dm.frame.addresses[4].ssid == before.ssid && !dm.frame.addresses[4].address_flag);
	CHECK(!f.bank.receive(incoming(AX25_UI, true, true), relay, false, 45));
	for (unsigned slot = 0; slot < AX25_DIGI_CONTEXTS; ++slot) {
		CHECK(f.bank[slot].up().state() == State::Up && f.bank[slot].down().state() == State::Up);
	}
}

TEST(ax25_digi_bank_isolation, "UNIT-AX25-SEGMENT-009", "Backpressure, route conflicts and release stay on the original pair") {
	DigiBankFixture f;
	f.connect(0, 2, 1);
	auto alternate = incoming(AX25_SABM, true, true);
	++alternate.addresses[4].ssid;
	CHECK(f.bank.receive(alternate, relay, false, 6));
	CHECK(f.sent.back().segment == AX25_DIGI_SEGMENTS && f.sent.back().frame.control.type == AX25_DM);
	CHECK(f.bank.active() == 1);
	f.connect(1, 3, 10);

	f.receive(AX25_I, 2, true, true, 16);
	f.bank.txComplete(1, true, 17);
	auto busy = incoming(AX25_RNR, false, false, false);
	CHECK(f.bank.receive(busy, relay, false, 18));
	auto second = incoming(AX25_I, true, true, false);
	second.control.send_sequence = 1;
	CHECK(f.bank.receive(second, relay, false, 19));
	CHECK(f.bank[0].buffered() == 2 && f.bank[0].down().peerIsBusy());
	CHECK(f.bank.buffered() == 2 && f.bank.nextWake(19) == Ax25Link::T2Ms);

	f.receive(AX25_I, 3, true, true, 20);
	CHECK(f.bank[1].down().dataPending() && f.bank.buffered() == 3);
	f.bank.txComplete(3, true, 21);
	auto ready = incoming(AX25_RR, false, false, false);
	ready.addresses[1].ssid = 3;
	ready.control.receive_sequence = 1;
	CHECK(f.bank.receive(ready, relay, false, 22));
	CHECK(f.bank[1].down().txAcknowledged() == 1 && f.bank[1].buffered() == 0);
	CHECK(f.bank[0].buffered() == 2 && f.bank[0].down().txAcknowledged() == 0);

	f.receive(AX25_DISC, 3, true, true, 23);
	f.bank.txComplete(2, true, 24);
	f.bank.txComplete(3, true, 25);
	f.receive(AX25_UA, 3, false, false, 26);
	CHECK(f.bank.active() == 1 && f.bank.buffered() == 2);
	CHECK(f.cleared.size() == 3 && f.cleared.back() == 2);
	f.connect(1, 4, 27);
	CHECK(f.bank[0].buffered() == 2 && f.bank[1].buffered() == 0);
	CHECK(f.cleared.back() == 2);
}

TEST(ax25_digi_reset_with_data, "UNIT-AX25-SEGMENT-010", "A reset with locally acknowledged data visibly releases both segments") {
	for (bool forward : {true, false}) {
		Fixture f;
		const uint8_t requester = forward ? 0 : 1;
		const uint8_t other = 1 - requester;
		const auto &resetLink = forward ? f.digi.up() : f.digi.down();
		const auto &otherLink = forward ? f.digi.down() : f.digi.up();
		f.receive(AX25_SABM, true, true, 1);
		f.digi.txComplete(0, true, 2);
		f.digi.txComplete(1, true, 3);
		f.receive(AX25_UA, false, false, 4);
		f.receive(AX25_I, forward, true, 5);
		f.digi.txComplete(other, true, 6);
		CHECK(otherLink.dataPending());
		auto second = incoming(AX25_I, forward, true);
		second.control.send_sequence = 1;
		CHECK(f.digi.receive(second, relay, false, 7));
		f.digi.expire(7 + Ax25Link::T2Ms);
		CHECK(resetLink.hasRxData() && f.digi.buffered() == 2);
		CHECK(f.sent.back().segment == requester && f.sent.back().frame.control.type == AX25_RNR &&
		      f.sent.back().frame.control.receive_sequence == 2);

		const auto start = f.sent.size();
		f.receive(AX25_SABM, forward, true, 1010);
		CHECK(f.sent[start].segment == requester && f.sent[start].frame.control.type == AX25_DM &&
		      f.sent[start].frame.control.poll_final && f.sent[start].tracked);
		CHECK(f.sent.size() == start + 2);
		CHECK(f.sent.back().segment == other && f.sent.back().frame.control.type == AX25_DISC);
		CHECK(resetLink.state() == State::Releasing && otherLink.state() == State::Disconnecting);
		f.digi.txComplete(requester, true, 1011);
		CHECK(resetLink.result() == Ax25Link::Result::Refused);
		// A retry cannot reopen one segment while its partner is disconnecting.
		f.receive(AX25_SABM, forward, true, 1012);
		f.verify(AX25_DM, requester, false, true);
		CHECK(resetLink.state() == State::Down);
		f.digi.txComplete(other, true, 1013);
		f.receive(AX25_UA, !forward, false, 1014);
		CHECK(!f.digi.active() && f.digi.buffered() == 0);
		f.receive(AX25_SABM, true, true, 1015);
		f.verify(AX25_UA, 0, false, true);
		f.digi.txComplete(0, true, 1016);
		f.verify(AX25_SABM, 1, true, true);
	}
}

TEST(ax25_digi_clean_reset, "UNIT-AX25-SEGMENT-011", "After data has drained a SABM from either end rebuilds both sequence spaces") {
	for (bool forward : {true, false}) {
		DigiBankFixture f;
		f.connect(0, 2, 1);
		f.connect(1, 3, 5);
		f.receive(AX25_I, 2, true, true, 10);
		f.bank.txComplete(1, true, 11);
		auto rr = incoming(AX25_RR, false, false, false);
		rr.control.receive_sequence = 1;
		CHECK(f.bank.receive(rr, relay, false, 12));
		CHECK(f.bank[0].buffered() == 0 && f.bank[0].up().rxSequence() == 1 &&
		      f.bank[0].down().txSequence() == 1);

		const uint8_t requester = forward ? 0 : 1;
		const uint8_t other = 1 - requester;
		const auto &firstLink = forward ? f.bank[0].up() : f.bank[0].down();
		const auto &otherLink = forward ? f.bank[0].down() : f.bank[0].up();
		f.receive(AX25_SABM, 2, forward, true, 13);
		CHECK(f.cleared == std::vector<uint8_t>({0, 2, 0}));
		CHECK(f.sent.back().segment == requester && f.sent.back().frame.control.type == AX25_UA);
		CHECK(firstLink.state() == State::Accepting && otherLink.state() == State::Down);
		f.bank.txComplete(requester, true, 14);
		CHECK(f.sent.back().segment == other && f.sent.back().frame.control.type == AX25_SABM);
		f.bank.txComplete(other, true, 15);
		f.receive(AX25_I, 2, forward, true, 16);
		CHECK(f.sent.back().segment == requester && f.sent.back().frame.control.type == AX25_RNR &&
		      f.sent.back().frame.control.receive_sequence == 0);
		f.receive(AX25_UA, 2, !forward, false, 17);
		CHECK(firstLink.state() == State::Up && otherLink.state() == State::Up);
		CHECK(f.bank[0].up().rxSequence() == 0 && f.bank[0].down().txSequence() == 0);
		CHECK(f.bank[1].up().state() == State::Up && f.bank[1].down().state() == State::Up);
		f.receive(AX25_I, 2, true, true, 18);
		CHECK(f.bank[0].up().rxSequence() == 1 && f.bank[0].down().dataPending());
	}
}

TEST(ax25_digi_reset_queue_full, "UNIT-AX25-SEGMENT-012", "Reset signalling and both releases survive temporary TX admission failure") {
	for (bool withData : {false, true}) {
		Fixture f;
		f.receive(AX25_SABM, true, true, 1);
		f.digi.txComplete(0, true, 2);
		f.digi.txComplete(1, true, 3);
		f.receive(AX25_UA, false, false, 4);
		f.receive(AX25_I, true, true, 5);
		f.digi.txComplete(1, true, 6);
		if (!withData) {
			auto rr = incoming(AX25_RR, false, false, false);
			rr.control.receive_sequence = 1;
			CHECK(f.digi.receive(rr, relay, false, 7));
		}

		f.accept = !withData;
		f.receive(AX25_SABM, true, true, 10);
		if (!withData) {
			f.accept = false;
			f.digi.txComplete(0, true, 10); // UA succeeded, but the follower SABM could not queue.
		}
		CHECK(f.digi.active() && f.digi.nextWake(10) == Ax25Link::T2Ms);
		const auto before = f.sent.size();
		f.accept = true;
		f.digi.expire(10 + Ax25Link::T2Ms);
		CHECK(f.sent.size() == before + 2 && f.sent[before].segment == 0 && f.sent.back().segment == 1);
		CHECK(f.sent[before].frame.control.type == (withData ? AX25_DM : AX25_DISC));
		CHECK(f.sent.back().frame.control.type == AX25_DISC);
	}
}

TEST(ax25_digi_setup_under_hold, "UNIT-AX25-SEGMENT-013", "Four SABM survive shared airtime pacing without bypassing the dispatcher") {
	static test_support::Fixture *radio;
	static Ax25Digis *owner;
	test_support::Fixture fixture;
	radio = &fixture;
	Ax25TxPool txPool;
	Ax25Digis bank{txPool, [](uint8_t segment, const ax25_frame &frame, bool tracked, uint32_t lifetime) {
		static constexpr void (*callbacks[])(bool, uint32_t) = {
			+[](bool sent, uint32_t now) { owner->txComplete(0, sent, now); },
			+[](bool sent, uint32_t now) { owner->txComplete(1, sent, now); },
			+[](bool sent, uint32_t now) { owner->txComplete(2, sent, now); },
			+[](bool sent, uint32_t now) { owner->txComplete(3, sent, now); },
			+[](bool sent, uint32_t now) { owner->txComplete(4, sent, now); },
			+[](bool sent, uint32_t now) { owner->txComplete(5, sent, now); },
			+[](bool sent, uint32_t now) { owner->txComplete(6, sent, now); },
			+[](bool sent, uint32_t now) { owner->txComplete(7, sent, now); },
		};
		auto routed = frame;
		owner->operator[](segment / 2).addPath(segment % 2, routed);
		uint8_t bytes[AX25_MAX_FRAME_SIZE];
		size_t length;
		CHECK(ax25_encode(&routed, bytes, sizeof(bytes), &length) == AX25_OK);
		return radio->dispatcher.queueAx25Link(bytes, length, tracked ? callbacks[segment] : nullptr,
			lifetime, AX25_LINK_CONTEXTS + segment);
	}, [](uint8_t segment, bool queuedOnly) {
		return radio->dispatcher.cancelAx25LinkTx(queuedOnly, AX25_LINK_CONTEXTS + segment);
	}, nullptr};
	owner = &bank;
	fixture.radio.airtime = 450;
	fixture.dispatcher.tx_band = {902000000, 928000000, 90};
	fixture.dispatcher.window = 3600000;
	fixture.begin(10);
	fixture.dispatcher.setAx25DigiRx(+[](const ax25_frame &, bool) { return false; });
	fixture.dispatcher.sendPacket(fixture.packet(), 0);
	fixture.dispatcher.loop();
	fixture.clock.now += 450;
	fixture.complete();
	const uint32_t burst = fixture.clock.now;
	for (uint8_t ssid = 2; ssid < 6; ++ssid) {
		auto sabm = incoming(AX25_SABM, true, true);
		sabm.addresses[0].ssid = ssid;
		CHECK(bank.receive(sabm, relay, false, burst));
	}
	CHECK(bank.active() == 4 && fixture.radio.attempts == 1);
	uint32_t lastStart = 100;
	unsigned answers = 0;
	for (fixture.clock.now += 50; fixture.clock.now < burst + 50000; fixture.clock.now += 50) {
		const auto now = fixture.clock.now;
		bank.expire(now);
		fixture.dispatcher.loop();
		if (!fixture.radio.active) continue;
		CHECK(now - lastStart >= 5012);
		lastStart = now;
		ax25_frame sent;
		const auto &raw = fixture.radio.sent.back();
		CHECK(ax25_decode(raw.data(), raw.size(), &sent) == AX25_OK);
		fixture.clock.now += 450;
		fixture.complete();
		if (sent.control.type == AX25_UA) {
			CHECK(sent.control.poll_final && fixture.clock.now < burst + 30000);
			++answers;
		} else {
			CHECK(sent.control.type == AX25_SABM);
			auto ua = incoming(AX25_UA, false, false);
			ua.addresses[1].ssid = sent.addresses[0].ssid;
			CHECK(bank.receive(ua, relay, false, fixture.clock.now));
		}
	}
	CHECK(answers == 4 && bank.active() == 4);
	for (unsigned slot = 0; slot < 4; ++slot) {
		CHECK(bank[slot].up().state() == State::Up && bank[slot].down().state() == State::Up);
	}
	CHECK(fixture.radio.attempts == 9 && fixture.dispatcher.getTotalAirTime() == 4050 && fixture.radio.no_lbt == 0);
}

TEST(ax25_digi_t3_default, "UNIT-AX25-SEGMENT-014", "Quiet relay segments whose polls receive Final remain connected") {
	DigiBankFixture f;
	f.connect(0, 2, 1);
	const uint32_t deadline = 2 + 600000;
	const auto before = f.sent.size();
	f.bank.expire(deadline - 1);
	CHECK(f.sent.size() == before);
	f.bank.expire(deadline);
	CHECK(f.sent.size() == before + 1 && f.sent.back().segment == 0);
	CHECK(f.sent.back().frame.control.type == AX25_RR && f.sent.back().frame.control.poll_final);
	f.bank.expire(deadline + 2);
	CHECK(f.sent.size() == before + 2 && f.sent.back().segment == 1);
	CHECK(f.sent.back().frame.control.type == AX25_RR && f.sent.back().frame.control.poll_final);
	f.bank.txComplete(0, true, deadline + 3);
	f.receive(AX25_RR, 2, true, false, deadline + 4);
	f.bank.txComplete(1, true, deadline + 5);
	f.receive(AX25_RNR, 2, false, false, deadline + 6);
	CHECK(f.bank.active() == 1 && f.bank.buffered() == 0);
	CHECK(f.bank[0].up().state() == State::Up && f.bank[0].down().state() == State::Up);
	CHECK(f.bank[0].down().peerIsBusy() && f.bank.nextWake(deadline + 6) == 599998);
}

TEST(ax25_digi_bounded_ua, "UNIT-AX25-SEGMENT-015", "An accepting relay preserves FIFO position and a single bounded UA deadline") {
	DigiBankFixture f;
	const uint32_t start = UINT32_MAX - 1000;
	const uint32_t deadline = start + Ax25Link::SetupRetryWindowMs;
	f.receive(AX25_SABM, 2, true, true, start);
	CHECK(f.sent.size() == 1 && f.sent.back().lifetime == Ax25Link::SetupRetryWindowMs);
	f.receive(AX25_SABM, 2, true, true, start + Ax25Link::T1Ms);
	CHECK(f.sent.size() == 1 && f.bank.nextWake(start + Ax25Link::T1Ms) == 2 * Ax25Link::T1Ms);
	const auto differentPoll = incoming(AX25_SABM, true, true, false);
	CHECK(f.bank.receive(differentPoll, relay, false, deadline - 1000));
	CHECK(f.sent.size() == 2 && f.sent.back().lifetime == 1000 && !f.sent.back().frame.control.poll_final);
	f.bank.expire(deadline - 1);
	CHECK(f.bank.active() == 1 && f.bank.nextWake(deadline - 1) == 1);
	f.bank.expire(deadline);
	CHECK(f.bank.active() == 0 && f.sent.size() == 2);
	CHECK(f.bank[0].up().result() == Ax25Link::Result::Timeout);
}

TEST(ax25_digi_t3_silent_segment, "UNIT-AX25-SEGMENT-016", "Only the silent segment enters recovery and its failure frees the pair") {
	DigiBankFixture f;
	const uint32_t start = UINT32_MAX - 1000;
	constexpr uint32_t interval = 15000;
	f.bank.setT3Interval(0);
	f.connect(0, 2, start);
	CHECK(f.bank.nextWake(start + interval) == Ax25Link::NoWake);
	f.bank.setT3Interval(interval);
	auto now = start + 1 + interval;
	const auto quiet = incoming(AX25_RR, false, false, false);
	for (unsigned attempt = 0; attempt <= Ax25Link::N2; ++attempt) {
		CHECK(f.bank.receive(quiet, relay, false, now - 1));
		CHECK(f.bank.nextWake(now - 1) == 1);
		const auto before = f.sent.size();
		f.bank.expire(now);
		CHECK(f.sent.size() == before + 1 && f.sent.back().segment == 0);
		CHECK(f.sent.back().frame.control.type == AX25_RR && f.sent.back().frame.control.poll_final);
		f.bank.txComplete(0, true, ++now);
		now += Ax25Link::T1Ms;
	}
	CHECK(f.bank.receive(quiet, relay, false, now - 1));
	f.bank.expire(now);
	CHECK(f.bank[0].up().state() == State::Disconnecting && f.bank[0].down().state() == State::Disconnecting);
	f.bank.txComplete(0, true, now + 1);
	f.bank.txComplete(1, true, now + 1);
	f.receive(AX25_UA, 2, true, false, now + 2);
	f.receive(AX25_UA, 2, false, false, now + 3);
	CHECK(f.bank.active() == 0 && f.bank.buffered() == 0);
	f.connect(0, 3, now + 4);
}

TEST(ax25_digi_busy_recovery_without_t3, "UNIT-AX25-SEGMENT-017", "T3 off retains RNR polling and N2 data recovery") {
	DigiBankFixture f;
	f.bank.setT3Interval(0);
	f.connect(0, 2, 1);
	f.receive(AX25_I, 2, true, true, 5);
	f.bank.txComplete(1, true, 6);
	uint32_t poll = 6;
	for (unsigned i = 0; i < 4 + Ax25Link::N2; ++i) {
		poll += Ax25Link::T1Ms;
		f.bank.expire(poll);
		CHECK(f.bank[0].up().state() == State::Up && f.bank[0].down().state() == State::Up);
		CHECK(f.sent.back().segment == 1 && f.sent.back().frame.control.type == AX25_RR &&
		      f.sent.back().frame.control.poll_final);
		f.bank.txComplete(1, true, poll);
		if (i < 4) f.receive(AX25_RNR, 2, false, false, poll + 1);
		CHECK(f.bank.nextWake(poll + 1) == Ax25Link::T1Ms - 1);
		CHECK(f.bank[0].buffered() == 1 && f.bank[0].down().peerIsBusy());
	}
	const auto deadline = poll + Ax25Link::T1Ms;
	f.bank.expire(deadline);
	CHECK(f.bank[0].up().state() == State::Disconnecting && f.bank[0].down().state() == State::Disconnecting);
	CHECK(f.bank[0].buffered() == 0);
	f.bank.txComplete(0, true, deadline + 1);
	f.bank.txComplete(1, true, deadline + 1);
	f.receive(AX25_UA, 2, true, false, deadline + 2);
	f.receive(AX25_UA, 2, false, false, deadline + 3);
	CHECK(f.bank.active() == 0);
}

TEST(ax25_digi_t3_during_recovery, "UNIT-AX25-SEGMENT-018", "A short T3 permits the same delayed data recovery as T3 off") {
	for (const uint32_t t3 : {0u, 8000u}) {
		DigiBankFixture f;
		f.bank.setT3Interval(t3);
		f.connect(0, 2, 1);
		f.receive(AX25_I, 2, true, true, 10);
		CHECK(f.bank[0].buffered() == 1);
		f.bank.txComplete(1, true, 5010);
		const auto upstream = incoming(AX25_RR, true, false, false);
		CHECK(f.bank.receive(upstream, relay, false, 15009));
		f.bank.expire(15010);
		CHECK(f.sent.back().segment == 1 && f.sent.back().frame.control.type == AX25_RR);
		f.bank.txComplete(1, true, 20010);
		CHECK(f.bank.receive(upstream, relay, false, 30008));
		f.bank.expire(30009);
		const auto before = f.sent.size();
		f.bank.expire(30010);
		CHECK(f.sent.size() == before + 1);
		CHECK(f.sent.back().segment == 1 && f.sent.back().frame.control.type == AX25_RR);
		CHECK(f.bank[0].up().state() == State::Up && f.bank[0].buffered() == 1);
		CHECK(!f.bank[0].down().timerRunning()); // Poll waiting for TX_DONE.
		f.bank.txComplete(1, true, 35010);

		auto rr = incoming(AX25_RR, false, false, false);
		rr.control.receive_sequence = 1;
		CHECK(f.bank.receive(rr, relay, false, 35011));
		CHECK(f.bank[0].buffered() == 0 && f.bank[0].down().remaining(35011) == Ax25Link::T1Ms - 1);
		CHECK(f.bank.receive(upstream, relay, false, 43010));
		f.bank.expire(43011); // Data acknowledged, but the poll still awaits Final.
		CHECK(f.sent.size() == before + 1 && f.bank[0].down().state() == State::Up);
		rr.control.poll_final = true;
		CHECK(f.bank.receive(rr, relay, false, 43012));
		CHECK(f.bank.nextWake(43012) == (t3 ? t3 - 2 : Ax25Link::NoWake));
		CHECK(f.bank[0].down().nextWake(43012, t3) == (t3 ? t3 : Ax25Link::NoWake));
		CHECK(f.sent.size() == before + 1 && f.bank.active() == 1);
	}
}

TEST(ax25_digi_adapts_per_segment, "UNIT-AX25-SEGMENT-022", "Only the relay segment with clean I-frame acknowledgments raises its window") {
	DigiBankFixture f;
	f.bank.setAdaptation(Ax25Link::Adaptation::Both);
	f.connect(0, 2, 1);
	const auto &pair = f.bank[0];
	for (unsigned i = 0; i < 8; ++i) {
		const auto now = 10 + i * 800;
		auto frame = incoming(AX25_I, true, true, false);
		frame.control.send_sequence = i;
		CHECK(f.bank.receive(frame, relay, false, now));
		f.bank.txComplete(1, true, now + 100);
		auto rr = incoming(AX25_RR, false, false, false);
		rr.control.receive_sequence = (i + 1) & 7;
		CHECK(f.bank.receive(rr, relay, false, now + 600));
	}
	CHECK(pair.down().maxFrame() == 2 && pair.down().smoothedRttMs() == 500 && pair.down().dataAcknowledged() == 8);
	CHECK(pair.up().maxFrame() == 1 && pair.up().dataT1Ms() == Ax25Link::T1Ms && pair.up().dataAcknowledged() == 0);
	CHECK(f.txPool.used() == 0);
}

TEST(review_ax25_pool_priority, "REVIEW-AX25-21-30-003", "One free shared credit rotates across waiting relay segments") {
	for (bool olderInFirstSlot : {false, true}) {
		DigiBankFixture f;
		const auto send = +[](uint8_t, const ax25_frame &, bool, uint32_t) { return true; };
		const auto cancel = +[](uint8_t, bool) { return true; };
		Ax25Link locals[]{{f.txPool, send, cancel}, {f.txPool, send, cancel},
				 {f.txPool, send, cancel}, {f.txPool, send, cancel}};
		auto setup = incoming(AX25_SABM, true, true);
		setup.address_count = 2;
		for (auto &local : locals) {
			CHECK(local.configure(target));
			local.receive(setup, 0);
			local.txComplete(true, 1);
			local.setMaxFrame(7);
			for (unsigned i = 0; i < 7; ++i) CHECK(local.sendData(payload, sizeof(payload)));
		}
		CHECK(f.txPool.sharedUsed() == Ax25TxPool::SharedCapacity);
		f.bank.setMaxFrame(7);
		f.connect(0, 2, 10);
		f.connect(1, 3, 20);

		const auto ingress = [&](uint8_t ssid, uint8_t ns, uint32_t now) {
			auto frame = incoming(AX25_I, true, true, false);
			frame.addresses[0].ssid = ssid;
			frame.control.send_sequence = ns & 7;
			CHECK(f.bank.receive(frame, relay, false, now));
		};
		auto localAck = setup;
		localAck.addresses[0].address_flag = false;
		localAck.addresses[1].address_flag = true;
		localAck.control.type = AX25_RR;
		localAck.control.poll_final = false;

		ingress(2, 0, 30);
		ingress(3, 0, 31);
		f.bank.txComplete(1, true, 32);
		f.bank.txComplete(3, true, 33);
		CHECK(f.bank[0].down().txOutstanding() == 1 && f.bank[1].down().txOutstanding() == 1);
		CHECK(f.txPool.sharedUsed() == Ax25TxPool::SharedCapacity);

		const uint8_t firstWaiting = olderInFirstSlot ? 2 : 3;
		const uint8_t secondWaiting = olderInFirstSlot ? 3 : 2;
		ingress(firstWaiting, 1, 34);
		ingress(secondWaiting, 1, 35);
		CHECK(f.bank[0].up().hasRxData() && f.bank[1].up().hasRxData());

		uint8_t forwarded[] = {1, 1};
		for (unsigned round = 1; round <= 4; ++round) {
			const auto time = 40 + round * Ax25Link::T2Ms;
			const unsigned winner = (round - 1) % 2;
			const unsigned other = 1 - winner;
			CHECK(f.bank.nextWake(time) == 0);
			locals[0].txComplete(true, time - 1);
			localAck.control.receive_sequence = round;
			locals[0].receive(localAck, time - 1);
			CHECK(f.txPool.sharedUsed() == Ax25TxPool::SharedCapacity - 1);
			CHECK(!locals[0].sendData(payload, sizeof(payload)));
			f.bank.expire(time);
			++forwarded[winner];
			CHECK(!f.bank[winner].up().hasRxData() && f.bank[winner].down().txBuffered() == forwarded[winner]);
			CHECK(f.bank[other].up().hasRxData() && f.bank[other].down().txBuffered() == forwarded[other]);
			CHECK(f.txPool.sharedUsed() == Ax25TxPool::SharedCapacity);
			f.bank.txComplete(2 * winner + 1, true, time + 1);
			ingress(2 + winner, forwarded[winner], time + 2);
			CHECK(f.bank[0].up().hasRxData() && f.bank[1].up().hasRxData());
		}

		// With two shared credits available on the same wake both waiters advance.
		const auto time = 41 + 5 * Ax25Link::T2Ms;
		for (unsigned slot : {0U, 1U}) {
			locals[slot].txComplete(true, time - 1);
			localAck.control.receive_sequence = slot == 0 ? 5 : 1;
			locals[slot].receive(localAck, time - 1);
		}
		CHECK(f.txPool.sharedUsed() == Ax25TxPool::SharedCapacity - 2);
		f.bank.expire(time);
		CHECK(!f.bank[0].up().hasRxData() && !f.bank[1].up().hasRxData());
		CHECK(f.bank[0].down().txBuffered() == 4 && f.bank[1].down().txBuffered() == 4);
	}
}

#ifdef CONFIG_ZEPHCORE_HYBRID_REPEATER
TEST(ax25_hybrid_pool_pressure, "UNIT-AX25-SEGMENT-029", "A hybrid relay keeps its reserved entry when local links fill the shared pool") {
	DigiBankFixture f;
	const auto enqueue = +[](uint8_t, const ax25_frame &, bool, uint32_t) { return true; };
	const auto cancel = +[](uint8_t, bool) { return true; };
	Ax25Link locals[]{{f.txPool, enqueue, cancel}, {f.txPool, enqueue, cancel},
			 {f.txPool, enqueue, cancel}, {f.txPool, enqueue, cancel}};
	auto setup = incoming(AX25_SABM, true, true);
	setup.address_count = 2;
	for (auto &local : locals) {
		CHECK(local.configure(target));
		local.receive(setup, 0);
		local.txComplete(true, 1);
		local.setMaxFrame(7);
		for (unsigned i = 0; i < 4; ++i) CHECK(local.sendData(payload, sizeof(payload)));
	}
	CHECK(f.txPool.used() == 16 && f.txPool.sharedUsed() == 12);
	CHECK(!locals[0].sendData(payload, sizeof(payload)));

	f.bank.setMaxFrame(7);
	f.connect(0, 2, 2);
	f.receive(AX25_I, 2, true, true, 6);
	f.bank.txComplete(1, true, 7);
	auto held = incoming(AX25_I, true, true, false);
	held.control.send_sequence = 1;
	CHECK(f.bank.receive(held, relay, false, 8));
	const auto &pair = f.bank[0];
	CHECK(pair.up().hasRxData() && pair.down().txOutstanding() == 1);
	f.bank.expire(8 + Ax25Link::T2Ms);
	CHECK(f.sent.back().frame.control.type == AX25_RNR);

	locals[0].txComplete(true, 1010);
	auto ack = incoming(AX25_RR, true, false, false);
	ack.address_count = 2;
	ack.control.receive_sequence = 1;
	locals[0].receive(ack, 1011);
	f.bank.expire(8 + 2 * Ax25Link::T2Ms);
	CHECK(!pair.up().hasRxData() && pair.down().txBuffered() == 2);
	CHECK(f.txPool.sharedUsed() == 12);
}
#endif
