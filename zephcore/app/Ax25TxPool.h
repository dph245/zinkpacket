/* SPDX-License-Identifier: MIT */
#pragma once

#include <mesh/MeshCore.h>
#include <zephpacket/ax25.h>

// Each segment can hold one entry even when other links fill the shared quota.
// The mesh thread owns the pool and all borrowers.
class Ax25TxPool {
public:
	static constexpr unsigned Capacity = 24;
	static constexpr unsigned SharedCapacity = Capacity - AX25_LINK_CONTEXTS - AX25_DIGI_SEGMENTS;
	unsigned used() const { return __builtin_popcount(occupied); }
	unsigned sharedUsed() const { return shared; }

private:
	friend class Ax25Link;
	static constexpr uint8_t NoEntry = Capacity;
	static constexpr uint32_t Entries = (uint32_t{1} << Capacity) - 1;
	struct Information {
		uint8_t bytes[MAX_PACKET_PAYLOAD - AX25_MIN_FRAME_SIZE];
		uint8_t pidLength, length;
	};

	uint8_t acquire(bool extra)
	{
		const uint32_t available = Entries & ~occupied;
		if (!available || (extra && shared == SharedCapacity)) return NoEntry;
		const auto entry = __builtin_ctz(available);
		occupied |= uint32_t{1} << entry;
		shared += extra;
		return entry;
	}

	void release(uint8_t entry, bool extra)
	{
		occupied &= ~(uint32_t{1} << entry);
		shared -= extra;
	}

	Information frames[Capacity];
	uint32_t occupied = 0;
	uint8_t shared = 0;
};
