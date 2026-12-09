/* SPDX-License-Identifier: MIT */
#pragma once

#include <mesh/MeshCore.h>
#include <zephpacket/ax25.h>

// Each segment can hold one entry even when other links fill the shared quota.
// The mesh thread owns the pool and all borrowers.
class Ax25TxPool {
public:
#ifdef CONFIG_ZEPHCORE_HYBRID_REPEATER
	static constexpr unsigned Capacity = 24;
#else
	static constexpr unsigned Capacity = 48;
#endif
	static constexpr unsigned SharedCapacity = Capacity - AX25_LINK_CONTEXTS - AX25_DIGI_SEGMENTS;
	unsigned used() const { return __builtin_popcountll(occupied); }
	unsigned sharedUsed() const { return shared; }

private:
	friend class Ax25Link;
	static constexpr uint8_t NoEntry = Capacity;
	static constexpr uint8_t NoWaiter = AX25_DIGI_SEGMENTS;
	static constexpr uint64_t Entries = (uint64_t{1} << Capacity) - 1;
	struct Information {
		uint8_t bytes[MAX_PACKET_PAYLOAD - AX25_MIN_FRAME_SIZE];
		uint8_t pidLength, length;
	};

	uint8_t acquire(bool extra, uint8_t waiter)
	{
		const uint64_t available = Entries & ~occupied;
		if (!extra) cancelWait(waiter);
		if (extra && (!available || shared == SharedCapacity ||
			      (waiting && waiter != nextWaiting()))) {
			// A refused host write has no retained frame to wait on.
			if (waiter != NoWaiter) waiting |= 1U << waiter;
			return NoEntry;
		}
		if (!available) return NoEntry;
		const auto entry = __builtin_ctzll(available);
		occupied |= uint64_t{1} << entry;
		shared += extra;
		return entry;
	}

	uint8_t nextWaiting() const
	{
		const auto tail = waiting >> nextSegment;
		return tail ? nextSegment + __builtin_ctz(tail) : __builtin_ctz(waiting);
	}

	void cancelWait(uint8_t waiter)
	{
		if (waiter != NoWaiter) waiting &= ~(1U << waiter);
	}

	void admitted(bool extra, uint8_t waiter)
	{
		if (waiter == NoWaiter) return;
		cancelWait(waiter);
		if (extra) nextSegment = (waiter + 1) % AX25_DIGI_SEGMENTS;
	}

	void release(uint8_t entry, bool extra)
	{
		occupied &= ~(uint64_t{1} << entry);
		shared -= extra;
	}

	Information frames[Capacity];
	uint32_t sentAt[Capacity];
	uint64_t occupied = 0;
	uint8_t shared = 0;
	uint8_t nextSegment = 0;
	uint16_t waiting = 0;
};
