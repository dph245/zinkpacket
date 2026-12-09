/* SPDX-License-Identifier: MIT */
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <string.h>

struct MqttBrokerPrefs {
	char host[128];
	char user[64];
	char password[64];
	char iata[8];
	uint16_t port;
	uint8_t enabled;
	uint8_t tls;
	uint8_t raw;
};

struct HybridMqttPrefs {
	char ssid[33];
	char password[64];
	MqttBrokerPrefs brokers[2];
};

enum class HybridMqttResult { Unknown, Invalid, Changed };

inline bool validMqttIata(const char *value)
{
	if (strlen(value) != 3) return false;
	for (unsigned i = 0; i < 3; ++i) {
		if (value[i] < 'A' || value[i] > 'Z') return false;
	}
	return true;
}

inline int mqttBrokerSlot(const char *key)
{
	if (strncmp(key, "mqtt", 4) != 0 || (key[4] != '1' && key[4] != '2') || key[5] != '.') {
		return -1;
	}
	return key[4] - '1';
}

inline bool describeHybridMqtt(const HybridMqttPrefs &prefs, const char *key, char *reply, size_t capacity)
{
	const int slot = mqttBrokerSlot(key);
	const char *value = nullptr;
	if (strcmp(key, "wifi.ssid") == 0) value = prefs.ssid;
	if (strcmp(key, "wifi.pwd") == 0) value = prefs.password[0] ? "(set)" : "(empty)";
	if (slot >= 0) {
		const auto &cfg = prefs.brokers[slot];
		key += 6;
		if (strcmp(key, "preset") == 0) value = cfg.enabled ? "custom" : "none";
		if (strcmp(key, "server") == 0) value = cfg.host;
		if (strcmp(key, "username") == 0) value = cfg.user;
		if (strcmp(key, "password") == 0) value = cfg.password[0] ? "(set)" : "(empty)";
		if (strcmp(key, "iata") == 0) value = cfg.iata;
		if (strcmp(key, "tls") == 0) value = cfg.tls ? "on" : "off";
		if (strcmp(key, "raw") == 0) value = cfg.raw ? "on" : "off";
		if (strcmp(key, "port") == 0) {
			snprintf(reply, capacity, "> %u", unsigned(cfg.port));
			return true;
		}
	}
	if (!value) return false;
	snprintf(reply, capacity, "> %s", value);
	return true;
}

inline HybridMqttResult setHybridMqtt(HybridMqttPrefs &prefs, const char *key)
{
	using Result = HybridMqttResult;
	const char *space = strchr(key, ' ');
	const size_t length = space ? size_t(space - key) : strlen(key);
	const char *value = space ? space + 1 : "";
	const auto is = [&](const char *name) { return strlen(name) == length && strncmp(key, name, length) == 0; };
	const auto copy = [value](char *dest, size_t size) {
		if (strlen(value) >= size) return Result::Invalid;
		strcpy(dest, value);
		return Result::Changed;
	};
	const int slot = mqttBrokerSlot(key);
	if (is("wifi.ssid")) return copy(prefs.ssid, sizeof(prefs.ssid));
	if (is("wifi.pwd")) return copy(prefs.password, sizeof(prefs.password));
	if (slot < 0) return Result::Unknown;

	auto &cfg = prefs.brokers[slot];
	key += 6;
	// Keep the full key length comparison above for WiFi commands.
	const auto field = [&](const char *name) {
		return strlen(name) == length - 6 && strncmp(key, name, length - 6) == 0;
	};

	if (field("preset")) {
		if (strcmp(value, "none") == 0) cfg.enabled = 0;
		else if (strcmp(value, "custom") == 0) cfg.enabled = 1;
		else return Result::Invalid;
	} else if (field("server")) {
		for (const char *c = value; *c; ++c) {
			if (!((*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z') ||
			      (*c >= '0' && *c <= '9') || *c == '.' || *c == '-')) {
				return Result::Invalid;
			}
		}
		return copy(cfg.host, sizeof(cfg.host));
	} else if (field("username")) {
		return copy(cfg.user, sizeof(cfg.user));
	} else if (field("password")) {
		return copy(cfg.password, sizeof(cfg.password));
	} else if (field("iata")) {
		if (!validMqttIata(value)) return Result::Invalid;
		return copy(cfg.iata, sizeof(cfg.iata));
	} else if (field("tls") || field("raw")) {
		if (strcmp(value, "on") != 0 && strcmp(value, "off") != 0) return Result::Invalid;
		(field("tls") ? cfg.tls : cfg.raw) = strcmp(value, "on") == 0;
	} else if (field("port")) {
		unsigned port = 0;
		for (const char *c = value; *c; ++c) {
			if (*c < '0' || *c > '9') return Result::Invalid;
			port = port * 10U + unsigned(*c - '0');
			if (port > UINT16_MAX) return Result::Invalid;
		}
		if (!port) return Result::Invalid;
		cfg.port = uint16_t(port);
	} else {
		return Result::Unknown;
	}
	return Result::Changed;
}
