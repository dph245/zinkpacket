/* SPDX-License-Identifier: MIT */
#include "Ax25Kiss.h"

#include <stdio.h>
#include <string.h>
#include <zephpacket/ax25.h>

void Ax25Kiss::poll()
{
	// Bound work per wake so sustained input cannot starve Companion or radio RX.
	int pending = stream.available();
	while (pending-- > 0) {
		const int byte = stream.read();
		if (byte < 0) break;
		const size_t length = decoder.push(byte);
		if (!length || decoder.data()[0] != 0) continue;  // Port 0, Data

		const size_t bodyLength = length - 1;
		uint8_t frame[MAX_PACKET_PAYLOAD];
		memcpy(frame, decoder.data() + 1, bodyLength);
		const uint16_t fcs = ax25_fcs(frame, bodyLength);
		frame[bodyLength] = fcs & 0xff;
		frame[bodyLength + 1] = fcs >> 8;
		if (dispatcher.queueAx25(frame, bodyLength + 2)) {
			++txQueued;
		} else {
			++txRejected;
		}
	}
}

void Ax25Kiss::onPacket(const uint8_t *frame, size_t length)
{
	uint8_t wire[2 + 2 * (1 + AX25_MAX_FRAME_SIZE - 2)];
	const auto size = kissEncodeFrame(0, frame, length, wire, sizeof(wire));
	// The mesh thread is the sole writer. Space can only grow before write().
	if (size && stream.availableForWrite() >= size && stream.write(wire, size) == size) {
		++rxForwarded;
	} else {
		++rxDropped;
	}
}

void Ax25Kiss::formatStats(char *reply, size_t capacity) const
{
	snprintf(reply, capacity, "tx_queued=%u tx_rejected=%u tx_sent=%u rx_forwarded=%u rx_dropped=%u",
		 (unsigned)txQueued, (unsigned)txRejected, (unsigned)dispatcher.getNumSentAx25(),
		 (unsigned)rxForwarded, (unsigned)rxDropped);
}
