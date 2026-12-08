/* SPDX-License-Identifier: MIT */
#pragma once

#include <zephpacket/ax25.h>

class Ax25Link {
public:
	enum class State { Down, Connecting, Up, Disconnecting };
	enum class Result { None, Connected, Released, Refused, Timeout, TxFailed };
	static constexpr uint32_t T1Ms = 10000;
	static constexpr unsigned N2 = 2;

	// Tracked commands receive one terminal transmit result. Responses are untracked.
	Ax25Link(bool (*send)(const ax25_frame &, bool), void (*cancel)()) : send(send), cancel(cancel) {}

	bool configure(const ax25_address &address);
	bool connect(const ax25_address &address);
	bool disconnect();
	void receive(const ax25_frame &frame);
	void txComplete(bool sent, uint32_t now);
	void expire(uint32_t now);

	bool enabled() const { return local.callsign_length != 0; }
	State state() const { return current; }
	Result result() const { return lastResult; }
	unsigned attempts() const { return sentAttempts; }
	bool waitingForTx() const { return queued; }
	bool timerRunning() const { return t1Running; }
	uint32_t remaining(uint32_t now) const;
	const ax25_address &localAddress() const { return local; }
	const ax25_address &peerAddress() const { return peer; }

private:
	bool emit(const ax25_address &to, ax25_frame_type type, bool command, bool pf);
	void finish(State state, Result result);

	bool (*send)(const ax25_frame &, bool);
	void (*cancel)();
	ax25_address local{}, peer{};
	State current = State::Down;
	Result lastResult = Result::None;
	unsigned sentAttempts = 0;
	uint32_t t1Started = 0;
	bool queued = false;
	bool t1Running = false;
};
