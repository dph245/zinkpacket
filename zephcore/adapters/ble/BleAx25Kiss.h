/* SPDX-License-Identifier: MIT */
#pragma once

#include <app/Ax25Kiss.h>
#include <zephyr/sys/ring_buffer.h>
#include <zephyr/bluetooth/gatt.h>

class BleAx25Kiss : private Stream {
public:
	explicit BleAx25Kiss(mesh::Dispatcher &dispatcher) : kiss(*this, dispatcher) {}
	void start(void (*onRx)());
	void poll();
	void onPacket(const uint8_t *frame, size_t length);
	void formatStats(char *reply, size_t capacity) const { kiss.formatStats(reply, capacity); }

	static void connected(struct bt_conn *conn, uint8_t err);
	static void disconnected(struct bt_conn *conn, uint8_t reason);
	static void cccChanged(const struct bt_gatt_attr *attr, uint16_t value);
	static ssize_t receive(struct bt_conn *conn, const struct bt_gatt_attr *attr,
			       const void *buf, uint16_t len, uint16_t offset, uint8_t flags);
	static void drain(struct k_work *work);

private:
	// Ax25Kiss calls these on the mesh thread while it holds the session lock.
	int available() override;
	int read() override;
	int peek() override;
	int availableForWrite() override;
	size_t write(uint8_t byte) override { return write(&byte, 1); }
	size_t write(const uint8_t *data, size_t length) override;

	Ax25Kiss kiss;
	struct ring_buf rx;
	uint8_t rxStorage[512];
	// One complete, maximally escaped KISS frame, including FENDs and type.
	uint8_t tx[512];
	size_t txLength = 0, txOffset = 0;
	unsigned txGeneration = 0;
	struct bt_conn *connection = nullptr;
	void (*notifyRx)() = nullptr;
	bool resetDecoder = false;
};
