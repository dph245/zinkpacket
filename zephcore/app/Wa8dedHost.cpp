/* SPDX-License-Identifier: MIT */
#include "Wa8dedHost.h"

#include <mesh/Ax25Address.h>
#include <mesh/MeshCore.h>
#include <stdio.h>
#include <string.h>

namespace {
constexpr uint8_t LinkChannel = 1;
constexpr uint8_t Ok = 0, Text = 1, Error = 2, LinkStatus = 3, ConnectedData = 7;

void formatAddress(char *out, size_t capacity, const ax25_address &address)
{
	if (!address.callsign_length) {
		snprintf(out, capacity, "NOCALL");
	} else if (address.ssid) {
		snprintf(out, capacity, "%.*s-%u", address.callsign_length, address.callsign, (unsigned)address.ssid);
	} else {
		snprintf(out, capacity, "%.*s", address.callsign_length, address.callsign);
	}
}
}

void Wa8dedHost::reset()
{
	oldest = count = used = 0;
	lastState = link.state();
	binary = terminalOverflow = false;
}

void Wa8dedHost::observeLink()
{
	using State = Ax25Link::State;
	using Result = Ax25Link::Result;
	const auto state = link.state();
	if (state == lastState) return;
	lastState = state;
	const char *text = nullptr;
	if (state == State::Up) text = "CONNECTED to";
	if (state == State::Down) {
		switch (link.result()) {
		case Result::Refused: text = "BUSY fm"; break;
		case Result::TxFailed:
		case Result::Timeout: text = "LINK FAILURE with"; break;
		default: text = "DISCONNECTED fm"; break;
		}
	}
	if (!text) return;
	// Keep the newest transitions if the host stops polling.
	if (count == Depth) {
		oldest = (oldest + 1) % Depth;
		--count;
	}
	statuses[(oldest + count++) % Depth] = {text, link.peerAddress()};
}

void Wa8dedHost::poll(uint32_t now)
{
	observeLink();
	int budget = stream.available();
	// There is one UART writer. Reserve room for a complete response before
	// consuming its request. The ISR can only make additional room.
	while (budget-- > 0 && stream.availableForWrite() >= int(Ax25Link::MaxInfo + 3)) {
		const int byte = stream.read();
		if (byte < 0) break;
		if (binary) hostByte(byte, now);
		else terminalByte(byte);
	}
}

void Wa8dedHost::terminalByte(uint8_t byte)
{
	if (byte == '\x1b' || byte == '\x18') {
		used = 0;
		terminalOverflow = false;
		stream.write('*');
	} else if (byte == '\r') {
		input[used] = 0;
		const char *command = reinterpret_cast<const char *>(input);
		binary = !terminalOverflow &&
			(strcmp(command, "JHOST1") == 0 || strcmp(command, "JHOST 1") == 0);
		used = 0;
		terminalOverflow = false;
		if (!binary) stream.write('*');
	} else if (byte >= ' ' && byte <= '~') {
		if (used < sizeof(input) - 1) input[used++] = byte;
		else terminalOverflow = true;
	}
}

void Wa8dedHost::hostByte(uint8_t byte, uint32_t now)
{
	input[used++] = byte;
	if (used >= 4 && used == size_t(input[2]) + 4) {
		input[used] = 0;
		handlePacket(now);
		used = 0;
	}
}

void Wa8dedHost::message(uint8_t code, const char *text)
{
	const uint8_t header[] = {input[0], code};
	stream.write(header, sizeof(header));
	if (text) stream.write(reinterpret_cast<const uint8_t *>(text), strlen(text) + 1);
}

void Wa8dedHost::queryPoll(char selector, uint32_t now)
{
	if (input[0] != LinkChannel) {
		message(Ok);
		return;
	}
	if (selector != '0' && count) {
		const auto &event = statuses[oldest];
		char peer[12], text[48];
		formatAddress(peer, sizeof(peer), event.peer);
		snprintf(text, sizeof(text), "(1) %s %s", event.message, peer);
		message(LinkStatus, text);
		oldest = (oldest + 1) % Depth;
		--count;
		return;
	}
	if (selector != '1' && link.hasRxData()) {
		uint8_t data[Ax25Link::MaxInfo];
		size_t length;
		bool more;
		if (link.readData(data, sizeof(data), length, more, now) && length) {
			const uint8_t header[] = {LinkChannel, ConnectedData, uint8_t(length - 1)};
			stream.write(header, sizeof(header));
			stream.write(data, length);
			return;
		}
	}
	message(Ok);
}

void Wa8dedHost::queryStatus()
{
	if (input[0] == 0) {
		message(Text, "0 0");
		return;
	}
	using State = Ax25Link::State;
	const bool sent = link.txSequence() != link.txAcknowledged();
	const bool queued = link.dataPending() && !sent;
	unsigned state = 0;
	switch (link.state()) {
	case State::Down: break;
	case State::Connecting:
	case State::Accepting: state = 1; break;
	case State::Disconnecting:
	case State::Releasing: state = 3; break;
	case State::Up:
		if (link.localIsBusy() && link.rejectPending()) state = link.peerIsBusy() ? 15 : 13;
		else if (link.localIsBusy()) state = link.peerIsBusy() ? (sent ? 12 : 9) : (sent ? 10 : 7);
		else state = link.peerIsBusy() ? (sent ? 11 : 8) : (sent ? 6 : 4);
		break;
	}
	char text[40];
	snprintf(text, sizeof(text), "%u %u %u %u %u %u",
		 (unsigned)count, (unsigned)link.hasRxData(), (unsigned)queued, (unsigned)sent,
		 link.state() == State::Up ? link.dataRetries() : link.attempts(), state);
	message(Text, text);
}

void Wa8dedHost::handlePacket(uint32_t now)
{
	const uint8_t channel = input[0];
	if (channel > LinkChannel) {
		message(Error, "INVALID CHANNEL");
		return;
	}
	const size_t length = size_t(input[2]) + 1;
	using State = Ax25Link::State;
	if (input[1] == 0) {
		if (channel != LinkChannel || link.state() != State::Up) message(Error, "LINK NOT CONNECTED");
		else if (length > MAX_PACKET_PAYLOAD - AX25_MIN_FRAME_SIZE - 1) message(Error, "FRAME TOO LONG");
		else if (!link.sendData(input + 3, length)) message(Error, "TNC BUSY - LINE IGNORED");
		else message(Ok);
		return;
	}

	char *command = reinterpret_cast<char *>(input + 3);
	if (input[1] != 1 || strlen(command) != length) {
		message(Error, "INVALID COMMAND");
		return;
	}
	if (strcmp(command, "JHOST0") == 0 || strcmp(command, "JHOST 0") == 0) {
		message(Ok);
		binary = false;
		return;
	}
	const char *arg = command + 1;
	while (*arg == ' ') ++arg;

	switch (command[0]) {
	case 'G':
		if (!*arg || strcmp(arg, "0") == 0 || strcmp(arg, "1") == 0) {
			queryPoll(*arg, now);
			return;
		}
		break;
	case 'L':
		if (!*arg) {
			queryStatus();
			return;
		}
		break;
	case 'I': {
		if (!*arg) {
			char call[12];
			formatAddress(call, sizeof(call), link.localAddress());
			message(Text, call);
		} else {
			ax25_address address{};
			if (!parse_ax25_address(arg, arg + strlen(arg), address) || !setAddress(address)) {
				message(Error, "CANNOT SET CALLSIGN");
			} else {
				message(Ok);
			}
		}
		return;
	}
	case 'C': {
		if (!*arg) {
			char peer[12];
			formatAddress(peer, sizeof(peer), link.peerAddress());
			message(Text, channel == LinkChannel && link.state() == State::Up ? peer : "CHANNEL NOT CONNECTED");
		} else {
			ax25_address peer{};
			if (channel == LinkChannel && parse_ax25_address(arg, arg + strlen(arg), peer) && link.connect(peer)) {
				message(Ok);
			} else {
				message(Error, "CANNOT CONNECT");
			}
		}
		return;
	}
	case 'D':
		if (!*arg && channel == LinkChannel) {
			if (link.state() == State::Down || link.disconnect()) message(Ok);
			else message(Error, "CANNOT DISCONNECT");
			return;
		}
		break;
	case '@':
		if (strcmp(arg, "B") == 0) {
			message(Text, link.state() == State::Up && !link.canSendData() ? "0" : "255");
			return;
		}
		break;
	case 'V':
		if (!*arg) {
			message(Text, "ZInkPacket WA8DED");
			return;
		}
		break;
	case 'Y':
		if (!*arg) message(Text, "1");
		else if (strcmp(arg, "1") == 0) message(Ok);
		else message(Error, "INVALID PARAMETER");
		return;
	case 'M':
		if (!*arg) message(Text, "N");
		else if (strcmp(arg, "N") == 0) message(Ok);
		else break;
		return;
	case 'K':
		// XPacket sets monitor timestamps during startup.
		if (*arg) {
			message(Ok);
			return;
		}
		break;
	}
	message(Error, "INVALID COMMAND");
}
