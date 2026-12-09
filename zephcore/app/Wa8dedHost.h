/* SPDX-License-Identifier: MIT */
#pragma once

#include <app/Ax25Link.h>
#include <Stream.h>

class Wa8dedHost {
public:
	Wa8dedHost(Stream &stream, Ax25Links &links, bool (*setAddress)(const ax25_address &),
		   unsigned (*freeBufferBlocks)())
		: stream(stream), links(links), setAddress(setAddress), freeBufferBlocks(freeBufferBlocks) {}

	void reset();
	void observeLinks();
	void sendConnectTexts();
	void poll(uint32_t now);
	bool monitorEnabled() const { return binary && monitorMask; }
	void observeFrame(const ax25_frame &frame, bool transmitted);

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
	void pollPendingChannels();
	void connectTextCommand(const char *arg);
	void monitorCommand(const char *arg);
	void pollMonitor();
	void message(uint8_t code, const char *text = nullptr);

	Stream &stream;
	Ax25Links &links;
	bool (*setAddress)(const ax25_address &);
	unsigned (*freeBufferBlocks)();
	static constexpr size_t Depth = 4;
	struct ChannelStatus {
		Status events[Depth]{};
		uint8_t oldest = 0, count = 0;
		Ax25Link::State lastState = Ax25Link::State::Down;
		bool newIncoming = false;
	};
	void observeLink(unsigned slot);
	ChannelStatus status[AX25_LINK_CONTEXTS];

	static constexpr size_t MonitorDepth = 4;
	static constexpr size_t MaxMonitorInfo = AX25_MAX_FRAME_SIZE - AX25_MIN_FRAME_SIZE;
	struct MonitorFrame {
		ax25_frame frame;
		uint8_t info[MaxMonitorInfo];
		bool transmitted;
	};
	MonitorFrame monitor[MonitorDepth];
	uint8_t monitorMask = 0, monitorOldest = 0, monitorCount = 0;
	bool monitorInfoPending = false;

	static constexpr size_t MaxConnectText = 120;
	char connectText[MaxConnectText + 1]{};
	uint8_t connectTextMode = 0;

	// Channel, type, count, 256 payload bytes and a string terminator.
	uint8_t input[260];
	size_t used = 0;
	bool binary = false;
	bool terminalOverflow = false;
};
