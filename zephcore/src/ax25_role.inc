/* SPDX-License-Identifier: MIT */

#if IS_ENABLED(CONFIG_ZEPHCORE_AX25_LINK)
static void ax25_timer_wake(struct k_timer *)
{
	ax25_timer_notify();
}
K_TIMER_DEFINE(ax25_timer, ax25_timer_wake, nullptr);

static void update_ax25_timer();

template<uint8_t Slot>
static void ax25_link_completed(bool sent, uint32_t now);

static Ax25TxPool ax25_tx_pool;
static bool ax25_airtime_held()
{
	return ax25_mesh.txAirtimeHeld();
}

static Ax25Links ax25_links(ax25_tx_pool, [](uint8_t slot, const ax25_frame &frame, bool tracked, uint32_t lifetime) {
	static constexpr void (*callbacks[])(bool, uint32_t) = {
		ax25_link_completed<0>, ax25_link_completed<1>, ax25_link_completed<2>, ax25_link_completed<3>,
#ifndef CONFIG_ZEPHCORE_HYBRID_REPEATER
		ax25_link_completed<4>, ax25_link_completed<5>, ax25_link_completed<6>, ax25_link_completed<7>,
#endif
	};
	uint8_t bytes[MAX_PACKET_PAYLOAD];
	size_t length;
	return ax25_encode(&frame, bytes, sizeof(bytes), &length) == AX25_OK &&
		ax25_mesh.queueAx25Link(bytes, length, tracked ? callbacks[slot] : nullptr, lifetime, slot);
}, [](uint8_t slot, bool queuedOnly) { return ax25_mesh.cancelAx25LinkTx(queuedOnly, slot); }, ax25_airtime_held);

template<uint8_t Segment>
static void ax25_digi_completed(bool sent, uint32_t now);

namespace {
bool ax25_digi_intelligent;
extern Ax25Digis ax25_digi;
Ax25Digis ax25_digi(ax25_tx_pool, [](uint8_t segment, const ax25_frame &frame, bool tracked, uint32_t lifetime) {
	static constexpr void (*callbacks[])(bool, uint32_t) = {
		ax25_digi_completed<0>, ax25_digi_completed<1>, ax25_digi_completed<2>, ax25_digi_completed<3>,
		ax25_digi_completed<4>, ax25_digi_completed<5>, ax25_digi_completed<6>, ax25_digi_completed<7>,
#ifndef CONFIG_ZEPHCORE_HYBRID_REPEATER
		ax25_digi_completed<8>, ax25_digi_completed<9>, ax25_digi_completed<10>, ax25_digi_completed<11>,
		ax25_digi_completed<12>, ax25_digi_completed<13>, ax25_digi_completed<14>, ax25_digi_completed<15>,
#endif
	};
	auto routed = frame;
	uint8_t slot = AX25_DIGI_REFUSAL_SLOT;
	void (*done)(bool, uint32_t) = +[](bool, uint32_t) {};
	if (segment < AX25_DIGI_SEGMENTS) {
		ax25_digi[segment / 2].addPath(segment % 2, routed);
		if (tracked) {
			slot = AX25_LINK_CONTEXTS + segment;
			done = callbacks[segment];
		} else {
			slot = AX25_DIGI_REPLY_BASE + segment;
		}
	}
	uint8_t bytes[MAX_PACKET_PAYLOAD];
	size_t length;
	return ax25_encode(&routed, bytes, sizeof(bytes), &length) == AX25_OK &&
		ax25_mesh.queueAx25Link(bytes, length, done, lifetime, slot);
}, [](uint8_t segment, bool queuedOnly) {
	return ax25_mesh.cancelAx25LinkTx(queuedOnly, AX25_LINK_CONTEXTS + segment);
}, [](uint8_t firstSegment) {
	ax25_mesh.cancelAx25LinkTx(false, AX25_DIGI_REPLY_BASE + firstSegment);
	ax25_mesh.cancelAx25LinkTx(false, AX25_DIGI_REPLY_BASE + firstSegment + 1);
}, ax25_airtime_held);
} // namespace

template<uint8_t Segment>
static void ax25_digi_completed(bool sent, uint32_t now)
{
	ax25_digi.txComplete(Segment, sent, now);
	update_ax25_timer();
}

static bool receive_ax25_digi(const ax25_frame &frame, bool extended)
{
	const char *call = ax25_prefs.ax25_digi_call;
	ax25_address address{};
	parse_ax25_address(call, call + strlen(call), address);
	const bool owned = ax25_digi.receive(frame, address, extended, k_uptime_get_32());
	if (owned) update_ax25_timer();
	return owned;
}

static bool configure_ax25_link(const ax25_address &address);
#if IS_ENABLED(CONFIG_ZEPHCORE_WA8DED)
static bool ax25_uart_wa8ded;
static Wa8dedHost wa8ded(kiss_uart, ax25_links, configure_ax25_link, []() {
	// TheFirmware reports free storage in legacy 32-byte blocks.
	return unsigned(ax25_packets.getFreeCount() * sizeof(mesh::Packet) / 32);
});

static void process_wa8ded_connect_text()
{
	if (ax25_uart_wa8ded) wa8ded.sendConnectTexts();
}
#endif

static void update_ax25_timer()
{
#if IS_ENABLED(CONFIG_ZEPHCORE_WA8DED)
	if (ax25_uart_wa8ded) wa8ded.observeLinks();
#endif
	const auto now = k_uptime_get_32();
	const auto delay = MIN(ax25_links.nextWake(now), ax25_digi.nextWake(now));
	if (delay != Ax25Link::NoWake) {
		k_timer_start(&ax25_timer, K_MSEC(MAX(delay, 1U)), K_NO_WAIT);
	} else {
		k_timer_stop(&ax25_timer);
	}
}

static bool ax25_link_idle()
{
	return ax25_links.idle() && ax25_mesh.ax25TxIdle();
}

static bool configure_ax25_link(const ax25_address &address)
{
	if (!ax25_link_idle()) {
		const auto &local = ax25_links.localAddress();
		return address.callsign_length && address.callsign_length == local.callsign_length &&
			address.ssid == local.ssid && !memcmp(address.callsign, local.callsign, local.callsign_length);
	}
	if (!ax25_links.configure(address)) return false;
	bool ownsAx25 = ax25_links.enabled();
#if IS_ENABLED(CONFIG_ZEPHCORE_WA8DED)
	ownsAx25 |= ax25_uart_wa8ded;
#endif
	ax25_mesh.setAx25LinkRx(ownsAx25 ? +[](const ax25_frame &frame) {
		ax25_links.receive(frame, k_uptime_get_32());
		update_ax25_timer();
	} : nullptr);
	return true;
}

#if IS_ENABLED(CONFIG_ZEPHCORE_WA8DED)
static bool process_wa8ded()
{
	if (!ax25_uart_wa8ded) return false;
	wa8ded.poll(k_uptime_get_32());
	ax25_mesh.setAx25Monitor(wa8ded.monitorEnabled() ? +[](const ax25_frame &frame, bool transmitted) {
		wa8ded.observeFrame(frame, transmitted);
	} : nullptr);
	update_ax25_timer();
	return true;
}

static bool ax25_uart_cli(const char *line, char *reply)
{
	if (strcmp(line, "get ax25.uart") == 0) {
		strcpy(reply, ax25_uart_wa8ded ? "wa8ded" : "kiss");
		return true;
	}
	constexpr char setUart[] = "set ax25.uart ";
	if (strncmp(line, setUart, sizeof(setUart) - 1) != 0) return false;
	const char *arg = line + sizeof(setUart) - 1;
	const bool wa8dedRequested = strcmp(arg, "wa8ded") == 0;
	if (!wa8dedRequested && strcmp(arg, "kiss") != 0) {
		strcpy(reply, "Usage: set ax25.uart kiss|wa8ded");
		return true;
	}
	if (wa8dedRequested != ax25_uart_wa8ded) {
		if (!ax25_uart_can_switch() || !ax25_link_idle()) {
			strcpy(reply, "Error: AX25 UART, link or transmit is busy");
			return true;
		}
		for (int pending = kiss_uart.available(); pending > 0; --pending) kiss_uart.read();
		ax25_kiss.resetInput();
		wa8ded.reset();
		ax25_mesh.setAx25Monitor(nullptr);
		ax25_uart_wa8ded = wa8dedRequested;
		configure_ax25_link({});
	}
	strcpy(reply, wa8dedRequested ? "OK - AX25 UART WA8DED" : "OK - AX25 UART KISS");
	return true;
}
#endif

template<uint8_t Slot>
static void ax25_link_completed(bool sent, uint32_t now)
{
	ax25_links[Slot].txComplete(sent, now);
	update_ax25_timer();
}

static void process_ax25_timer()
{
	const auto now = k_uptime_get_32();
	ax25_links.expire(now);
	ax25_digi.expire(now);
	update_ax25_timer();
}

static int ax25_hex_digit(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

static bool ax25_link_cli(const char *line, char *reply)
{
#if IS_ENABLED(CONFIG_ZEPHCORE_WA8DED)
	if (ax25_uart_cli(line, reply)) return true;
#endif
	using Adaptation = Ax25Link::Adaptation;
	static constexpr const char *modes[] = {"off", "t1", "maxframe", "both"};
	static constexpr bool banks[] = {false, true};
	for (const bool digi : banks) {
		const char *get = digi ? "get ax25.digi.adaptive" : "get ax25.adaptive";
		const char *set = digi ? "set ax25.digi.adaptive " : "set ax25.adaptive ";
		if (!strcmp(line, get)) {
			snprintf(reply, CLI_REPLY_SIZE, "> %s", modes[unsigned(digi ? ax25_digi.adaptation() : ax25_links.adaptation())]);
			return true;
		}
		const auto length = strlen(set);
		if (strncmp(line, set, length)) continue;
		for (unsigned i = 0; i < sizeof(modes) / sizeof(*modes); ++i) {
			if (strcmp(line + length, modes[i])) continue;
			if (digi ? ax25_digi.active() != 0 : !ax25_links.idle()) {
				strcpy(reply, "Error: AX25 links are active");
			} else {
				if (digi) ax25_digi.setAdaptation(Adaptation(i));
				else ax25_links.setAdaptation(Adaptation(i));
				strcpy(reply, "OK");
			}
			return true;
		}
		snprintf(reply, CLI_REPLY_SIZE, "Usage: %soff|t1|maxframe|both", set);
		return true;
	}
	if (strcmp(line, "get ax25.txpool") == 0) {
		snprintf(reply, CLI_REPLY_SIZE, "used=%u capacity=%u shared=%u shared_capacity=%u",
			 ax25_tx_pool.used(), Ax25TxPool::Capacity, ax25_tx_pool.sharedUsed(), Ax25TxPool::SharedCapacity);
		return true;
	}
	if (strcmp(line, "get ax25.digi.mode") == 0) {
		strcpy(reply, ax25_digi_intelligent ? "> intelligent" : "> transparent");
		return true;
	}
	if (strcmp(line, "get ax25.digi.idle") == 0) {
		const auto seconds = ax25_digi.getT3Interval() / 1000;
		if (seconds) snprintf(reply, CLI_REPLY_SIZE, "> %u", (unsigned)seconds);
		else strcpy(reply, "> off");
		return true;
	}
	if (strcmp(line, "get ax25.digi.maxframe") == 0) {
		snprintf(reply, CLI_REPLY_SIZE, "> %u", unsigned(ax25_digi.maxFrame()));
		return true;
	}
	constexpr char setDigiMaxFrame[] = "set ax25.digi.maxframe ";
	if (strncmp(line, setDigiMaxFrame, sizeof(setDigiMaxFrame) - 1) == 0) {
		const char *arg = line + sizeof(setDigiMaxFrame) - 1;
		if (*arg < '1' || *arg > '7' || arg[1]) {
			strcpy(reply, "Usage: set ax25.digi.maxframe 1-7");
		} else if (ax25_digi.active()) {
			strcpy(reply, "Error: AX25 relay links are active");
		} else {
			ax25_digi.setMaxFrame(*arg - '0');
			strcpy(reply, "OK");
		}
		return true;
	}
	constexpr char setDigiIdle[] = "set ax25.digi.idle ";
	if (strncmp(line, setDigiIdle, sizeof(setDigiIdle) - 1) == 0) {
		const char *arg = line + sizeof(setDigiIdle) - 1;
		char *end;
		const auto seconds = strtoul(arg, &end, 10);
		const bool off = strcmp(arg, "off") == 0;
		if (!off && (*arg < '0' || *arg > '9' || *end || !seconds || seconds > INT32_MAX / 1000)) {
			strcpy(reply, "Usage: set ax25.digi.idle SECONDS | off");
		} else {
			ax25_digi.setT3Interval(off ? 0 : seconds * 1000);
			update_ax25_timer();
			strcpy(reply, "OK");
		}
		return true;
	}
	if (strcmp(line, "get ax25.digi.links") == 0) {
		snprintf(reply, CLI_REPLY_SIZE, "active=%u capacity=%u buffers=%u",
			 ax25_digi.active(), (unsigned)AX25_DIGI_CONTEXTS, ax25_digi.buffered());
		return true;
	}
	constexpr char getDigiStats[] = "get ax25.digi.stats";
	const bool digiStats = strncmp(line, getDigiStats, sizeof(getDigiStats) - 1) == 0;
	const char *getDigi = digiStats ? getDigiStats : "get ax25.digi.link";
	const auto digiVerbLength = strlen(getDigi);
	if (strncmp(line, getDigi, digiVerbLength) == 0 && (!line[digiVerbLength] || line[digiVerbLength] == ' ')) {
		unsigned slot = 0;
		const char *arg = line + digiVerbLength;
		if (*arg) {
			++arg;
			if (*arg < '1' || *arg > '0' + AX25_DIGI_CONTEXTS || arg[1]) {
				snprintf(reply, CLI_REPLY_SIZE, "Usage: %s [1-%u]", getDigi, unsigned(AX25_DIGI_CONTEXTS));
				return true;
			}
			slot = *arg - '1';
		}
		static const char *const states[] = {"down", "connecting", "up", "disconnecting", "accepting", "releasing"};
		const auto &pair = ax25_digi[slot];
		if (digiStats) {
			const auto &up = pair.up();
			const auto &down = pair.down();
			snprintf(reply, CLI_REPLY_SIZE,
				 "up_rtt_ms=%u up_t1_ms=%u up_maxframe=%u up_acked=%u up_repeated=%u "
				 "down_rtt_ms=%u down_t1_ms=%u down_maxframe=%u down_acked=%u down_repeated=%u",
				 unsigned(up.smoothedRttMs()), unsigned(up.dataT1Ms()), unsigned(up.maxFrame()),
				 unsigned(up.dataAcknowledged()), unsigned(up.dataRepeated()),
				 unsigned(down.smoothedRttMs()), unsigned(down.dataT1Ms()), unsigned(down.maxFrame()),
				 unsigned(down.dataAcknowledged()), unsigned(down.dataRepeated()));
			return true;
		}
		const auto &from = pair.down().localAddress();
		const auto &to = pair.up().localAddress();
		snprintf(reply, CLI_REPLY_SIZE, "active=%u up=%s down=%s attempts=%u from=%.*s-%u to=%.*s-%u buffers=%u",
			 (unsigned)pair.active(), states[(unsigned)pair.up().state()],
			 states[(unsigned)pair.down().state()], pair.down().attempts(),
			 (int)from.callsign_length, from.callsign, (unsigned)from.ssid,
			 (int)to.callsign_length, to.callsign, (unsigned)to.ssid, pair.buffered());
		return true;
	}
	constexpr char setDigiMode[] = "set ax25.digi.mode ";
	if (strncmp(line, setDigiMode, sizeof(setDigiMode) - 1) == 0) {
		const char *mode = line + sizeof(setDigiMode) - 1;
		bool intelligent = strcmp(mode, "intelligent") == 0;
		if (!intelligent && strcmp(mode, "transparent") != 0) {
			strcpy(reply, "Usage: set ax25.digi.mode transparent|intelligent");
		} else if (ax25_digi.active() && intelligent != ax25_digi_intelligent) {
			strcpy(reply, "Error: segmented AX25 link active");
		} else {
			ax25_digi_intelligent = intelligent;
			ax25_mesh.setAx25DigiRx(intelligent ? receive_ax25_digi : nullptr);
			strcpy(reply, "OK");
		}
		return true;
	}
	if (ax25_digi.active() && strncmp(line, "set ax25.digi ", 14) == 0) {
		strcpy(reply, "Error: segmented AX25 link active");
		return true;
	}

	// Link-specific CLI verbs accept a slot immediately after the verb.
	unsigned slot = 0;
	const char *arg = nullptr;
	enum class Command { None, Link, Data, Read, Send, Connect, Disconnect };
	Command command = Command::None;
	constexpr struct { const char *verb; Command command; } verbs[] = {
		{"get ax25.link", Command::Link}, {"get ax25.data", Command::Data},
		{"ax25 read", Command::Read}, {"ax25 sendhex", Command::Send},
		{"ax25 connect", Command::Connect}, {"ax25 disconnect", Command::Disconnect},
	};
	for (const auto &verb : verbs) {
		const size_t length = strlen(verb.verb);
		if (strncmp(line, verb.verb, length) != 0 || (line[length] && line[length] != ' ')) continue;
		command = verb.command;
		arg = line + length;
		while (*arg == ' ') ++arg;
		const bool hasPayload = command == Command::Connect || command == Command::Send;
		if (*arg >= '1' && *arg <= '0' + AX25_LINK_CONTEXTS &&
		    (arg[1] == ' ' || (!arg[1] && !hasPayload))) {
			slot = *arg++ - '1';
			while (*arg == ' ') ++arg;
		}
		if ((!hasPayload && *arg) || (hasPayload && !*arg)) {
			strcpy(reply, "Error: invalid AX25 arguments");
			return true;
		}
		break;
	}
	auto &ax25_link = ax25_links[slot];
	constexpr size_t cliDataBytes = 60;
	if (command == Command::Data) {
		snprintf(reply, CLI_REPLY_SIZE,
			 "vs=%u va=%u vr=%u pending=%u busy=%u sent=%u repeated=%u received=%u duplicates=%u "
			 "acked=%u rtt_ms=%u t1_ms=%u maxframe=%u",
			 ax25_link.txSequence(), ax25_link.txAcknowledged(), ax25_link.rxSequence(),
			 (unsigned)ax25_link.dataPending(), (unsigned)ax25_link.peerIsBusy(),
			 (unsigned)ax25_link.dataSent(), (unsigned)ax25_link.dataRepeated(),
			 (unsigned)ax25_link.dataReceived(), unsigned(ax25_link.duplicates()),
			 unsigned(ax25_link.dataAcknowledged()), unsigned(ax25_link.smoothedRttMs()),
			 unsigned(ax25_link.dataT1Ms()), unsigned(ax25_link.maxFrame()));
		return true;
	}
	if (command == Command::Read) {
		uint8_t data[cliDataBytes];
		size_t length;
		bool more;
		if (!ax25_link.readData(data, sizeof(data), length, more, k_uptime_get_32())) {
			strcpy(reply, "empty");
			return true;
		}
		char *hex = reply + sprintf(reply, "more=%u data=", (unsigned)more);
		static constexpr char digits[] = "0123456789abcdef";
		for (size_t i = 0; i < length; ++i) {
			*hex++ = digits[data[i] >> 4];
			*hex++ = digits[data[i] & 15];
		}
		*hex = '\0';
		update_ax25_timer();
		return true;
	}
	if (command == Command::Send) {
		const size_t digits = strlen(arg);
		uint8_t bytes[cliDataBytes];
		strcpy(reply, "Usage: ax25 sendhex HEX (1-60 bytes)");
		if (!digits || digits % 2 || digits > 2 * sizeof(bytes)) return true;
		for (size_t i = 0; i < digits / 2; ++i) {
			const int hi = ax25_hex_digit(arg[2 * i]);
			const int lo = ax25_hex_digit(arg[2 * i + 1]);
			if (hi < 0 || lo < 0) return true;
			bytes[i] = (hi << 4) | lo;
		}
		strcpy(reply, ax25_link.sendData(bytes, digits / 2) ? "OK - AX25 data queued" : "Error: cannot queue AX25 data");
		update_ax25_timer();
		return true;
	}
	if (command == Command::Link) {
		if (!ax25_links.enabled()) {
#if IS_ENABLED(CONFIG_ZEPHCORE_WA8DED)
			strcpy(reply, ax25_uart_wa8ded ? "mode=wa8ded state=down" : "mode=kiss");
#else
			strcpy(reply, "mode=kiss");
#endif
			return true;
		}
		static const char *const states[] = {"down", "connecting", "up", "disconnecting", "accepting", "releasing"};
		static const char *const results[] = {"none", "connected", "released", "refused", "timeout", "tx-failed", "reset"};
		const auto &local = ax25_links.localAddress();
		const auto &peer = ax25_link.peerAddress();
		snprintf(reply, CLI_REPLY_SIZE,
			 "mode=link local=%.*s-%u peer=%.*s-%u state=%s pending=%u attempts=%u t1_ms=%u result=%s",
			 (int)local.callsign_length, local.callsign, (unsigned)local.ssid,
			 (int)peer.callsign_length, peer.callsign, (unsigned)peer.ssid,
			 states[(unsigned)ax25_link.state()], (unsigned)ax25_link.waitingForTx(),
			 ax25_link.attempts(), ax25_link.remaining(k_uptime_get_32()),
			 results[(unsigned)ax25_link.result()]);
		return true;
	}
	constexpr char setLocal[] = "set ax25.local ";
	if (strncmp(line, setLocal, sizeof(setLocal) - 1) == 0) {
		const char *localArg = line + sizeof(setLocal) - 1;
		ax25_address address{};
		if (!ax25_link_idle()) {
			strcpy(reply, "Error: AX25 link or transmit active");
		} else if ((strcmp(localArg, "off") != 0 && !parse_ax25_address(localArg, localArg + strlen(localArg), address)) ||
			   !configure_ax25_link(address)) {
			strcpy(reply, "Usage: set ax25.local CALL[-SSID]|off");
		} else {
			if (ax25_links.enabled()) strcpy(reply, "OK - AX25 link mode");
#if IS_ENABLED(CONFIG_ZEPHCORE_WA8DED)
			else if (ax25_uart_wa8ded) strcpy(reply, "OK - AX25 local address cleared");
#endif
			else strcpy(reply, "OK - AX25 KISS mode");
		}
		return true;
	}
	if (command == Command::Connect) {
		const bool queued = ax25_links.connect(slot, arg);
		strcpy(reply, queued ? "OK - SABM queued" : "Error: cannot queue SABM");
		return true;
	}
	if (command == Command::Disconnect) {
		strcpy(reply, ax25_link.disconnect() ? "OK - DISC queued" : "Error: cannot queue DISC");
		update_ax25_timer();
		return true;
	}
	return false;
}
#endif
