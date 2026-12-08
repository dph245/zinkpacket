/* SPDX-License-Identifier: MIT */
#include "Ax25Digi.h"

#include <mesh/MeshCore.h>

#include <string.h>

namespace {
bool sameAddress(const ax25_address &a, const ax25_address &b)
{
	return a.ssid == b.ssid && a.callsign_length == b.callsign_length &&
		memcmp(a.callsign, b.callsign, a.callsign_length) == 0;
}
}

Ax25Digi::Segment Ax25Digi::match(const ax25_frame &frame) const
{
	if (frame.address_count != viaCount + 2 ||
	    frame.addresses[0].address_flag == frame.addresses[1].address_flag) return Unmatched;
	const bool forward = sameAddress(frame.addresses[1], source) && sameAddress(frame.addresses[0], destination);
	if (!forward && !(sameAddress(frame.addresses[1], destination) &&
			  sameAddress(frame.addresses[0], source))) return Unmatched;
	for (unsigned i = 0; i < viaCount; ++i) {
		const auto &hop = frame.addresses[i + 2];
		const unsigned original = forward ? i : viaCount - 1 - i;
		if (!sameAddress(via[original], hop) || hop.address_flag != (forward ? original < split : original > split)) {
			return Unmatched;
		}
	}
	return forward ? Upstream : Downstream;
}

bool Ax25Digi::start(const ax25_frame &frame, const ax25_address &digi)
{
	if (!digi.callsign_length || sameAddress(frame.addresses[0], frame.addresses[1]) ||
	    sameAddress(frame.addresses[0], digi) || sameAddress(frame.addresses[1], digi)) return false;
	const unsigned count = frame.address_count - 2;
	unsigned first = 0;
	while (first < count && frame.addresses[first + 2].address_flag) ++first;
	if (first == count || !sameAddress(frame.addresses[first + 2], digi)) return false;
	for (unsigned i = first + 1; i < count; ++i) {
		if (frame.addresses[i + 2].address_flag) return false;
	}
	source = frame.addresses[1];
	destination = frame.addresses[0];
	memcpy(via, frame.addresses + 2, count * sizeof(*via));
	viaCount = count;
	split = first;
	upstream.configure(destination);
	downstream.configure(source);
	downstreamStarted = false;
	inUse = true;
	return true;
}

bool Ax25Digi::receive(const ax25_frame &frame, const ax25_address &digi, bool extended, uint32_t now)
{
	if (frame.address_count <= 2 || frame.address_count > AX25_MAX_ADDRESSES ||
	    frame.control.type == AX25_UI) return false;
	auto segment = viaCount && sameAddress(digi, via[split]) ? match(frame) : Unmatched;
	if (!inUse && !extended && frame.control.type == AX25_SABM &&
	    frame.addresses[0].address_flag && !frame.addresses[1].address_flag &&
	    start(frame, digi)) {
		segment = Upstream;
	}
	if (segment == Unmatched) return false;
	if (extended) return inUse;
	if ((segment == Upstream ? upstreamRelease : downstreamRelease).pending) return true;
	// Both segments transmit the full address chain with the same PID and data.
	if (frame.control.type == AX25_I &&
	    AX25_MIN_FRAME_SIZE + viaCount * (AX25_CALLSIGN_SIZE + 1) +
	    frame.pid_length + frame.information_length > MAX_PACKET_PAYLOAD) return true;
	auto direct = frame;
	direct.address_count = 2;
	(segment == Upstream ? upstream : downstream).receive(direct, now);
	advance(now);
	return true;
}

void Ax25Digi::addPath(uint8_t segment, ax25_frame &frame) const
{
	frame.address_count = viaCount + 2;
	for (unsigned i = 0; i < viaCount; ++i) {
		const unsigned original = segment == Upstream ? viaCount - 1 - i : i;
		auto &hop = frame.addresses[i + 2];
		hop = via[original];
		hop.address_flag = segment == Upstream ? original >= split : original <= split;
	}
}

void Ax25Digi::advance(uint32_t now)
{
	using State = Ax25Link::State;
	if (!inUse) return;
	if (upstream.state() == State::Up && !downstreamStarted) {
		downstreamStarted = true;
		downstream.connect(destination);
	}
	const bool upstreamEnded = upstream.state() == State::Down;
	const bool downstreamEnded = downstreamStarted && downstream.state() == State::Down;
	if (upstreamRelease.pending || upstream.releaseAfterFailure ||
	    (downstreamEnded && upstream.state() == State::Up)) {
		close(upstream, upstreamRelease, now);
	}
	if (downstreamRelease.pending || downstream.releaseAfterFailure ||
	    (upstreamEnded && (downstream.state() == State::Up || downstream.state() == State::Connecting))) {
		close(downstream, downstreamRelease, now);
	}
	const bool releasing = upstreamRelease.pending || downstreamRelease.pending;
	if (!releasing && upstream.state() == State::Down && downstream.state() == State::Down) inUse = false;
	const bool ready = !releasing && upstream.state() == State::Up && downstream.state() == State::Up;
	const auto mode = ready ? Ax25Link::ReceiveMode::Forward : Ax25Link::ReceiveMode::Held;
	upstream.setReceiveMode(mode, now);
	downstream.setReceiveMode(mode, now);
	forwardPending = false;
	if (ready) {
		const bool forwardBlocked = forward(upstream, downstream, now);
		const bool reverseBlocked = forward(downstream, upstream, now);
		forwardPending = forwardBlocked || reverseBlocked;
		forwardAttempted = now;
	}
}

bool Ax25Digi::forward(Ax25Link &rx, Ax25Link &tx, uint32_t now)
{
	if (!rx.hasRxData() || !tx.canSendData()) return false;
	if (!tx.sendInformation(rx.rxData, rx.rxLength, rx.rxPid, rx.rxPidLength)) return true;
	rx.releaseReceive(now);
	return false;
}

void Ax25Digi::close(Ax25Link &link, Release &release, uint32_t now)
{
	using State = Ax25Link::State;
	if (link.state() != State::Up && link.state() != State::Connecting && !link.releaseAfterFailure) {
		release.pending = false;
		return;
	}
	if (release.pending && now - release.attempted < Ax25Link::T2Ms) return;
	if (!release.pending) release.started = now;
	release.attempted = now;
	link.disconnect(true, now - release.started < Ax25Link::T1Ms);
	release.pending = link.releaseAfterFailure;
}

void Ax25Digi::txComplete(uint8_t segment, bool sent, uint32_t now)
{
	(segment == Upstream ? upstream : downstream).txComplete(sent, now);
	advance(now);
}

void Ax25Digi::expire(uint32_t now)
{
	upstream.expire(now);
	downstream.expire(now);
	advance(now);
}

uint32_t Ax25Digi::nextWake(uint32_t now) const
{
	uint32_t wake = upstream.nextWake(now);
	const auto downstreamWake = downstream.nextWake(now);
	if (downstreamWake < wake) wake = downstreamWake;
	const Release *releases[] = {&upstreamRelease, &downstreamRelease};
	for (const auto *release : releases) {
		if (!release->pending) continue;
		const auto waited = now - release->attempted;
		const auto retry = waited < Ax25Link::T2Ms ? Ax25Link::T2Ms - waited : 0;
		if (retry < wake) wake = retry;
	}
	if (forwardPending) {
		const auto waited = now - forwardAttempted;
		const auto retry = waited < Ax25Link::T2Ms ? Ax25Link::T2Ms - waited : 0;
		if (retry < wake) wake = retry;
	}
	return wake;
}
