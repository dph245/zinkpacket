/* SPDX-License-Identifier: MIT */
#include "Wa8dedHost.h"

#include <mesh/Ax25Address.h>
#include <mesh/MeshCore.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {
constexpr uint8_t Ok = 0, Text = 1, Error = 2, LinkStatus = 3;
constexpr uint8_t MonitorHeader = 4, MonitorHeaderWithInfo = 5, MonitorData = 6, ConnectedData = 7;
constexpr char MonitorFlags[] = "IUSC";
constexpr uint8_t MonitorI = 1, MonitorUI = 2, MonitorControl = 4, MonitorConnected = 8;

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

bool supervisory(ax25_frame_type type)
{
	return type == AX25_RR || type == AX25_RNR || type == AX25_REJ || type == AX25_SREJ;
}

void formatMonitor(char (&text)[144], const ax25_frame &frame, bool transmitted)
{
	constexpr const char *types[] = {
		"I", "RR", "RNR", "REJ", "UI", "SABM", "DISC", "DM", "UA", "TEST", "SREJ", "SABME", "FRMR", "XID",
	};
	char source[12], destination[12], hop[12];
	formatAddress(source, sizeof(source), frame.addresses[1]);
	formatAddress(destination, sizeof(destination), frame.addresses[0]);
	size_t used = snprintf(text, sizeof(text), "fm %s to %s", source, destination);
	unsigned lastRepeated = 0;
	for (unsigned i = 2; i < frame.address_count; ++i) {
		if (frame.addresses[i].address_flag) lastRepeated = i;
	}
	for (unsigned i = 2; i < frame.address_count; ++i) {
		formatAddress(hop, sizeof(hop), frame.addresses[i]);
		used += snprintf(text + used, sizeof(text) - used, "%s%s%s", i == 2 ? " via " : " ",
				 hop, i == lastRepeated ? "*" : "");
	}
	const auto &control = frame.control;
	used += snprintf(text + used, sizeof(text) - used, " ctl %s", types[control.type]);
	if (control.type == AX25_I) {
		const char *format = control.send_sequence > 7 || control.receive_sequence > 7 ? "%u/%u" : "%u%u";
		used += snprintf(text + used, sizeof(text) - used, format,
				 unsigned(control.send_sequence), unsigned(control.receive_sequence));
	} else if (supervisory(control.type)) {
		used += snprintf(text + used, sizeof(text) - used, "%u", unsigned(control.receive_sequence));
	}
	if (control.poll_final) {
		const bool to = frame.addresses[0].address_flag, from = frame.addresses[1].address_flag;
		used += snprintf(text + used, sizeof(text) - used, "%s", to == from ? " P/F" : to ? " P" : " F");
	}
	if (frame.pid_length) {
		used += snprintf(text + used, sizeof(text) - used, " pid %02X", unsigned(frame.pid[0]));
		if (frame.pid_length == 2) used += snprintf(text + used, sizeof(text) - used, "%02X", unsigned(frame.pid[1]));
	}
	snprintf(text + used, sizeof(text) - used, "%s", transmitted ? " tx" : " rx");
}
}

void Wa8dedHost::reset()
{
	used = 0;
	for (unsigned slot = 0; slot < AX25_LINK_CONTEXTS; ++slot) {
		status[slot].oldest = status[slot].count = 0;
		status[slot].lastState = links[slot].state();
		status[slot].newIncoming = false;
	}
	binary = terminalOverflow = false;
	monitorMask = monitorOldest = monitorCount = 0;
	monitorInfoPending = false;
	connectTextMode = 0;
	connectText[0] = 0;
}

void Wa8dedHost::observeFrame(const ax25_frame &frame, bool transmitted)
{
	if (!monitorEnabled() || monitorCount == MonitorDepth) return;
	const auto type = frame.control.type;
	const uint8_t category = type == AX25_I ? MonitorI : type == AX25_UI ? MonitorUI : MonitorControl;
	if (!(monitorMask & category)) return;
	if (!(monitorMask & MonitorConnected)) {
		for (unsigned slot = 0; slot < AX25_LINK_CONTEXTS; ++slot) {
			if (links[slot].state() == Ax25Link::State::Up) return;
		}
	}
	auto &entry = monitor[(monitorOldest + monitorCount++) % MonitorDepth];
	entry.frame = frame;
	entry.transmitted = transmitted;
	if (frame.information_length) memcpy(entry.info, frame.information, frame.information_length);
	entry.frame.information = entry.info;
}

void Wa8dedHost::observeLinks()
{
	for (unsigned slot = 0; slot < AX25_LINK_CONTEXTS; ++slot) observeLink(slot);
}

void Wa8dedHost::observeLink(unsigned slot)
{
	auto &events = status[slot];
	auto &link = links[slot];
	using State = Ax25Link::State;
	using Result = Ax25Link::Result;
	const auto state = link.state();
	if (state == events.lastState) return;
	if (state == State::Accepting) events.newIncoming = events.lastState == State::Down;
	else if (state != State::Up) events.newIncoming = false;
	events.lastState = state;
	const char *text = nullptr;
	if (state == State::Up) text = "CONNECTED to";
	if (state == State::Down) {
		switch (link.result()) {
		case Result::Refused: text = "BUSY fm"; break;
		case Result::TxFailed:
		case Result::Reset:
		case Result::Timeout: text = "LINK FAILURE with"; break;
		default: text = "DISCONNECTED fm"; break;
		}
	}
	if (!text) return;
	// Keep the newest transitions if the host stops polling.
	if (events.count == Depth) {
		events.oldest = (events.oldest + 1) % Depth;
		--events.count;
	}
	events.events[(events.oldest + events.count++) % Depth] = {text, link.peerAddress()};
}

void Wa8dedHost::sendConnectTexts()
{
	for (unsigned slot = 0; slot < AX25_LINK_CONTEXTS; ++slot) {
		auto &events = status[slot];
		auto &link = links[slot];
		if (!events.newIncoming || link.state() != Ax25Link::State::Up) continue;
		events.newIncoming = false;
		if (connectTextMode && connectText[0]) {
			link.sendData(reinterpret_cast<const uint8_t *>(connectText), strlen(connectText));
		}
	}
}

void Wa8dedHost::poll(uint32_t now)
{
	observeLinks();
	int budget = stream.available();
	// There is one UART writer. Reserve room for a complete response before
	// consuming its request. The ISR can only make additional room.
	while (budget-- > 0 && stream.availableForWrite() >= int(MaxMonitorInfo + 3)) {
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
	if (input[0] == 0) {
		if (selector != '1' && monitorCount) pollMonitor();
		else message(Ok);
		return;
	}
	auto &link = links[input[0] - 1];
	auto &events = status[input[0] - 1];
	if (selector != '0' && events.count) {
		const auto &event = events.events[events.oldest];
		char peer[12], text[48];
		formatAddress(peer, sizeof(peer), event.peer);
		snprintf(text, sizeof(text), "(%u) %s %s", unsigned(input[0]), event.message, peer);
		message(LinkStatus, text);
		events.oldest = (events.oldest + 1) % Depth;
		--events.count;
		return;
	}
	if (selector != '1' && link.hasRxData()) {
		uint8_t data[Ax25Link::MaxInfo];
		size_t length;
		bool more;
		if (link.readData(data, sizeof(data), length, more, now) && length) {
			const uint8_t header[] = {input[0], ConnectedData, uint8_t(length - 1)};
			stream.write(header, sizeof(header));
			stream.write(data, length);
			return;
		}
	}
	message(Ok);
}

void Wa8dedHost::pollMonitor()
{
	const auto &entry = monitor[monitorOldest];
	const size_t length = entry.frame.information_length;
	if (monitorInfoPending) {
		const uint8_t header[] = {0, MonitorData, uint8_t(length - 1)};
		stream.write(header, sizeof(header));
		stream.write(entry.info, length);
		monitorInfoPending = false;
	} else {
		// Two calls, six VIA entries and control/PID fields fit with room for NUL.
		char text[144];
		formatMonitor(text, entry.frame, entry.transmitted);
		message(length ? MonitorHeaderWithInfo : MonitorHeader, text);
		if (length) {
			monitorInfoPending = true;
			return;
		}
	}
	monitorOldest = (monitorOldest + 1) % MonitorDepth;
	--monitorCount;
}

void Wa8dedHost::monitorCommand(const char *arg)
{
	if (!*arg) {
		char flags[sizeof(MonitorFlags)]{};
		unsigned length = 0;
		for (unsigned i = 0; MonitorFlags[i]; ++i) {
			if (monitorMask & (1u << i)) flags[length++] = MonitorFlags[i];
		}
		message(Text, length ? flags : "N");
		return;
	}
	uint8_t mask = 0;
	if (strcmp(arg, "N") != 0) {
		for (; *arg; ++arg) {
			const char *flag = strchr(MonitorFlags, *arg);
			if (!flag) {
				message(Error, "INVALID PARAMETER");
				return;
			}
			mask |= 1u << (flag - MonitorFlags);
		}
	}
	if (mask != monitorMask) monitorCount = monitorInfoPending;
	monitorMask = mask;
	message(Ok);
}

void Wa8dedHost::queryStatus()
{
	if (input[0] == 0) {
		char text[8];
		snprintf(text, sizeof(text), "0 %u", unsigned(monitorCount));
		message(Text, text);
		return;
	}
	const auto &link = links[input[0] - 1];
	using State = Ax25Link::State;
	const unsigned sent = link.txOutstanding();
	const unsigned queued = link.txBuffered() - sent;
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
		 (unsigned)status[input[0] - 1].count, (unsigned)link.hasRxData(), (unsigned)queued, (unsigned)sent,
		 link.state() == State::Up ? link.dataRetries() : link.attempts(), state);
	message(Text, text);
}

void Wa8dedHost::pollPendingChannels()
{
	char channels[AX25_LINK_CONTEXTS + 2];
	size_t count = 0;
	if (monitorCount) channels[count++] = 1;
	for (unsigned slot = 0; slot < AX25_LINK_CONTEXTS; ++slot) {
		if (status[slot].count || links[slot].hasRxData()) channels[count++] = char(slot + 2);
	}
	channels[count] = 0;
	if (count) message(Text, channels);
	else message(Ok);
}

void Wa8dedHost::connectTextCommand(const char *arg)
{
	if (!*arg) {
		message(Text, connectText);
		return;
	}
	const char mode = *arg++;
	if (mode < '0' || mode > '2' || (*arg && *arg != ' ')) {
		message(Error, "INVALID PARAMETER");
		return;
	}
	while (*arg == ' ') ++arg;
	const size_t length = strlen(arg);
	if ((mode == '0' && length) || length > MaxConnectText) {
		message(Error, "INVALID PARAMETER");
		return;
	}
	if (length) memcpy(connectText, arg, length + 1);
	connectTextMode = mode - '0';
	message(Ok);
}

void Wa8dedHost::handlePacket(uint32_t now)
{
	const uint8_t channel = input[0];
	if (channel == 255 && input[1] == 1 && input[2] == 0 && input[3] == 'G') {
		pollPendingChannels();
		return;
	}
	if (channel > AX25_LINK_CONTEXTS) {
		message(Error, "INVALID CHANNEL");
		return;
	}
	auto &link = links[channel ? channel - 1 : 0];
	const size_t length = size_t(input[2]) + 1;
	using State = Ax25Link::State;
	if (input[1] == 0) {
		if (channel == 0 || link.state() != State::Up) message(Error, "LINK NOT CONNECTED");
		else if (length > link.maxTxInfo()) message(Error, "FRAME TOO LONG");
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
		monitorOldest = monitorCount = 0;
		monitorInfoPending = false;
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
	case 'O': {
		if (!*arg) {
			const char value[] = {char('0' + (channel ? link.configuredMaxFrame() : links.defaultMaxFrame())), 0};
			message(Text, value);
		} else if (*arg >= '1' && *arg <= '7' && !arg[1]) {
			if (channel) link.setMaxFrame(*arg - '0', now);
			else links.setDefaultMaxFrame(*arg - '0');
			message(Ok);
		} else message(Error, "INVALID PARAMETER");
		return;
	}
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
			message(Text, channel != 0 && link.state() == State::Up ? peer : "CHANNEL NOT CONNECTED");
		} else {
			if (channel != 0 && links.connect(channel - 1, arg)) {
				message(Ok);
			} else {
				message(Error, "CANNOT CONNECT");
			}
		}
		return;
	}
	case 'D':
		if (!*arg && channel != 0) {
			if (link.state() == State::Down) {
				link.setMaxFrame(0);
				message(Ok);
			} else if (link.disconnectAfterData()) message(Ok);
			else message(Error, "CANNOT DISCONNECT");
			return;
		}
		break;
	case '@':
		if (strcmp(arg, "B") == 0) {
			char text[12];
			snprintf(text, sizeof(text), "%u", freeBufferBlocks());
			message(Text, text);
			return;
		}
		if (strncmp(arg, "T3", 2) == 0 && (!arg[2] || arg[2] == ' ')) {
			arg += 2;
			while (*arg == ' ') ++arg;
			if (!*arg) {
				char text[8];
				snprintf(text, sizeof(text), "%u", unsigned(links.getT3Interval() / 10));
				message(Text, text);
			} else {
				char *end;
				const auto ticks = strtoul(arg, &end, 10);
				if (*arg < '0' || *arg > '9' || *end || ticks > UINT16_MAX) {
					message(Error, "INVALID PARAMETER");
				} else {
					links.setT3Interval(ticks * 10);
					message(Ok);
				}
			}
			return;
		}
		break;
	case 'U':
		connectTextCommand(arg);
		return;
	case 'V':
		if (!*arg) {
			message(Text, "ZInkPacket WA8DED");
			return;
		}
		break;
	case 'Y':
		if (!*arg) {
			char limit[2] = {char('0' + AX25_LINK_CONTEXTS), 0};
			message(Text, limit);
		} else if (*arg >= '1' && *arg <= '0' + AX25_LINK_CONTEXTS && !arg[1]) message(Ok);
		else message(Error, "INVALID PARAMETER");
		return;
	case 'M':
		monitorCommand(arg);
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
