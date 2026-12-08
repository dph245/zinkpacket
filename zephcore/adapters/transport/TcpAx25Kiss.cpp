/* SPDX-License-Identifier: MIT */
#include "TcpAx25Kiss.h"

#include <errno.h>
#include <zephyr/logging/log.h>
#include <zephyr/net/socket.h>
#include <zephyr/zvfs/eventfd.h>

LOG_MODULE_REGISTER(tcp_ax25_kiss, LOG_LEVEL_INF);
static K_KERNEL_STACK_DEFINE(kissStack, 3072);

namespace {
class SessionLock {
public:
	explicit SessionLock(struct k_mutex &mutex) : mutex(mutex) { k_mutex_lock(&mutex, K_FOREVER); }
	~SessionLock() { k_mutex_unlock(&mutex); }
private:
	struct k_mutex &mutex;
};

bool retrySocket()
{
	return errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK;
}
}

bool TcpAx25Kiss::start(uint16_t port, void (*onRx)())
{
	if (listener >= 0) return true;
	struct net_sockaddr_in addr = {};
	addr.sin_family = NET_AF_INET;
	addr.sin_port = net_htons(port);
	int fd = zsock_socket(NET_AF_INET, NET_SOCK_STREAM, NET_IPPROTO_TCP);
	if (fd < 0) return false;
	int reuse = 1;
	(void)zsock_setsockopt(fd, ZSOCK_SOL_SOCKET, ZSOCK_SO_REUSEADDR, &reuse, sizeof(reuse));
	if (zsock_bind(fd, reinterpret_cast<struct net_sockaddr *>(&addr), sizeof(addr)) < 0 ||
	    zsock_listen(fd, 1) < 0) {
		zsock_close(fd);
		return false;
	}
	wakeFd = zvfs_eventfd(0, ZVFS_EFD_NONBLOCK);
	if (wakeFd < 0) {
		zsock_close(fd);
		return false;
	}
	k_mutex_init(&lock);
	ring_buf_init(&rx, sizeof(rxStorage), rxStorage);
	ring_buf_init(&tx, sizeof(txStorage), txStorage);
	notifyRx = onRx;
	listener = fd;
	k_thread_create(&thread, kissStack, K_KERNEL_STACK_SIZEOF(kissStack), entry,
			this, nullptr, nullptr, K_PRIO_PREEMPT(8), 0, K_NO_WAIT);
	k_thread_name_set(&thread, "ax25_kiss_tcp");
	return true;
}

void TcpAx25Kiss::entry(void *self, void *, void *)
{
	static_cast<TcpAx25Kiss *>(self)->listen();
}

void TcpAx25Kiss::listen()
{
	for (;;) {
		const int client = zsock_accept(listener, nullptr, nullptr);
		if (client < 0) {
			// A temporary shortage of socket resources must not spin.
			k_sleep(K_MSEC(100));
			continue;
		}
		{
			SessionLock guard(lock);
			connected = true;
			resetDecoder = true;
		}
		serve(client);
		{
			SessionLock guard(lock);
			connected = false;
			ring_buf_reset(&rx);
			ring_buf_reset(&tx);
		}
		zsock_close(client);
	}
}

void TcpAx25Kiss::serve(int client)
{
	for (;;) {
		short events = 0;
		{
			SessionLock guard(lock);
			if (ring_buf_space_get(&rx)) events |= ZSOCK_POLLIN;
			if (!ring_buf_is_empty(&tx)) events |= ZSOCK_POLLOUT;
		}
		struct zsock_pollfd fds[] = {{client, events, 0}, {wakeFd, ZSOCK_POLLIN, 0}};
		if (zsock_poll(fds, ARRAY_SIZE(fds), -1) < 0) {
			if (errno == EINTR) continue;
			return;
		}
		if (fds[1].revents & ZSOCK_POLLIN) {
			zvfs_eventfd_t count;
			(void)zvfs_eventfd_read(wakeFd, &count);
		}
		if (fds[0].revents & (ZSOCK_POLLERR | ZSOCK_POLLHUP | ZSOCK_POLLNVAL)) return;
		if ((fds[0].revents & ZSOCK_POLLIN) && !receive(client)) return;
		if ((fds[0].revents & ZSOCK_POLLOUT) && !transmit(client)) return;
	}
}

bool TcpAx25Kiss::receive(int client)
{
	uint8_t data[256];
	size_t room;
	{
		SessionLock guard(lock);
		room = MIN(sizeof(data), ring_buf_space_get(&rx));
	}
	if (!room) return true;
	const ssize_t count = zsock_recv(client, data, room, ZSOCK_MSG_DONTWAIT);
	if (count <= 0) return count < 0 && retrySocket();
	{
		SessionLock guard(lock);
		ring_buf_put(&rx, data, count);
	}
	notifyRx();
	return true;
}

bool TcpAx25Kiss::transmit(int client)
{
	uint8_t *data;
	size_t length;
	{
		SessionLock guard(lock);
		length = ring_buf_get_ptr(&tx, &data, 0);
	}
	if (!length) return true;
	// The mesh thread only appends. This unread span remains valid until
	// the socket worker consumes the bytes that send() accepted.
	const ssize_t count = zsock_send(client, data, MIN(length, 256U), ZSOCK_MSG_DONTWAIT);
	if (count <= 0) return count < 0 && retrySocket();
	SessionLock guard(lock);
	ring_buf_consume(&tx, count);
	return true;
}

void TcpAx25Kiss::wakeWorker()
{
	(void)zvfs_eventfd_write(wakeFd, 1);
}

void TcpAx25Kiss::poll()
{
	if (listener < 0) return;
	SessionLock guard(lock);
	if (!connected || ring_buf_is_empty(&rx)) return;
	if (resetDecoder) {
		kiss.resetInput();
		resetDecoder = false;
	}
	kiss.poll();
	wakeWorker();  // RX space may have been exhausted when the worker called poll().
}

void TcpAx25Kiss::onPacket(const uint8_t *frame, size_t length)
{
	if (listener < 0) return;
	SessionLock guard(lock);
	if (!connected) return;
	kiss.onPacket(frame, length);
	wakeWorker();
}

int TcpAx25Kiss::available()
{
	return ring_buf_size_get(&rx);
}

int TcpAx25Kiss::read()
{
	uint8_t byte;
	return ring_buf_get(&rx, &byte, 1) ? byte : -1;
}

int TcpAx25Kiss::peek()
{
	uint8_t byte;
	return ring_buf_peek(&rx, &byte, 1) ? byte : -1;
}

int TcpAx25Kiss::availableForWrite()
{
	return ring_buf_space_get(&tx);
}

size_t TcpAx25Kiss::write(const uint8_t *data, size_t length)
{
	return ring_buf_put(&tx, data, length);
}
