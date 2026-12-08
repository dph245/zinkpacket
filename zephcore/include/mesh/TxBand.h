/* SPDX-License-Identifier: MIT */
#pragma once

#include <stdint.h>
#include <string.h>

namespace mesh {

struct TxBand {
	uint32_t low_hz;
	uint32_t high_hz;
	uint16_t duty_permille;

	bool enabled() const { return low_hz || high_hz || duty_permille; }
	bool valid() const { return low_hz && low_hz < high_hz && duty_permille && duty_permille <= 1000; }

	bool contains(uint32_t center, uint32_t bandwidth) const
	{
		const uint32_t half = bandwidth / 2 + bandwidth % 2;
		return valid() && bandwidth && center >= low_hz && center <= high_hz &&
			center - low_hz >= half && high_hz - center >= half;
	}
};

inline bool parseTxBand(const char *arg, TxBand &band)
{
	if (strcmp(arg, "off") == 0) {
		band = {};
		return true;
	}
	uint32_t values[3];
	for (auto &value : values) {
		while (*arg == ' ') ++arg;
		if (*arg < '0' || *arg > '9') return false;
		value = 0;
		do {
			const auto digit = static_cast<uint32_t>(*arg++ - '0');
			if (value > (UINT32_MAX - digit) / 10) return false;
			value = value * 10 + digit;
		} while (*arg >= '0' && *arg <= '9');
		if (*arg && *arg != ' ') return false;
	}
	while (*arg == ' ') ++arg;
	if (*arg || values[2] > 1000) return false;
	const TxBand candidate{values[0], values[1], static_cast<uint16_t>(values[2])};
	if (!candidate.valid()) return false;
	band = candidate;
	return true;
}

} // namespace mesh
