/* SPDX-License-Identifier: MIT */
#pragma once

#include <app/Ax25Link.h>

// One segmented path. The endpoint state machines see direct frames.
// Only the radio boundary carries the original full VIA list.
class Ax25Digi {
public:
	Ax25Digi(Ax25Link::Send send, Ax25Link::Cancel cancel)
		: upstream(send, cancel, Upstream), downstream(send, cancel, Downstream)
	{}

	bool receive(const ax25_frame &frame, const ax25_address &digi, bool extended, uint32_t now);
	void addPath(uint8_t segment, ax25_frame &frame) const;
	void txComplete(uint8_t segment, bool sent, uint32_t now);
	void expire(uint32_t now);
	uint32_t nextWake(uint32_t now) const;

	bool active() const { return inUse; }
	const Ax25Link &up() const { return upstream; }
	const Ax25Link &down() const { return downstream; }

private:
	enum Segment : uint8_t { Upstream, Downstream, Unmatched };
	Segment match(const ax25_frame &frame) const;
	bool start(const ax25_frame &frame, const ax25_address &digi);
	void advance(uint32_t now);
	struct Release {
		uint32_t started = 0, attempted = 0;
		bool pending = false;
	};
	void close(Ax25Link &link, Release &release, uint32_t now);
	bool forward(Ax25Link &rx, Ax25Link &tx, uint32_t now);

	Ax25Link upstream, downstream;
	ax25_address source{}, destination{}, via[AX25_MAX_VIA]{};
	uint8_t viaCount = 0, split = 0;
	bool inUse = false, downstreamStarted = false;
	Release upstreamRelease, downstreamRelease;
	bool forwardPending = false;
	uint32_t forwardAttempted = 0;
};
