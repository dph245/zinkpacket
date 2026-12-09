/* SPDX-License-Identifier: MIT */
#pragma once

#include <app/Ax25Link.h>

// One segmented path. The endpoint state machines see direct frames.
// Only the radio boundary carries the original full VIA list.
class Ax25Digi {
public:
	using ClearReplies = void (*)(uint8_t);
	Ax25Digi(Ax25TxPool &pool, Ax25Link::Send send, Ax25Link::Cancel cancel, uint8_t firstSegment = 0,
		 Ax25Link::AirtimeHeld held = nullptr)
		: upstream(pool, send, cancel, firstSegment, held), downstream(pool, send, cancel, firstSegment + 1, held)
	{}

	bool receive(const ax25_frame &frame, const ax25_address &digi, bool extended, uint32_t now,
		     ClearReplies clearReplies = nullptr);
	void addPath(uint8_t segment, ax25_frame &frame) const;
	void txComplete(uint8_t segment, bool sent, uint32_t now);
	void expire(uint32_t now, uint32_t t3Interval = 0);
	uint32_t nextWake(uint32_t now, uint32_t t3Interval = 0) const;

	bool active() const { return inUse; }
	const Ax25Link &up() const { return upstream; }
	const Ax25Link &down() const { return downstream; }
	unsigned buffered() const;

private:
	friend class Ax25Digis;
	enum Segment : uint8_t { Upstream, Downstream, Unmatched };
	Segment match(const ax25_frame &frame) const;
	static int nextHop(const ax25_frame &frame, const ax25_address &digi);
	bool sameEndpoints(const ax25_frame &frame) const;
	bool matches(const ax25_frame &frame, const ax25_address &digi) const;
	void start(const ax25_frame &frame, uint8_t first);
	void advance(uint32_t now);
	bool established() const;
	struct Release {
		uint32_t started = 0, attempted = 0;
		bool pending = false;
	};
	void close(Ax25Link &link, Release &release, uint32_t now);
	bool forward(Ax25Link &rx, Ax25Link &tx, uint32_t now);

	Ax25Link upstream, downstream;
	ax25_address source{}, destination{}, via[AX25_MAX_VIA]{};
	uint8_t viaCount = 0, split = 0;
	bool inUse = false, secondStarted = false, restarting = false;
	Segment initiating = Upstream;
	Segment draining = Unmatched;
	uint32_t drainStarted = 0;
	Release upstreamRelease, downstreamRelease;
	bool forwardPending = false;
	uint32_t forwardAttempted = 0;
};


// The mesh thread owns all routed pairs and the single refusal slot.
class Ax25Digis {
public:
	using ClearReplies = Ax25Digi::ClearReplies;
	Ax25Digis(Ax25TxPool &pool, Ax25Link::Send send, Ax25Link::Cancel cancel, ClearReplies clearReplies,
		  Ax25Link::AirtimeHeld held = nullptr)
		: pairs{{pool, send, cancel, 0, held}, {pool, send, cancel, 2, held},
			{pool, send, cancel, 4, held}, {pool, send, cancel, 6, held},
#ifndef CONFIG_ZEPHCORE_HYBRID_REPEATER
			{pool, send, cancel, 8, held}, {pool, send, cancel, 10, held},
			{pool, send, cancel, 12, held}, {pool, send, cancel, 14, held},
#endif
		},
		  send(send), clearReplies(clearReplies)
	{}

	bool receive(const ax25_frame &frame, const ax25_address &digi, bool extended, uint32_t now);
	void txComplete(uint8_t segment, bool sent, uint32_t now);
	void expire(uint32_t now);
	uint32_t nextWake(uint32_t now) const;
	unsigned active() const;
	unsigned buffered() const;
	void setT3Interval(uint32_t ms) { t3Interval = ms; }
	uint32_t getT3Interval() const { return t3Interval; }
	uint8_t maxFrame() const { return pairs[0].upstream.defaultWindow; }
	void setMaxFrame(uint8_t window);
	Ax25Link::Adaptation adaptation() const { return pairs[0].upstream.adaptation(); }
	void setAdaptation(Ax25Link::Adaptation mode);
	const Ax25Digi &operator[](unsigned slot) const { return pairs[slot]; }

private:
	void refuse(const ax25_frame &frame, unsigned split) const;
	void retire(const Ax25Digi &pair) const;

	Ax25Digi pairs[AX25_DIGI_CONTEXTS];
	Ax25Link::Send send;
	ClearReplies clearReplies;
	uint32_t t3Interval = 600000;
};
