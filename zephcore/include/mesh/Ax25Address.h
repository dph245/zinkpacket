/* SPDX-License-Identifier: MIT */
#pragma once

#include <zephpacket/ax25.h>

constexpr size_t AX25_ADDRESS_TEXT_SIZE = AX25_CALLSIGN_SIZE + sizeof("-15");

inline bool parse_ax25_address(const char *begin, const char *end, ax25_address &address)
{
	while (begin != end && *begin != '-') {
		if (address.callsign_length == AX25_CALLSIGN_SIZE ||
		    !((*begin >= 'A' && *begin <= 'Z') || (*begin >= '0' && *begin <= '9'))) {
			return false;
		}
		address.callsign[address.callsign_length++] = *begin++;
	}
	if (address.callsign_length == 0) {
		return false;
	}
	if (begin == end) {
		return true;
	}
	++begin;
	if (end - begin < 1 || end - begin > 2) {
		return false;
	}
	while (begin != end) {
		if (*begin < '0' || *begin > '9') {
			return false;
		}
		address.ssid = 10 * address.ssid + (*begin++ - '0');
	}
	return address.ssid <= 15;
}
