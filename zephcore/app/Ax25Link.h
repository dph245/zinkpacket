/* SPDX-License-Identifier: MIT */
#pragma once

#include "Ax25TxPool.h"

class Ax25Link {
public:
	enum class State { Down, Connecting, Up, Disconnecting, Accepting, Releasing };
	enum class Result { None, Connected, Released, Refused, Timeout, TxFailed, Reset };
	static constexpr uint32_t T1Ms = 10000;
	static constexpr uint32_t T2Ms = 1000;
	static constexpr uint32_t DefaultT3Ms = 180000;
	static constexpr unsigned N2 = 2;
	static constexpr uint32_t SetupRetryWindowMs = (N2 + 1) * T1Ms;
	static constexpr size_t MaxInfo = AX25_MAX_FRAME_SIZE - AX25_MIN_FRAME_SIZE - 1;
	static constexpr uint8_t MaxWindow = 7;
	enum class Adaptation : uint8_t { Off, T1, MaxFrame, Both };
	static constexpr uint16_t MinAdaptiveT1Ms = 3000, MaxAdaptiveT1Ms = 30000;

	// Tracked frames receive one terminal transmit result for their slot.
	using Send = bool (*)(uint8_t, const ax25_frame &, bool, uint32_t);
	using Cancel = bool (*)(uint8_t, bool);
	using AirtimeHeld = bool (*)();
	Ax25Link(Ax25TxPool &pool, Send send, Cancel cancel, uint8_t slot = 0, AirtimeHeld airtimeHeld = nullptr)
		: pool(pool), send(send), cancel(cancel), airtimeHeld(airtimeHeld), slot(slot) {}
	~Ax25Link() { releaseData(txCount); }
	Ax25Link(const Ax25Link &) = delete;
	Ax25Link &operator=(const Ax25Link &) = delete;

	bool configure(const ax25_address &address);
	bool connect(const ax25_address &address);
	bool connect(const char *route);
	size_t maxTxInfo() const;
	bool disconnect();
	bool disconnectAfterData();
	bool sendData(const uint8_t *data, size_t length);
	bool readData(uint8_t *data, size_t capacity, size_t &length, bool &more, uint32_t now);
	void receive(const ax25_frame &frame, uint32_t now);
	void txComplete(bool sent, uint32_t now);
	void expire(uint32_t now, uint32_t t3Interval = DefaultT3Ms);

	bool enabled() const { return local.callsign_length != 0; }
	State state() const { return current; }
	Result result() const { return lastResult; }
	unsigned attempts() const { return sentAttempts; }
	bool waitingForTx() const { return queued != Tx::None; }
	bool timerRunning() const { return t1Running; }
	uint32_t remaining(uint32_t now) const;
	uint32_t nextWake(uint32_t now, uint32_t t3Interval = DefaultT3Ms) const;
	static constexpr uint32_t NoWake = UINT32_MAX;
	unsigned txBuffered() const { return txCount; }
	unsigned txOutstanding() const { return (vs - va) & 7; }
	bool dataPending() const { return txCount != 0; }
	bool canSendData() const {
		return current == State::Up && !drainBeforeDisconnect && !pollOutstanding &&
			!recoveryPollPending && txCount < maxFrame();
	}
	uint8_t maxFrame() const {
		return !manualWindow && (adaptive == Adaptation::MaxFrame || adaptive == Adaptation::Both)
			? (cleanAcks == 8 ? 2 : 1) : configuredMaxFrame();
	}
	uint8_t configuredMaxFrame() const { return windowOverride ? windowOverride : defaultWindow; }
	void setMaxFrame(uint8_t window, uint32_t now = 0);
	void setAdaptation(Adaptation mode) { adaptive = mode; }
	Adaptation adaptation() const { return adaptive; }
	uint16_t dataT1Ms() const {
		return adaptive == Adaptation::T1 || adaptive == Adaptation::Both ? estimatedT1 : T1Ms;
	}
	uint16_t smoothedRttMs() const { return srtt; }
	uint32_t dataAcknowledged() const { return ackedData; }
	bool hasRxData() const { return rxAvailable; }
	unsigned dataRetries() const { return recoveryCount; }
	bool peerIsBusy() const { return peerBusy; }
	bool localIsBusy() const { return localBusy || receiveMode == ReceiveMode::Held; }
	bool rejectPending() const { return rejectSent; }
	unsigned txSequence() const { return vs; }
	unsigned txAcknowledged() const { return va; }
	unsigned rxSequence() const { return vr; }
	uint32_t dataSent() const { return sentData; }
	uint32_t dataRepeated() const { return repeatedData; }
	uint32_t dataReceived() const { return receivedData; }
	uint32_t duplicates() const { return duplicateData; }
	const ax25_address &localAddress() const { return local; }
	const ax25_address &peerAddress() const { return route.destination; }

private:
	friend class Ax25Links;
	friend class Ax25Digi;
	friend class Ax25Digis;
	enum class ReceiveMode { Endpoint, Held, Forward };
	enum class Tx { None, Control, Data, Poll, Answer };
	struct Route {
		ax25_address destination{};
		ax25_address via[AX25_MAX_VIA]{};
		uint8_t count = 0;
	};
	static Route returnRoute(const ax25_frame &frame);
	static bool parseRoute(const char *text, Route &outgoing);
	bool accepts(const ax25_frame &frame) const;
	bool matchesRoute(const ax25_frame &frame) const;
	bool connect(const Route &outgoing);
	bool disconnect(bool closeSetup, bool deferWhenFull);
	bool emit(const Route &to, ax25_frame_type type, bool command, bool pf, uint32_t lifetime = 0);
	void beginAnswer(State state, const ax25_frame &frame, uint32_t now, Result result = Result::None);
	uint32_t answerTimeout() const;
	uint32_t t3Remaining(uint32_t now, uint32_t interval) const;
	void tryAnswer(uint32_t now);
	bool answering() const { return current == State::Accepting || current == State::Releasing; }
	bool sendInformation(const uint8_t *data, size_t length, const uint8_t *pid, uint8_t pidLength,
			     bool waitForEntry = false);
	void cancelPoolWait() { pool.cancelWait(slot); }
	void setReceiveMode(ReceiveMode mode, uint32_t now);
	void releaseReceive(uint32_t now);
	bool queueData();
	bool startData();
	void continueData(uint32_t now);
	bool queuePoll();
	void sampleRtt(uint32_t elapsed);
	void noteLoss();
	void acknowledge(uint8_t nr, uint32_t now);
	void releaseData(unsigned count);
	void receiveInformation(const ax25_frame &frame, uint32_t now);
	void receiveSupervisory(const ax25_control &control, bool command, uint32_t now);
	void scheduleReply(ax25_frame_type type, bool final, uint32_t now);
	void immediateReply(ax25_frame_type type, bool final, uint32_t now);
	void cancelQueued();
	void finish(State state, Result result);

	Ax25TxPool &pool;
	Send send;
	Cancel cancel;
	AirtimeHeld airtimeHeld;
	uint8_t slot;
	ax25_address local{};
	Route route;
	State current = State::Down;
	Result lastResult = Result::None;
	unsigned sentAttempts = 0;
	uint32_t t1Started = 0, t3Started = 0;
	Tx queued = Tx::None;
	bool t1Running = false, t1Deferred = false;
	uint8_t vs = 0, va = 0, vr = 0;
	uint8_t txHead = 0, txCount = 0, replay = 0, queuedSequence = 0;
	uint8_t defaultWindow = 1, windowOverride = 0;
	Adaptation adaptive = Adaptation::Off;
	uint8_t cleanAcks = 0, ambiguous = 0;
	bool manualWindow = false;
	uint16_t srtt = 0, rttVar = 0, estimatedT1 = T1Ms, armedT1 = T1Ms;
	uint8_t recoveryCount = 0;
	bool dataAdmissionPending = false, recoveryPollPending = false;
	static constexpr uint32_t LocalAdmissionMs = 10000;
	uint32_t dataAdmissionStarted = 0, dataAdmissionAttempted = 0;
	bool pollOutstanding = false, peerBusy = false, localBusy = false, rejectSent = false;
	bool receivedInSequence = false;
	ReceiveMode receiveMode = ReceiveMode::Endpoint;
	bool replyPending = false, replyFinal = false;
	ax25_frame_type replyType = AX25_RR;
	uint32_t t2Started = 0, answerStarted = 0;
	bool answerFinal = false, waitingForAnswerDone = false;
	bool setupTimedOut = false, releaseAfterFailure = false, drainBeforeDisconnect = false;
	uint32_t sentData = 0, repeatedData = 0, receivedData = 0, duplicateData = 0;
	uint32_t ackedData = 0;
	uint8_t txWindow[MaxWindow];
	uint8_t rxData[MaxInfo], rxPid[2];
	uint8_t rxLength = 0, rxPidLength = 0, rxOffset = 0;
	bool rxAvailable = false, preserveRelayRx = false;
};

// The mesh thread owns the bank and its independent links.
class Ax25Links {
public:
	Ax25Links(Ax25TxPool &pool, Ax25Link::Send send, Ax25Link::Cancel cancel, Ax25Link::AirtimeHeld held = nullptr)
		: links{{pool, send, cancel, 0, held}, {pool, send, cancel, 1, held},
			{pool, send, cancel, 2, held}, {pool, send, cancel, 3, held},
#ifndef CONFIG_ZEPHCORE_HYBRID_REPEATER
			{pool, send, cancel, 4, held}, {pool, send, cancel, 5, held},
			{pool, send, cancel, 6, held}, {pool, send, cancel, 7, held},
#endif
		} {}

	Ax25Link &operator[](unsigned slot) { return links[slot]; }
	const ax25_address &localAddress() const { return links[0].localAddress(); }
	bool enabled() const { return links[0].enabled(); }
	bool idle() const;
	bool configure(const ax25_address &address);
	bool connect(unsigned slot, const char *text);
	void receive(const ax25_frame &frame, uint32_t now);
	void expire(uint32_t now);
	uint32_t nextWake(uint32_t now) const;
	void setT3Interval(uint32_t ms) { t3Interval = ms; }
	uint32_t getT3Interval() const { return t3Interval; }
	uint8_t defaultMaxFrame() const { return links[0].defaultWindow; }
	void setDefaultMaxFrame(uint8_t window);
	Ax25Link::Adaptation adaptation() const { return links[0].adaptation(); }
	void setAdaptation(Ax25Link::Adaptation mode);

private:
	Ax25Link links[AX25_LINK_CONTEXTS];
	uint32_t t3Interval = Ax25Link::DefaultT3Ms;
};
