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
	if (!sameEndpoints(frame)) return Unmatched;
	const bool forward = sameAddress(frame.addresses[1], source);
	for (unsigned i = 0; i < viaCount; ++i) {
		const auto &hop = frame.addresses[i + 2];
		const unsigned original = forward ? i : viaCount - 1 - i;
		if (!sameAddress(via[original], hop) || hop.address_flag != (forward ? original < split : original > split)) {
			return Unmatched;
		}
	}
	return forward ? Upstream : Downstream;
}

bool Ax25Digi::sameEndpoints(const ax25_frame &frame) const
{
	return (sameAddress(frame.addresses[1], source) && sameAddress(frame.addresses[0], destination)) ||
		(sameAddress(frame.addresses[1], destination) && sameAddress(frame.addresses[0], source));
}

bool Ax25Digi::matches(const ax25_frame &frame, const ax25_address &digi) const
{
	return viaCount && sameAddress(digi, via[split]) && match(frame) != Unmatched;
}

int Ax25Digi::nextHop(const ax25_frame &frame, const ax25_address &digi)
{
	if (!frame.addresses[0].address_flag || frame.addresses[1].address_flag ||
	    !digi.callsign_length || sameAddress(frame.addresses[0], frame.addresses[1]) ||
	    sameAddress(frame.addresses[0], digi) || sameAddress(frame.addresses[1], digi)) return -1;
	const unsigned count = frame.address_count - 2;
	unsigned first = 0;
	while (first < count && frame.addresses[first + 2].address_flag) ++first;
	if (first == count || !sameAddress(frame.addresses[first + 2], digi)) return -1;
	for (unsigned i = first + 1; i < count; ++i) {
		if (frame.addresses[i + 2].address_flag) return -1;
	}
	return first;
}

void Ax25Digi::start(const ax25_frame &frame, uint8_t first)
{
	const unsigned count = frame.address_count - 2;
	source = frame.addresses[1];
	destination = frame.addresses[0];
	memcpy(via, frame.addresses + 2, count * sizeof(*via));
	viaCount = count;
	split = first;
	upstream.configure(destination);
	downstream.configure(source);
	initiating = Upstream;
	secondStarted = false;
	restarting = false;
	inUse = true;
}

bool Ax25Digi::receive(const ax25_frame &frame, const ax25_address &digi, bool extended, uint32_t now,
		      ClearReplies clearReplies)
{
	if (frame.address_count <= 2 || frame.address_count > AX25_MAX_ADDRESSES ||
	    frame.control.type == AX25_UI) return false;
	auto segment = viaCount && sameAddress(digi, via[split]) ? match(frame) : Unmatched;
	const bool alreadyActive = inUse;
	if (!alreadyActive && !extended && frame.control.type == AX25_SABM) {
		const int first = nextHop(frame, digi);
		if (first >= 0) {
			start(frame, first);
			segment = Upstream;
		}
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
	auto &link = segment == Upstream ? upstream : downstream;
	auto &other = segment == Upstream ? downstream : upstream;
	using State = Ax25Link::State;
	using Result = Ax25Link::Result;
	if (draining == Unmatched && frame.control.type == AX25_DISC &&
	    frame.addresses[0].address_flag && established() && (link.hasRxData() || other.dataPending())) {
		draining = segment;
		drainStarted = now;
		link.preserveRelayRx = true;
	}
	if (alreadyActive && frame.control.type == AX25_SABM && frame.addresses[0].address_flag) {
		if (link.state() == State::Down) {
			// The pair still owns the path while its other segment opens or closes.
			link.emit(Ax25Link::returnRoute(direct), AX25_DM, false, frame.control.poll_final);
			return true;
		}
		const bool hasData = buffered() != 0;
		if (upstream.state() == State::Up && downstream.state() == State::Up &&
		    (hasData || segment != initiating || upstream.receivedInSequence || downstream.receivedInSequence)) {
			if (clearReplies) clearReplies(upstream.slot);
			if (hasData) {
				link.beginAnswer(State::Releasing, direct, now, Result::Refused);
				if (segment == Upstream) close(downstream, downstreamRelease, now);
				else close(upstream, upstreamRelease, now);
				advance(now);
				return true;
			}
			// Start a fresh sequence space on both segments after a real reset.
			upstream.finish(State::Down, Result::None);
			downstream.finish(State::Down, Result::None);
			initiating = segment;
			secondStarted = false;
			restarting = true;
		}
	}
	link.receive(direct, now);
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
	forwardPending = false;
	if (draining != Unmatched) {
		auto &rx = draining == Upstream ? upstream : downstream;
		auto &tx = draining == Upstream ? downstream : upstream;
		rx.cancelPoolWait();
		upstream.setReceiveMode(Ax25Link::ReceiveMode::Held, now);
		downstream.setReceiveMode(Ax25Link::ReceiveMode::Held, now);
		if (tx.state() == State::Up && now - drainStarted < Ax25Link::SetupRetryWindowMs) {
			forwardPending = forward(rx, tx, now);
			forwardAttempted = now;
			if (rx.hasRxData() || tx.dataPending()) return;
		}
		rx.releaseReceive(now);
		rx.preserveRelayRx = false;
		draining = Unmatched;
		forwardPending = false;
	}
	auto &first = initiating == Upstream ? upstream : downstream;
	auto &second = initiating == Upstream ? downstream : upstream;
	if (first.state() == State::Up && !secondStarted) {
		secondStarted = true;
		second.connect(first.localAddress());
	}
	if (restarting && (first.state() == State::Down ||
	    (secondStarted && second.state() != State::Connecting))) {
		// A failed rebuild can leave the opposite station on the old link.
		if (second.state() == State::Down && second.result() != Ax25Link::Result::Refused &&
		    second.result() != Ax25Link::Result::Released) second.releaseAfterFailure = true;
		restarting = false;
	}
	const bool upstreamEnded = upstream.state() == State::Down && (initiating == Upstream || secondStarted);
	const bool downstreamEnded = downstream.state() == State::Down && (initiating == Downstream || secondStarted);
	if (upstreamRelease.pending || upstream.releaseAfterFailure ||
	    downstreamEnded) {
		close(upstream, upstreamRelease, now);
	}
	if (downstreamRelease.pending || downstream.releaseAfterFailure ||
	    upstreamEnded) {
		close(downstream, downstreamRelease, now);
	}
	const bool releasing = upstreamRelease.pending || downstreamRelease.pending;
	if (!releasing && upstream.state() == State::Down && downstream.state() == State::Down) inUse = false;
	const bool ready = !releasing && established();
	const auto mode = ready ? Ax25Link::ReceiveMode::Forward : Ax25Link::ReceiveMode::Held;
	upstream.setReceiveMode(mode, now);
	downstream.setReceiveMode(mode, now);
	if (ready) {
		const bool forwardBlocked = forward(upstream, downstream, now);
		const bool reverseBlocked = forward(downstream, upstream, now);
		forwardPending = forwardBlocked || reverseBlocked;
		forwardAttempted = now;
	} else {
		upstream.cancelPoolWait();
		downstream.cancelPoolWait();
	}
}

bool Ax25Digi::forward(Ax25Link &rx, Ax25Link &tx, uint32_t now)
{
	if (!rx.hasRxData() || !tx.canSendData()) {
		tx.cancelPoolWait();
		return false;
	}
	if (!tx.sendInformation(rx.rxData, rx.rxLength, rx.rxPid, rx.rxPidLength, true)) return true;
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

bool Ax25Digi::established() const
{
	using State = Ax25Link::State;
	return upstream.state() == State::Up && downstream.state() == State::Up;
}

void Ax25Digi::expire(uint32_t now, uint32_t t3Interval)
{
	upstream.expire(now, established() ? t3Interval : 0);
	downstream.expire(now, established() ? t3Interval : 0);
	advance(now);
}

uint32_t Ax25Digi::nextWake(uint32_t now, uint32_t t3Interval) const
{
	const auto interval = established() ? t3Interval : 0;
	uint32_t wake = upstream.nextWake(now, interval);
	const auto downstreamWake = downstream.nextWake(now, interval);
	if (downstreamWake < wake) wake = downstreamWake;
	if (draining != Unmatched) {
		const auto waited = now - drainStarted;
		const auto deadline = waited < Ax25Link::SetupRetryWindowMs ? Ax25Link::SetupRetryWindowMs - waited : 0;
		if (deadline < wake) wake = deadline;
	}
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


unsigned Ax25Digi::buffered() const
{
	return upstream.hasRxData() + upstream.txBuffered() + downstream.hasRxData() + downstream.txBuffered();
}

bool Ax25Digis::receive(const ax25_frame &frame, const ax25_address &digi, bool extended, uint32_t now)
{
	if (frame.address_count <= 2 || frame.address_count > AX25_MAX_ADDRESSES ||
	    frame.control.type == AX25_UI) return false;

	Ax25Digi *available = nullptr, *previous = nullptr;
	bool routeConflict = false;
	for (auto &pair : pairs) {
		const bool match = pair.matches(frame, digi);
		if (pair.active()) {
			if (match) {
				const bool owned = pair.receive(frame, digi, extended, now, clearReplies);
				retire(pair);
				return owned;
			}
			routeConflict |= pair.sameEndpoints(frame);
		} else {
			if (!available) available = &pair;
			if (match) previous = &pair;
		}
	}
	if (!extended && frame.control.type == AX25_SABM) {
		const int split = Ax25Digi::nextHop(frame, digi);
		if (split >= 0) {
			if (routeConflict || !available) {
				refuse(frame, split);
			} else {
				auto *pair = previous ? previous : available;
				if (clearReplies) clearReplies(2 * (pair - pairs));
				pair->receive(frame, digi, false, now);
			}
			return true;
		}
	}
	return previous && previous->receive(frame, digi, extended, now);
}

void Ax25Digis::refuse(const ax25_frame &frame, unsigned split) const
{
	ax25_frame reply{};
	reply.address_count = frame.address_count;
	reply.addresses[0] = frame.addresses[1];
	reply.addresses[1] = frame.addresses[0];
	reply.addresses[0].address_flag = false;
	reply.addresses[1].address_flag = true;
	for (unsigned i = 2; i < frame.address_count; ++i) {
		const unsigned original = frame.address_count + 1 - i;
		reply.addresses[i] = frame.addresses[original];
		reply.addresses[i].address_flag = original >= split + 2;
	}
	reply.control.type = AX25_DM;
	reply.control.poll_final = frame.control.poll_final;
	send(AX25_DIGI_SEGMENTS, reply, false, Ax25Link::T1Ms);
}

void Ax25Digis::retire(const Ax25Digi &pair) const
{
	if (!pair.active() && clearReplies) clearReplies(2 * (&pair - pairs));
}

void Ax25Digis::txComplete(uint8_t segment, bool sent, uint32_t now)
{
	auto &pair = pairs[segment / 2];
	pair.txComplete(segment % 2, sent, now);
	retire(pair);
}

void Ax25Digis::expire(uint32_t now)
{
	for (auto &pair : pairs) {
		if (!pair.active()) continue;
		pair.expire(now, t3Interval);
		retire(pair);
	}
}

uint32_t Ax25Digis::nextWake(uint32_t now) const
{
	uint32_t soonest = Ax25Link::NoWake;
	for (const auto &pair : pairs) {
		const uint32_t delay = pair.nextWake(now, t3Interval);
		if (delay < soonest) soonest = delay;
	}
	return soonest;
}

unsigned Ax25Digis::active() const
{
	unsigned count = 0;
	for (const auto &pair : pairs) count += pair.active();
	return count;
}

unsigned Ax25Digis::buffered() const
{
	unsigned count = 0;
	for (const auto &pair : pairs) count += pair.buffered();
	return count;
}

void Ax25Digis::setMaxFrame(uint8_t window)
{
	if (!window || window > Ax25Link::MaxWindow) return;
	for (auto &pair : pairs) {
		pair.upstream.defaultWindow = pair.downstream.defaultWindow = window;
	}
}

void Ax25Digis::setAdaptation(Ax25Link::Adaptation mode)
{
	for (auto &pair : pairs) {
		pair.upstream.setAdaptation(mode);
		pair.downstream.setAdaptation(mode);
	}
}
