/* SPDX-License-Identifier: MIT */
#pragma once

#include <app/Ax25Kiss.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/ring_buffer.h>

class TcpAx25Kiss : private Stream {
public:
	explicit TcpAx25Kiss(mesh::Dispatcher &dispatcher) : kiss(*this, dispatcher) {}

	bool start(uint16_t port, void (*onRx)());
	void poll();
	void onPacket(const uint8_t *frame, size_t length);
	void formatStats(char *reply, size_t capacity) const { kiss.formatStats(reply, capacity); }

private:
	// Ax25Kiss calls these with the session lock held on the mesh thread.
	int available() override;
	int read() override;
	int peek() override;
	int availableForWrite() override;
	size_t write(uint8_t byte) override { return write(&byte, 1); }
	size_t write(const uint8_t *data, size_t length) override;

	static void entry(void *self, void *, void *);
	void listen();
	void serve(int client);
	bool receive(int client);
	bool transmit(int client);
	void wakeWorker();

	Ax25Kiss kiss;
	struct k_mutex lock;
	struct k_thread thread;
	struct ring_buf rx, tx;
	uint8_t rxStorage[512], txStorage[1024];
	int listener = -1, wakeFd = -1;
	void (*notifyRx)() = nullptr;
	bool connected = false, resetDecoder = false;
};
