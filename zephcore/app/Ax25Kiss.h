/* SPDX-License-Identifier: MIT */
#pragma once

#include "KissFraming.h"
#include <Stream.h>
#include <mesh/Dispatcher.h>

class Ax25Kiss {
public:
	Ax25Kiss(Stream &stream, mesh::Dispatcher &dispatcher) : stream(stream), dispatcher(dispatcher) {}

	// All calls belong to the mesh thread, including transport output.
	void poll();
	void onPacket(const uint8_t *frame, size_t length);
	void formatStats(char *reply, size_t capacity) const;
	void resetInput() { decoder.reset(); }

private:
	Stream &stream;
	mesh::Dispatcher &dispatcher;
	// One KISS type byte followed by the AX.25 body, before adding its FCS.
	KissDecoder<MAX_PACKET_PAYLOAD - 1> decoder;
	uint32_t txQueued = 0, txRejected = 0, rxForwarded = 0, rxDropped = 0;
};
