/* SPDX-License-Identifier: MIT */
#include "Ax25Link.h"

#include <string.h>

namespace {
bool sameAddress(const ax25_address &a, const ax25_address &b)
{
	return a.ssid == b.ssid && a.callsign_length == b.callsign_length &&
		memcmp(a.callsign, b.callsign, a.callsign_length) == 0;
}
}

bool Ax25Link::configure(const ax25_address &address)
{
	if (current != State::Down) return false;
	if (address.callsign_length) {
		ax25_frame probe{};
		probe.address_count = 2;
		probe.addresses[0] = probe.addresses[1] = address;
		probe.control.type = AX25_SABM;
		uint8_t bytes[AX25_MIN_FRAME_SIZE];
		size_t length;
		if (ax25_encode(&probe, bytes, sizeof(bytes), &length) != AX25_OK) return false;
	}
	local = address;
	peer = {};
	lastResult = Result::None;
	sentAttempts = 0;
	return true;
}

bool Ax25Link::emit(const ax25_address &to, ax25_frame_type type, bool command, bool pf)
{
	ax25_frame frame{};
	frame.address_count = 2;
	frame.addresses[0] = to;
	frame.addresses[1] = local;
	frame.addresses[0].address_flag = command;
	frame.addresses[1].address_flag = !command;
	frame.control.type = type;
	frame.control.poll_final = pf;
	return send(frame, command);
}

bool Ax25Link::connect(const ax25_address &address)
{
	if (!enabled() || current != State::Down || sameAddress(address, local) ||
	    !emit(address, AX25_SABM, true, true)) return false;
	peer = address;
	current = State::Connecting;
	lastResult = Result::None;
	sentAttempts = 0;
	queued = true;
	return true;
}

bool Ax25Link::disconnect()
{
	if (current != State::Up || !emit(peer, AX25_DISC, true, true)) return false;
	current = State::Disconnecting;
	lastResult = Result::None;
	sentAttempts = 0;
	queued = true;
	return true;
}

void Ax25Link::finish(State state, Result result)
{
	if (queued) cancel();
	queued = false;
	t1Running = false;
	current = state;
	lastResult = result;
}

void Ax25Link::receive(const ax25_frame &frame)
{
	const auto &source = frame.addresses[1];
	const auto &destination = frame.addresses[0];
	if (!enabled() || frame.address_count != 2 || !sameAddress(destination, local) ||
	    sameAddress(source, local) || destination.address_flag == source.address_flag) return;
	const auto type = frame.control.type;
	const bool pf = frame.control.poll_final;
	const bool samePeer = current != State::Down && sameAddress(source, peer);

	if (destination.address_flag) {
		if (type == AX25_SABM) {
			const bool accept = current == State::Down || (samePeer && current != State::Disconnecting);
			if (emit(source, accept ? AX25_UA : AX25_DM, false, pf) && current == State::Down) {
				peer = source;
				sentAttempts = 0;
				finish(State::Up, Result::Connected);
			}
		} else if (type == AX25_DISC) {
			const bool accept = samePeer && (current == State::Up || current == State::Disconnecting);
			if (emit(source, accept ? AX25_UA : AX25_DM, false, pf) && samePeer && current == State::Up) {
				finish(State::Down, Result::Released);
			}
		}
		return;
	}

	// A Final can also acknowledge the preceding attempt while a retry waits for CAD.
	if (!samePeer || !pf || !sentAttempts) return;
	if (current == State::Connecting && (type == AX25_UA || type == AX25_DM)) {
		finish(type == AX25_UA ? State::Up : State::Down,
		       type == AX25_UA ? Result::Connected : Result::Refused);
	} else if (current == State::Disconnecting && (type == AX25_UA || type == AX25_DM)) {
		finish(State::Down, Result::Released);
	}
}

void Ax25Link::txComplete(bool sent, uint32_t now)
{
	if (!queued) return;
	queued = false;
	if (!sent) {
		finish(State::Down, Result::TxFailed);
		return;
	}
	++sentAttempts;
	t1Started = now;
	t1Running = true;
}

uint32_t Ax25Link::remaining(uint32_t now) const
{
	const uint32_t elapsed = now - t1Started;
	return t1Running && elapsed < T1Ms ? T1Ms - elapsed : 0;
}

void Ax25Link::expire(uint32_t now)
{
	if (!t1Running || remaining(now) != 0) return;
	t1Running = false;
	if (sentAttempts > N2) {
		finish(State::Down, Result::Timeout);
	} else if (emit(peer, current == State::Connecting ? AX25_SABM : AX25_DISC, true, true)) {
		queued = true;
	} else {
		finish(State::Down, Result::TxFailed);
	}
}
