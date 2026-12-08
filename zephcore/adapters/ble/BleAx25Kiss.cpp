/* SPDX-License-Identifier: MIT */
#include "BleAx25Kiss.h"

#include <errno.h>
#include <string.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/kernel.h>

namespace {
BleAx25Kiss *instance;
K_MUTEX_DEFINE(sessionLock);
K_WORK_DELAYABLE_DEFINE(txWork, BleAx25Kiss::drain);

class SessionLock {
public:
	SessionLock() { k_mutex_lock(&sessionLock, K_FOREVER); }
	~SessionLock() { k_mutex_unlock(&sessionLock); }
};

const struct bt_uuid_128 serviceUuid =
	BT_UUID_INIT_128(BT_UUID_128_ENCODE(0x670a10fa, 0xca81, 0x4c7b, 0xaaf3, 0x8e50150fc5a5));
const struct bt_uuid_128 inputUuid =
	BT_UUID_INIT_128(BT_UUID_128_ENCODE(0x475c74dc, 0x210f, 0x4066, 0x8db5, 0x21980342ad3b));
const struct bt_uuid_128 outputUuid =
	BT_UUID_INIT_128(BT_UUID_128_ENCODE(0xa67b7a21, 0x846c, 0x4251, 0x8321, 0xc1d2dcc35ee4));

void notificationSent(struct bt_conn *, void *)
{
	k_work_schedule(&txWork, K_NO_WAIT);
}
}

BT_GATT_SERVICE_DEFINE(ax25_kiss_service,
	BT_GATT_PRIMARY_SERVICE(&serviceUuid.uuid),
	BT_GATT_CHARACTERISTIC(&outputUuid.uuid, BT_GATT_CHRC_NOTIFY,
		BT_GATT_PERM_NONE, nullptr, nullptr, nullptr),
	BT_GATT_CCC(BleAx25Kiss::cccChanged, BT_GATT_PERM_READ_AUTHEN | BT_GATT_PERM_WRITE_AUTHEN),
	BT_GATT_CHARACTERISTIC(&inputUuid.uuid, BT_GATT_CHRC_WRITE,
		BT_GATT_PERM_WRITE_AUTHEN, nullptr, BleAx25Kiss::receive, nullptr),
);

BT_CONN_CB_DEFINE(ax25_kiss_connection) = {
	.connected = BleAx25Kiss::connected,
	.disconnected = BleAx25Kiss::disconnected,
};

namespace {
const struct bt_gatt_attr *const txAttr = &ax25_kiss_service.attrs[2];

bool canNotify(struct bt_conn *conn)
{
	return conn && bt_conn_get_security(conn) >= BT_SECURITY_L3 &&
		bt_gatt_is_subscribed(conn, txAttr, BT_GATT_CCC_NOTIFY);
}
}

void BleAx25Kiss::start(void (*onRx)())
{
	ring_buf_init(&rx, sizeof(rxStorage), rxStorage);
	notifyRx = onRx;
	instance = this;
}

void BleAx25Kiss::connected(struct bt_conn *conn, uint8_t err)
{
	if (err) return;
	SessionLock guard;
	instance->connection = bt_conn_ref(conn);
}

void BleAx25Kiss::disconnected(struct bt_conn *conn, uint8_t)
{
	{
		SessionLock guard;
		if (instance->connection != conn) return;
		instance->connection = nullptr;
		instance->resetDecoder = true;
		ring_buf_reset(&instance->rx);
		instance->txLength = 0;
		++instance->txGeneration;
	}
	bt_conn_unref(conn);
}

void BleAx25Kiss::cccChanged(const struct bt_gatt_attr *, uint16_t value)
{
	if (value != 0) return;
	SessionLock guard;
	instance->txLength = 0;
	++instance->txGeneration;
}

ssize_t BleAx25Kiss::receive(struct bt_conn *conn, const struct bt_gatt_attr *,
			    const void *data, uint16_t len, uint16_t offset, uint8_t)
{
	if (offset) return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
	{
		SessionLock guard;
		if (instance->connection != conn) return BT_GATT_ERR(BT_ATT_ERR_UNLIKELY);
		if (len > ring_buf_space_get(&instance->rx)) {
			return BT_GATT_ERR(BT_ATT_ERR_INSUFFICIENT_RESOURCES);
		}
		ring_buf_put(&instance->rx, static_cast<const uint8_t *>(data), len);
	}
	instance->notifyRx();
	return len;
}

void BleAx25Kiss::poll()
{
	SessionLock guard;
	if (resetDecoder) {
		kiss.resetInput();
		resetDecoder = false;
	}
	kiss.poll();
}

void BleAx25Kiss::onPacket(const uint8_t *frame, size_t length)
{
	SessionLock guard;
	if (canNotify(connection)) kiss.onPacket(frame, length);
}

int BleAx25Kiss::available()
{
	return ring_buf_size_get(&rx);
}

int BleAx25Kiss::read()
{
	uint8_t byte;
	return ring_buf_get(&rx, &byte, 1) == 1 ? byte : -1;
}

int BleAx25Kiss::peek()
{
	uint8_t byte;
	return ring_buf_peek(&rx, &byte, 1) == 1 ? byte : -1;
}

int BleAx25Kiss::availableForWrite()
{
	return txLength == 0 ? sizeof(tx) : 0;
}

size_t BleAx25Kiss::write(const uint8_t *data, size_t length)
{
	if (length > static_cast<size_t>(availableForWrite())) return 0;
	memcpy(tx, data, length);
	txLength = length;
	txOffset = 0;
	k_work_schedule(&txWork, K_NO_WAIT);
	return length;
}

void BleAx25Kiss::drain(struct k_work *)
{
	auto &self = *instance;
	struct bt_conn *conn;
	unsigned generation;
	// Fit every ATT MTU, including the default 23, without MTU negotiation.
	uint8_t fragment[20];
	size_t length;
	{
		SessionLock guard;
		if (self.txLength == 0) return;
		if (!canNotify(self.connection)) {
			self.txLength = 0;
			return;
		}
		conn = bt_conn_ref(self.connection);
		generation = self.txGeneration;
		length = MIN(sizeof(fragment), self.txLength - self.txOffset);
		memcpy(fragment, self.tx + self.txOffset, length);
	}
	struct bt_gatt_notify_params params = {};
	params.attr = txAttr;
	params.data = fragment;
	params.len = length;
	params.func = notificationSent;
	const int err = bt_gatt_notify_cb(conn, &params);
	bt_conn_unref(conn);

	SessionLock guard;
	if (self.txGeneration != generation) return;
	if (err == -ENOMEM || err == -EAGAIN) {
		// The system work queue cannot wait for an ATT buffer shared with NUS.
		k_work_schedule(&txWork, K_MSEC(20));
	} else if (err || (self.txOffset += length) == self.txLength) {
		self.txLength = 0;
	}
}
