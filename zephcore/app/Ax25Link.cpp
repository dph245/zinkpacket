/* SPDX-License-Identifier: MIT */
#include "Ax25Link.h"

#include <mesh/Ax25Address.h>
#include <mesh/MeshCore.h>

#include <string.h>

namespace {
bool sameAddress(const ax25_address &a, const ax25_address &b)
{
	return a.ssid == b.ssid && a.callsign_length == b.callsign_length &&
		memcmp(a.callsign, b.callsign, a.callsign_length) == 0;
}

uint8_t nextSequence(uint8_t seq)
{
	return (seq + 1) & 7;
}

uint32_t timeLeft(uint32_t now, uint32_t started, uint32_t interval)
{
	const uint32_t elapsed = now - started;
	return elapsed < interval ? interval - elapsed : 0;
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
	route = {};
	lastResult = Result::None;
	setupTimedOut = false;
	sentAttempts = 0;
	rxAvailable = false;
	windowOverride = 0;
	manualWindow = false;
	srtt = rttVar = 0;
	estimatedT1 = T1Ms;
	sentData = repeatedData = receivedData = duplicateData = ackedData = 0;
	return true;
}

bool Ax25Link::emit(const Route &to, ax25_frame_type type, bool command, bool pf, uint32_t lifetime)
{
	ax25_frame frame{};
	frame.address_count = 2 + to.count;
	frame.addresses[0] = to.destination;
	for (unsigned i = 0; i < to.count; ++i) {
		frame.addresses[i + 2] = to.via[i];
		frame.addresses[i + 2].address_flag = false;
	}
	frame.addresses[1] = local;
	frame.addresses[0].address_flag = command;
	frame.addresses[1].address_flag = !command;
	frame.control.type = type;
	frame.control.poll_final = pf;
	if (type == AX25_I || type == AX25_RR || type == AX25_RNR || type == AX25_REJ) {
		frame.control.receive_sequence = vr;
	}
	if (type == AX25_I) {
		const auto index = txWindow[(txHead + ((queuedSequence - va) & 7)) % MaxWindow];
		const auto &info = pool.frames[index];
		frame.control.send_sequence = queuedSequence;
		memcpy(frame.pid, info.bytes, info.pidLength);
		frame.pid_length = info.pidLength;
		frame.information = info.bytes + info.pidLength;
		frame.information_length = info.length;
	}
	return send(slot, frame, command || lifetime != 0, lifetime);
}

bool Ax25Link::connect(const ax25_address &address)
{
	Route direct;
	direct.destination = address;
	return connect(direct);
}

bool Ax25Link::connect(const char *text)
{
	Route outgoing;
	return parseRoute(text, outgoing) && connect(outgoing);
}

bool Ax25Link::parseRoute(const char *text, Route &outgoing)
{
	constexpr char separators[] = " ,";
	const char *end = text + strcspn(text, separators);
	if (!parse_ax25_address(text, end, outgoing.destination)) return false;
	text = end + strspn(end, separators);
	end = text + strcspn(text, separators);
	if ((end - text == 3 && memcmp(text, "VIA", 3) == 0) ||
	    (end - text == 1 && *text == 'V')) {
		text = end + strspn(end, separators);
		if (!*text) return false;
	}
	while (*text) {
		end = text + strcspn(text, separators);
		if (outgoing.count == AX25_MAX_VIA ||
		    !parse_ax25_address(text, end, outgoing.via[outgoing.count])) return false;
		++outgoing.count;
		text = end + strspn(end, separators);
	}
	return true;
}

bool Ax25Link::connect(const Route &outgoing)
{
	if (!enabled() || current != State::Down || sameAddress(outgoing.destination, local) ||
	    !emit(outgoing, AX25_SABM, true, true)) return false;
	rxAvailable = false;
	route = outgoing;
	if (receiveMode == ReceiveMode::Endpoint) windowOverride = configuredMaxFrame();
	srtt = rttVar = 0;
	estimatedT1 = T1Ms;
	current = State::Connecting;
	lastResult = Result::None;
	setupTimedOut = false;
	sentAttempts = 0;
	queued = Tx::Control;
	return true;
}

bool Ax25Link::disconnect()
{
	return disconnect(false, false);
}

bool Ax25Link::disconnectAfterData()
{
	if (current == State::Up && dataPending() && !drainBeforeDisconnect) {
		drainBeforeDisconnect = true;
		return true;
	}
	return disconnect();
}

bool Ax25Link::disconnect(bool closeSetup, bool deferWhenFull)
{
	if (current != State::Up &&
	    !(closeSetup && (current == State::Connecting || releaseAfterFailure))) return false;
	cancelQueued();
	if (!emit(route, AX25_DISC, true, true)) {
		if (current != State::Down || !deferWhenFull) finish(State::Down, Result::TxFailed);
		releaseAfterFailure = deferWhenFull;
		return false;
	}
	finish(State::Disconnecting, Result::None);
	sentAttempts = 0;
	queued = Tx::Control;
	return true;
}

void Ax25Link::cancelQueued()
{
	if (waitingForTx()) cancel(slot, false);
	queued = Tx::None;
	t1Deferred = false;
}

void Ax25Link::finish(State state, Result result)
{
	setupTimedOut = current == State::Connecting && state == State::Down && result == Result::Timeout;
	releaseAfterFailure = receiveMode != ReceiveMode::Endpoint && current == State::Up &&
		state == State::Down && (result == Result::Timeout || result == Result::TxFailed);
	waitingForAnswerDone = false;
	drainBeforeDisconnect = false;
	cancelQueued();
	t1Running = false;
	dataAdmissionPending = recoveryPollPending = false;
	replyPending = replyFinal = false;
	vs = va = vr = 0;
	releaseData(txCount);
	txHead = replay = recoveryCount = 0;
	if (state == State::Down && current != State::Down) {
		windowOverride = 0;
		manualWindow = false;
	}
	cleanAcks = ambiguous = 0;
	if (receiveMode != ReceiveMode::Endpoint && !preserveRelayRx) rxAvailable = false;
	pollOutstanding = peerBusy = localBusy = rejectSent = receivedInSequence = false;
	current = state;
	lastResult = result;
}

bool Ax25Link::queueData()
{
	queuedSequence = (vs - replay) & 7;
	if (!emit(route, AX25_I, true, false)) return false;
	queued = Tx::Data;
	return true;
}

bool Ax25Link::startData()
{
	if (!dataPending() || waitingForTx() || pollOutstanding) return true;
	if (peerBusy) return t1Running || queuePoll();
	if (replay || (txOutstanding() < txCount && txOutstanding() < maxFrame())) return queueData();
	return true;
}

void Ax25Link::continueData(uint32_t now)
{
	if (dataAdmissionPending && timeLeft(now, dataAdmissionAttempted, T2Ms)) return;
	if (recoveryPollPending ? queuePoll() : startData()) {
		if (recoveryPollPending) ++recoveryCount;
		recoveryPollPending = false;
		dataAdmissionPending = false;
		return;
	}
	const bool paced = airtimeHeld && airtimeHeld();
	if (!paced && dataAdmissionPending && !timeLeft(now, dataAdmissionStarted, LocalAdmissionMs)) {
		finish(State::Down, Result::TxFailed);
	} else {
		if (!dataAdmissionPending || paced) dataAdmissionStarted = now;
		dataAdmissionAttempted = now;
		dataAdmissionPending = true;
	}
}

bool Ax25Link::queuePoll()
{
	if (!emit(route, localIsBusy() ? AX25_RNR : AX25_RR, true, true)) return false;
	queued = Tx::Poll;
	t1Running = false;
	return true;
}

size_t Ax25Link::maxTxInfo() const
{
	return MAX_PACKET_PAYLOAD - AX25_MIN_FRAME_SIZE - 1 - route.count * (AX25_CALLSIGN_SIZE + 1);
}

bool Ax25Link::sendData(const uint8_t *data, size_t length)
{
	const uint8_t pid = 0xf0;
	return length && sendInformation(data, length, &pid, 1);
}

void Ax25Link::setMaxFrame(uint8_t window, uint32_t now)
{
	if (window > MaxWindow) return;
	windowOverride = window;
	manualWindow = window != 0;
	if (current == State::Up) continueData(now);
}

bool Ax25Link::sendInformation(const uint8_t *data, size_t length, const uint8_t *pid, uint8_t pidLength,
			       bool waitForEntry)
{
	if (!canSendData() || length > maxTxInfo() + 1 - pidLength) return false;
	const auto waiter = waitForEntry ? slot : Ax25TxPool::NoWaiter;
	const bool extra = dataPending();
	const auto index = pool.acquire(extra, waiter);
	if (index == Ax25TxPool::NoEntry) return false;
	auto &info = pool.frames[index];
	memcpy(info.bytes, pid, pidLength);
	if (length) memcpy(info.bytes + pidLength, data, length);
	info.pidLength = pidLength;
	info.length = length;
	txWindow[(txHead + txCount) % MaxWindow] = index;
	++txCount;
	if (startData()) {
		pool.admitted(extra, waiter);
		return true;
	}
	pool.release(index, --txCount != 0);
	return false;
}

bool Ax25Link::readData(uint8_t *data, size_t capacity, size_t &length, bool &more, uint32_t now)
{
	if (!rxAvailable || !capacity) return false;
	const size_t left = rxLength - rxOffset;
	length = left < capacity ? left : capacity;
	memcpy(data, rxData + rxOffset, length);
	rxOffset += length;
	more = rxOffset < rxLength;
	if (!more) releaseReceive(now);
	return true;
}

void Ax25Link::setReceiveMode(ReceiveMode mode, uint32_t now)
{
	const bool wasHeld = receiveMode == ReceiveMode::Held;
	receiveMode = mode;
	if (wasHeld && mode == ReceiveMode::Forward && !rxAvailable) releaseReceive(now);
}

void Ax25Link::releaseReceive(uint32_t now)
{
	rxAvailable = false;
	if (!localBusy || receiveMode == ReceiveMode::Held) return;
	localBusy = false;
	if (replyPending && replyType == AX25_RNR && !replyFinal) scheduleReply(AX25_RR, false, now);
	else immediateReply(AX25_RR, false, now);
}

void Ax25Link::scheduleReply(ax25_frame_type type, bool final, uint32_t now)
{
	if (!replyPending) t2Started = now;
	replyPending = true;
	replyFinal |= final;
	replyType = type;
}

void Ax25Link::immediateReply(ax25_frame_type type, bool final, uint32_t now)
{
	if (emit(route, type, false, final || replyFinal)) {
		replyPending = replyFinal = false;
	} else {
		scheduleReply(type, final, now);
	}
}

void Ax25Link::sampleRtt(uint32_t elapsed)
{
	if (!elapsed) elapsed = 1;
	const uint32_t sample = elapsed < MaxAdaptiveT1Ms ? elapsed : MaxAdaptiveT1Ms;
	if (srtt) {
		const uint32_t error = sample > srtt ? sample - srtt : srtt - sample;
		rttVar = (3U * rttVar + error + 2) / 4;
		srtt = (7U * srtt + sample + 4) / 8;
	} else {
		srtt = sample;
		rttVar = (sample + 1) / 2;
	}
	const auto estimate = srtt + 4U * rttVar;
	if (estimate < MinAdaptiveT1Ms) estimatedT1 = MinAdaptiveT1Ms;
	else estimatedT1 = estimate < MaxAdaptiveT1Ms ? estimate : MaxAdaptiveT1Ms;
}

void Ax25Link::noteLoss()
{
	cleanAcks = 0;
	ambiguous = txOutstanding();
}

void Ax25Link::acknowledge(uint8_t nr, uint32_t now)
{
	const unsigned count = (nr - va) & 7;
	if (!count) return;
	ackedData += count;
	// One sample per cumulative ACK, from the newest unambiguously acknowledged I frame.
	if (!ambiguous && !pollOutstanding && !peerBusy) {
		sampleRtt(now - pool.sentAt[txWindow[(txHead + count - 1) % MaxWindow]]);
		cleanAcks += count;
		if (cleanAcks > 8) cleanAcks = 8;
	}
	ambiguous = count < ambiguous ? ambiguous - count : 0;
	if (queued == Tx::Data && unsigned((queuedSequence - va) & 7) < count) cancelQueued();
	releaseData(count);
	va = nr;
	if (!dataPending()) recoveryPollPending = false;
	if (replay > txOutstanding()) replay = txOutstanding();
	if (queued == Tx::Poll && !pollOutstanding && !dataPending()) cancelQueued();
	if (!pollOutstanding) {
		recoveryCount = 0;
		t1Running = queued != Tx::Poll && !recoveryPollPending && txOutstanding() != 0;
		t1Deferred = false;
		t1Started = now;
		armedT1 = dataT1Ms();
	}
}

void Ax25Link::releaseData(unsigned count)
{
	while (count--) {
		pool.release(txWindow[txHead], --txCount != 0);
		txHead = (txHead + 1) % MaxWindow;
	}
}

void Ax25Link::receiveInformation(const ax25_frame &frame, uint32_t now)
{
	if (receiveMode == ReceiveMode::Held) {
		localBusy = true;
		immediateReply(AX25_RNR, frame.control.poll_final, now);
		return;
	}
	const auto ns = frame.control.send_sequence;
	const bool poll = frame.control.poll_final;
	if (ns == vr && !rxAvailable) {
		if (frame.information_length) memcpy(rxData, frame.information, frame.information_length);
		rxLength = frame.information_length;
		memcpy(rxPid, frame.pid, frame.pid_length);
		rxPidLength = frame.pid_length;
		rxOffset = 0;
		rxAvailable = receivedInSequence = true;
		++receivedData;
		vr = nextSequence(vr);
		rejectSent = false;
		if (receiveMode == ReceiveMode::Forward) {
			localBusy = true;
			scheduleReply(AX25_RNR, poll, now);
		} else if (poll) immediateReply(AX25_RR, true, now);
		else scheduleReply(AX25_RR, false, now);
	} else if (receivedInSequence && nextSequence(ns) == vr) {
		++duplicateData;
		immediateReply(localIsBusy() ? AX25_RNR : AX25_RR, poll, now);
	} else if (ns == vr || localBusy) {
		localBusy = true;
		immediateReply(AX25_RNR, poll, now);
	} else if (!rejectSent || poll) {
		rejectSent = true;
		immediateReply(AX25_REJ, poll, now);
	}
}

void Ax25Link::receiveSupervisory(const ax25_control &control, bool command, uint32_t now)
{
	const bool wasBusy = peerBusy;
	peerBusy = control.type == AX25_RNR;
	if (command && control.poll_final) {
		if (receiveMode == ReceiveMode::Held) localBusy = true;
		immediateReply(localIsBusy() ? AX25_RNR : AX25_RR, true, now);
	}

	if (peerBusy && queued == Tx::Data) cancelQueued();
	if (!peerBusy && wasBusy && !pollOutstanding) {
		if (queued == Tx::Poll) cancelQueued();
		recoveryPollPending = false;
	}

	if (!command && control.poll_final) {
		if (queued == Tx::Poll) cancelQueued();
		recoveryPollPending = false;
		pollOutstanding = false;
		if (!txOutstanding()) recoveryCount = 0;
		if (peerBusy) {
			// A live but busy peer can be polled again at the existing T1 deadline.
			recoveryCount = 0;
			t1Running = dataPending();
		} else {
			t1Running = false;
			replay = txOutstanding();
			if (replay) noteLoss();
		}
		return;
	}
	if (!peerBusy && !pollOutstanding && txOutstanding() && (control.type == AX25_REJ || wasBusy)) {
		if (queued == Tx::Data && replay == txOutstanding()) return;
		if (recoveryCount >= N2) {
			finish(State::Down, Result::Timeout);
			return;
		}
		if (queued == Tx::Data || queued == Tx::Poll) cancelQueued();
		recoveryPollPending = false;
		replay = txOutstanding();
		noteLoss();
		t1Running = false;
		++recoveryCount;
	}
}

Ax25Link::Route Ax25Link::returnRoute(const ax25_frame &frame)
{
	Route incoming;
	incoming.destination = frame.addresses[1];
	incoming.count = frame.address_count - 2;
	for (unsigned i = 0; i < incoming.count; ++i) {
		incoming.via[i] = frame.addresses[frame.address_count - 1 - i];
	}
	return incoming;
}

bool Ax25Link::matchesRoute(const ax25_frame &frame) const
{
	if (frame.address_count != route.count + 2 || !sameAddress(frame.addresses[1], route.destination)) {
		return false;
	}
	for (unsigned i = 0; i < route.count; ++i) {
		if (!sameAddress(frame.addresses[frame.address_count - 1 - i], route.via[i])) return false;
	}
	return true;
}

bool Ax25Link::accepts(const ax25_frame &frame) const
{
	if (!enabled() || frame.address_count < 2 || frame.address_count > AX25_MAX_ADDRESSES ||
	    !sameAddress(frame.addresses[0], local) || sameAddress(frame.addresses[1], local) ||
	    frame.addresses[0].address_flag == frame.addresses[1].address_flag) return false;
	// Only the fully digipeated copy may enter the endpoint state machine.
	for (unsigned i = 2; i < frame.address_count; ++i) {
		if (!frame.addresses[i].address_flag) return false;
	}
	return true;
}

void Ax25Link::receive(const ax25_frame &frame, uint32_t now)
{
	if (!accepts(frame)) return;
	const auto &source = frame.addresses[1];
	const auto &destination = frame.addresses[0];
	const auto type = frame.control.type;
	const bool pf = frame.control.poll_final;
	const bool samePeer = current != State::Down && sameAddress(source, route.destination);
	if (samePeer && !matchesRoute(frame)) return;

	if (destination.address_flag) {
		if (type == AX25_SABM) {
			if (samePeer && current == State::Accepting) {
				// Keep the queued UA's position and original deadline on a retry.
				if (pf != answerFinal && (!waitingForTx() || cancel(slot, true))) {
					queued = Tx::None;
					answerFinal = pf;
					tryAnswer(now);
				}
				return;
			}
			if (samePeer && current == State::Up && dataPending()) {
				beginAnswer(State::Releasing, frame, now, Result::Reset);
			} else if (current == State::Down || (samePeer && current == State::Up)) {
				beginAnswer(State::Accepting, frame, now);
			} else {
				emit(returnRoute(frame), samePeer && current == State::Connecting ? AX25_UA : AX25_DM, false, pf);
			}
			return;
		}
		if (type == AX25_DISC) {
			if (samePeer && (current == State::Up || current == State::Accepting || current == State::Releasing)) {
				beginAnswer(State::Releasing, frame, now);
			} else {
				emit(returnRoute(frame), samePeer && current == State::Disconnecting ? AX25_UA : AX25_DM, false, pf);
			}
			return;
		}
		if (current == State::Down && pf) {
			emit(returnRoute(frame), AX25_DM, false, true);
			return;
		}
	}

	if (current == State::Down && setupTimedOut && type == AX25_UA && pf &&
	    !destination.address_flag && matchesRoute(frame)) {
		// The peer may have opened the link after our final setup attempt expired.
		if (emit(route, AX25_DM, false, false)) setupTimedOut = false;
		return;
	}

	if (current == State::Up && samePeer) {
		const bool command = destination.address_flag;
		const auto nr = frame.control.receive_sequence;
		const bool validAck = unsigned((nr - va) & 7) <= txOutstanding();
		if (type == AX25_DM && !command && (!pf || pollOutstanding)) {
			finish(State::Down, Result::Released);
		} else if (type == AX25_I && command && validAck &&
			   (receiveMode != ReceiveMode::Endpoint || (frame.pid_length == 1 && frame.pid[0] == 0xf0 &&
					    frame.information_length <= MaxInfo))) {
			t3Started = now;
			acknowledge(nr, now);
			if (!drainBeforeDisconnect || dataPending()) receiveInformation(frame, now);
		} else if ((type == AX25_RR || type == AX25_RNR || type == AX25_REJ) &&
			   validAck && (command || !pf || pollOutstanding)) {
			t3Started = now;
			if (txOutstanding() && (type == AX25_REJ || (type == AX25_RNR && nr == va))) noteLoss();
			acknowledge(nr, now);
			receiveSupervisory(frame.control, command, now);
		}
		if (drainBeforeDisconnect && !dataPending()) disconnect();
		else if (current == State::Up) continueData(now);
		return;
	}

	// A Final can also acknowledge the preceding attempt while a retry waits for CAD.
	if (destination.address_flag || !samePeer || !pf || !sentAttempts) return;
	if (current == State::Connecting && (type == AX25_UA || type == AX25_DM)) {
		t3Started = now;
		finish(type == AX25_UA ? State::Up : State::Down,
		       type == AX25_UA ? Result::Connected : Result::Refused);
	} else if (current == State::Disconnecting && (type == AX25_UA || type == AX25_DM)) {
		finish(State::Down, Result::Released);
	}
}

void Ax25Link::beginAnswer(State state, const ax25_frame &frame, uint32_t now, Result result)
{
	if (state == State::Accepting) {
		rxAvailable = false;
		if (receiveMode == ReceiveMode::Endpoint) windowOverride = configuredMaxFrame();
		srtt = rttVar = 0;
		estimatedT1 = T1Ms;
	}
	if (state == State::Releasing && result == Result::None) result = Result::Released;
	finish(state, result);
	route = returnRoute(frame);
	sentAttempts = 0;
	answerStarted = now;
	answerFinal = frame.control.poll_final;
	tryAnswer(now);
}

uint32_t Ax25Link::answerTimeout() const
{
	return current == State::Accepting ? SetupRetryWindowMs : T1Ms;
}

void Ax25Link::tryAnswer(uint32_t now)
{
	const uint32_t lifetime = timeLeft(now, answerStarted, answerTimeout());
	if (!lifetime) {
		if (waitingForTx() && !cancel(slot, true)) {
			waitingForAnswerDone = true;
			return;
		}
		queued = Tx::None;
		finish(State::Down, current == State::Accepting ? Result::Timeout : lastResult);
	} else if (!waitingForTx()) {
		t2Started = now;
		const bool refused = lastResult == Result::Refused || lastResult == Result::Reset;
		if (emit(route, refused ? AX25_DM : AX25_UA,
			 false, answerFinal, lifetime)) queued = Tx::Answer;
	}
}

void Ax25Link::txComplete(bool sent, uint32_t now)
{
	const auto sentFrame = queued;
	if (sentFrame == Tx::None) return;
	queued = Tx::None;
	t1Deferred = false;
	if (sentFrame == Tx::Answer) {
		if (current == State::Releasing) {
			finish(State::Down, lastResult);
		} else if (sent) {
			t3Started = now;
			finish(State::Up, Result::Connected);
		} else {
			finish(State::Down, Result::TxFailed);
		}
		return;
	}
	if (!sent) {
		finish(State::Down, Result::TxFailed);
		return;
	}
	if (sentFrame == Tx::Data) {
		++sentData;
		if (!replay) {
			if (va == vs) recoveryCount = 0;
			pool.sentAt[txWindow[(txHead + txOutstanding()) % MaxWindow]] = now;
			vs = nextSequence(vs);
		} else {
			++repeatedData;
			--replay;
		}
		if (!t1Running) {
			t1Started = now;
			armedT1 = dataT1Ms();
			t1Running = true;
		}
		if (remaining(now)) continueData(now);
		return;
	} else if (sentFrame == Tx::Poll) {
		pollOutstanding = true;
	} else {
		++sentAttempts;
	}
	t1Started = now;
	armedT1 = sentFrame == Tx::Poll && dataPending() ? dataT1Ms() : T1Ms;
	t1Running = true;
}

uint32_t Ax25Link::remaining(uint32_t now) const
{
	return t1Running ? timeLeft(now, t1Started, armedT1) : 0;
}

uint32_t Ax25Link::t3Remaining(uint32_t now, uint32_t interval) const
{
	return interval && current == State::Up && !waitingForTx() && !dataPending() && !pollOutstanding && !t1Running
		? timeLeft(now, t3Started, interval) : NoWake;
}

uint32_t Ax25Link::nextWake(uint32_t now, uint32_t t3Interval) const
{
	if (answering()) {
		if (waitingForAnswerDone) return NoWake;
		const uint32_t deadline = timeLeft(now, answerStarted, answerTimeout());
		const uint32_t retry = waitingForTx() ? NoWake : timeLeft(now, t2Started, T2Ms);
		return deadline < retry ? deadline : retry;
	}
	const uint32_t deadline = t1Running && !t1Deferred ? remaining(now) : t3Remaining(now, t3Interval);
	const uint32_t t2 = replyPending ? timeLeft(now, t2Started, T2Ms) : NoWake;
	const uint32_t retry = dataAdmissionPending ? timeLeft(now, dataAdmissionAttempted, T2Ms) : NoWake;
	const uint32_t wake = deadline < t2 ? deadline : t2;
	return wake < retry ? wake : retry;
}

void Ax25Link::expire(uint32_t now, uint32_t t3Interval)
{
	if (answering()) {
		if (nextWake(now) == 0) tryAnswer(now);
		return;
	}
	if (replyPending && !timeLeft(now, t2Started, T2Ms)) {
		t2Started = now; // If the shared queue is full, keep the pending response.
		immediateReply(replyType, replyFinal, now);
	}
	if (dataAdmissionPending && (!t1Running || remaining(now) || waitingForTx())) continueData(now);
	if (!t1Running) {
		if (t3Remaining(now, t3Interval) == 0) {
			recoveryCount = 0;
			// A poll denied by the local TX queue starts no peer recovery.
			if (!queuePoll()) t3Started = now;
		}
		return;
	}
	if (remaining(now) || t1Deferred) return;
	if (queued == Tx::Data) {
		// Defer only while the radio already owns this I frame.
		if (!cancel(slot, true)) {
			t1Deferred = true;
			return;
		}
		queued = Tx::None;
	}
	t1Running = false;
	if (current == State::Up) {
		dataAdmissionPending = false;
		if (dataPending()) {
			noteLoss();
			if (adaptive == Adaptation::T1 || adaptive == Adaptation::Both) {
				estimatedT1 = armedT1 < MaxAdaptiveT1Ms / 2 ? 2 * armedT1 : MaxAdaptiveT1Ms;
			}
		}
		if (recoveryCount >= N2) {
			finish(State::Down, Result::Timeout);
		} else if (queuePoll()) {
			++recoveryCount;
		} else if (airtimeHeld && airtimeHeld()) {
			recoveryPollPending = dataAdmissionPending = true;
			dataAdmissionStarted = dataAdmissionAttempted = now;
		} else {
			finish(State::Down, Result::TxFailed);
		}
	} else if (sentAttempts > N2) {
		finish(State::Down, Result::Timeout);
	} else if (emit(route, current == State::Connecting ? AX25_SABM : AX25_DISC, true, true)) {
		queued = Tx::Control;
	} else {
		finish(State::Down, Result::TxFailed);
	}
}

bool Ax25Links::idle() const
{
	for (const auto &link : links) {
		if (link.state() != Ax25Link::State::Down) return false;
	}
	return true;
}

bool Ax25Links::configure(const ax25_address &address)
{
	if (!idle() || !links[0].configure(address)) return false;
	for (unsigned i = 1; i < AX25_LINK_CONTEXTS; ++i) links[i].configure(address);
	return true;
}

bool Ax25Links::connect(unsigned slot, const char *text)
{
	Ax25Link::Route outgoing;
	if (slot >= AX25_LINK_CONTEXTS || !Ax25Link::parseRoute(text, outgoing)) return false;
	for (const auto &link : links) {
		if (link.state() != Ax25Link::State::Down &&
		    sameAddress(link.peerAddress(), outgoing.destination)) return false;
	}
	return links[slot].connect(outgoing);
}

void Ax25Links::receive(const ax25_frame &frame, uint32_t now)
{
	if (!links[0].accepts(frame)) return;
	const auto &source = frame.addresses[1];
	Ax25Link *available = nullptr;
	for (auto &link : links) {
		if (link.state() == Ax25Link::State::Down) {
			if (!available) available = &link;
		} else if (sameAddress(link.peerAddress(), source)) {
			link.receive(frame, now);
			return;
		}
	}
	const bool command = frame.addresses[0].address_flag;
	if (command && frame.control.type == AX25_SABM && available) {
		available->receive(frame, now);
	} else if (command && (frame.control.poll_final || frame.control.type == AX25_SABM ||
			       frame.control.type == AX25_DISC)) {
		links[0].emit(Ax25Link::returnRoute(frame), AX25_DM, false, frame.control.poll_final);
	} else if (!command && frame.control.type == AX25_UA) {
		for (auto &link : links) {
			if (link.setupTimedOut && link.matchesRoute(frame)) {
				link.receive(frame, now);
				return;
			}
		}
	}
}

void Ax25Links::expire(uint32_t now)
{
	for (auto &link : links) link.expire(now, t3Interval);
}

void Ax25Links::setDefaultMaxFrame(uint8_t window)
{
	if (window && window <= Ax25Link::MaxWindow) {
		for (auto &link : links) link.defaultWindow = window;
	}
}

void Ax25Links::setAdaptation(Ax25Link::Adaptation mode)
{
	for (auto &link : links) link.setAdaptation(mode);
}

uint32_t Ax25Links::nextWake(uint32_t now) const
{
	uint32_t soonest = Ax25Link::NoWake;
	for (const auto &link : links) {
		const auto delay = link.nextWake(now, t3Interval);
		if (delay < soonest) soonest = delay;
	}
	return soonest;
}
