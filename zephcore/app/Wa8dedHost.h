/* SPDX-License-Identifier: MIT */
#pragma once

#include <app/Ax25Link.h>
#include <Stream.h>

class Wa8dedHost {
public:
	Wa8dedHost(Stream &stream, Ax25Links &links, bool (*setAddress)(const ax25_address &))
		: stream(stream), links(links), setAddress(setAddress) {}

	void reset();
	void observeLinks();
	void poll(uint32_t now);

private:
	struct Status {
		const char *message;
		ax25_address peer;
	};

	void terminalByte(uint8_t byte);
	void hostByte(uint8_t byte, uint32_t now);
	void handlePacket(uint32_t now);
	void queryPoll(char selector, uint32_t now);
	void queryStatus();
	void message(uint8_t code, const char *text = nullptr);

	Stream &stream;
	Ax25Links &links;
	bool (*setAddress)(const ax25_address &);
	static constexpr size_t Depth = 4;
	struct ChannelStatus {
		Status events[Depth]{};
		uint8_t oldest = 0, count = 0;
		Ax25Link::State lastState = Ax25Link::State::Down;
	};
	void observeLink(unsigned slot);
	ChannelStatus status[AX25_LINK_CONTEXTS];

	// Channel, type, count, 256 payload bytes and a string terminator.
	uint8_t input[260];
	size_t used = 0;
	bool binary = false;
	bool terminalOverflow = false;
};
