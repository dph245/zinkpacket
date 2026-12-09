/*
 * SPDX-License-Identifier: MIT
 * ZephyrMQTTPublisher — MQTT client thread for the Observer role.
 *
 * Thread flow:
 *   1. Wait for WIFI_READY_BIT (WiFi + DHCP + SNTP done)
 *   2. Resolve broker hostname via zsock_getaddrinfo()
 *   3. Connect MQTT (TLS with TLS_PEER_VERIFY_NONE, or plaintext)
 *   4. Publish retained "online" status (LWT handles "offline" on disconnect)
 *   5. Poll loop: drain publish queue + mqtt_input() keepalive
 *   6. On error/disconnect: publish "offline", back off 5s, goto 1
 *
 * The session (CONNACK until the poll loop ends) is reported to the WiFi
 * station, which blocks SoC light sleep outside it.
 */

#include "ZephyrMQTTPublisher.h"
#include "ZephyrWiFiStation.h"   /* g_wifi_events, WIFI_READY_BIT, zc_wifi_station_* */
#include "uplink_creds.h"

#include <zephyr/kernel.h>
#include <zephyr/net/mqtt.h>
#include <zephyr/net/socket.h>
#include <zephyr/net/tls_credentials.h>
#include <zephyr/logging/log.h>

#include <errno.h>
#include <string.h>
#include <stdio.h>

LOG_MODULE_REGISTER(mqtt_pub, CONFIG_LOG_DEFAULT_LEVEL);

/* ========== Publish queue ========== */

/* Pre-serialized message: JSON payload + 1-byte index into the two fixed
 * topic strings registered at start (see enum mqtt_pub_topic). */
#define PUB_PAYLOAD_MAX 1024
#if defined(CONFIG_ZEPHCORE_HYBRID_REPEATER)
#define PUB_TOPIC_MAX 96
#define PUB_QUEUE_LEN 3
#else
#define PUB_TOPIC_MAX 160
#define PUB_QUEUE_LEN 8
#endif

struct pub_msg {
	uint16_t payload_len;
	uint8_t topic;
	char payload[PUB_PAYLOAD_MAX];
};

K_MSGQ_DEFINE(pub_queue_1, sizeof(struct pub_msg), PUB_QUEUE_LEN, 4);
K_EVENT_DEFINE(pub_events_1);
#if defined(CONFIG_ZEPHCORE_HYBRID_REPEATER)
K_MSGQ_DEFINE(pub_queue_2, sizeof(struct pub_msg), PUB_QUEUE_LEN, 4);
K_EVENT_DEFINE(pub_events_2);
#endif

#define PUB_RECONNECT_BIT BIT(0)
#define PUB_STARTED_BIT BIT(1)
#define MQTT_RX_BUF_SIZE 256
#define MQTT_TX_BUF_SIZE 512
#define RETRY_BACKOFF_MIN_S 5
#define RETRY_BACKOFF_MAX_S 300

struct publisher {
	struct k_msgq *queue;
	struct k_event *events;
	struct pub_msg drain;
	const struct ObserverCreds *creds;
	char client_id[64];
	char topics[MQTT_PUB_TOPIC_COUNT][PUB_TOPIC_MAX];
	atomic_t connected;
	void (*connect_cb)(void);
	uint8_t rx_buf[MQTT_RX_BUF_SIZE];
	uint8_t tx_buf[MQTT_TX_BUF_SIZE];
	struct mqtt_client client;
	struct sockaddr_in broker_addr;
	struct mqtt_topic lwt_topic;
	struct mqtt_utf8 lwt_msg, mqtt_user, mqtt_pass, mqtt_client_id;
	uint16_t pkt_id;
	uint32_t retry_backoff_s;
#if defined(CONFIG_ZEPHCORE_HYBRID_REPEATER)
	atomic_t dropped;
#endif
};

static struct publisher publishers[] = {
	{ .queue = &pub_queue_1, .events = &pub_events_1, .retry_backoff_s = RETRY_BACKOFF_MIN_S },
#if defined(CONFIG_ZEPHCORE_HYBRID_REPEATER)
	{ .queue = &pub_queue_2, .events = &pub_events_2, .retry_backoff_s = RETRY_BACKOFF_MIN_S },
#endif
};

/* Only the mesh thread writes the staged payload. Each broker gets a copy. */
static struct pub_msg s_stage;

/* ========== MQTT event callback ========== */

static void mqtt_evt_handler(struct mqtt_client *client,
			     const struct mqtt_evt *evt)
{
	struct publisher *pub = CONTAINER_OF(client, struct publisher, client);
	switch (evt->type) {
	case MQTT_EVT_CONNACK:
		if (evt->result == 0) {
			LOG_INF("MQTT connected");
#if defined(CONFIG_ZEPHCORE_HYBRID_REPEATER)
			k_msgq_purge(pub->queue);
#endif
			atomic_set(&pub->connected, 1);
			if (pub->connect_cb) {
				pub->connect_cb();
			}
		} else {
			/* Broker return codes: 1=bad proto, 2=id rejected, 3=server unavail,
			 * 4=bad user/pass, 5=not authorized */
			LOG_WRN("MQTT CONNACK rejected: return_code=%d",
				evt->param.connack.return_code);
		}
		break;
	case MQTT_EVT_DISCONNECT:
		LOG_INF("MQTT disconnected");
		atomic_clear(&pub->connected);
		break;
	case MQTT_EVT_PUBLISH:
		/* Observer never subscribes — ignore incoming publishes */
		break;
	case MQTT_EVT_PUBACK:
	case MQTT_EVT_PINGRESP:
		break;
	default:
		LOG_DBG("MQTT evt %d", evt->type);
		break;
	}
}

/* ========== Publish helpers ========== */

static int do_publish(struct publisher *pub,
		      const char *topic, const char *payload, int payload_len,
		      bool retain)
{
	struct mqtt_publish_param p = {
		.message = {
			.topic = {
				.topic = {
					.utf8 = (const uint8_t *)topic,
					.size = strlen(topic),
				},
				.qos = MQTT_QOS_0_AT_MOST_ONCE,
			},
			.payload = {
				.data = (uint8_t *)payload,
				.len  = (uint32_t)payload_len,
			},
		},
		.message_id  = ++pub->pkt_id,
		.dup_flag    = 0,
		.retain_flag = retain ? 1 : 0,
	};
	return mqtt_publish(&pub->client, &p);
}

static void publish_status(struct publisher *pub, bool online)
{
	static const char online_json[]  = "{\"status\":\"online\"}";
	static const char offline_json[] = "{\"status\":\"offline\"}";
	const char *msg = online ? online_json : offline_json;
	do_publish(pub, pub->topics[MQTT_PUB_TOPIC_STATUS], msg, strlen(msg), true);
}

/* ========== DNS resolution ========== */

static int resolve_host(const char *host, uint16_t port,
			struct sockaddr_in *out_addr)
{
	struct zsock_addrinfo hints = {
		.ai_family   = AF_INET,
		.ai_socktype = SOCK_STREAM,
	};
	struct zsock_addrinfo *result;

	char port_str[8];
	snprintf(port_str, sizeof(port_str), "%u", port);

	int rc = zsock_getaddrinfo(host, port_str, &hints, &result);
	if (rc != 0) {
		LOG_ERR("DNS lookup failed for %s: %d", host, rc);
		return -EHOSTUNREACH;
	}

	memcpy(out_addr, result->ai_addr, sizeof(*out_addr));
	zsock_freeaddrinfo(result);
	LOG_INF("Resolved %s → port %u", host, port);
	return 0;
}

/* ========== Client setup ========== */

/* Last Will — retained offline status on unexpected connection loss. */
static const char s_lwt_offline[] = "{\"status\":\"offline\"}";

static int setup_client(struct publisher *pub)
{
	mqtt_client_init(&pub->client);

	/* Client ID */
	pub->mqtt_client_id.utf8 = (const uint8_t *)pub->client_id;
	pub->mqtt_client_id.size = strlen(pub->client_id);
	pub->client.client_id    = pub->mqtt_client_id;

	/* Broker address (already resolved) */
	pub->client.broker = &pub->broker_addr;

	/* RX/TX buffers */
	pub->client.rx_buf      = pub->rx_buf;
	pub->client.rx_buf_size = sizeof(pub->rx_buf);
	pub->client.tx_buf      = pub->tx_buf;
	pub->client.tx_buf_size = sizeof(pub->tx_buf);

	/* Keepalive (matches CONFIG_MQTT_KEEPALIVE=60) */
	pub->client.keepalive    = 60;
	pub->client.clean_session = 1;

	/* Credentials */
	if (pub->creds->mqtt_user[0] != '\0') {
		pub->mqtt_user.utf8  = (const uint8_t *)pub->creds->mqtt_user;
		pub->mqtt_user.size  = strlen(pub->creds->mqtt_user);
		pub->client.user_name = &pub->mqtt_user;
	}
	if (pub->creds->mqtt_password[0] != '\0') {
		pub->mqtt_pass.utf8  = (const uint8_t *)pub->creds->mqtt_password;
		pub->mqtt_pass.size  = strlen(pub->creds->mqtt_password);
		pub->client.password = &pub->mqtt_pass;
	}

	/* LWT — retained "offline" published if connection drops */
	pub->lwt_topic.topic.utf8  = (const uint8_t *)pub->topics[MQTT_PUB_TOPIC_STATUS];
	pub->lwt_topic.topic.size  = strlen(pub->topics[MQTT_PUB_TOPIC_STATUS]);
	pub->lwt_topic.qos         = MQTT_QOS_0_AT_MOST_ONCE;
	pub->lwt_msg.utf8          = (const uint8_t *)s_lwt_offline;
	pub->lwt_msg.size          = strlen(s_lwt_offline);
	pub->client.will_topic     = &pub->lwt_topic;
	pub->client.will_message   = &pub->lwt_msg;
	pub->client.will_retain    = 1;

	/* Transport */
	if (pub->creds->mqtt_tls) {
		pub->client.transport.type = MQTT_TRANSPORT_SECURE;
		struct mqtt_sec_config *tls = &pub->client.transport.tls.config;
		/* No certificate pinning — encrypted but no CA verification.
		 * This avoids cert rotation issues (e.g. Let's Encrypt renewals). */
		tls->peer_verify  = TLS_PEER_VERIFY_NONE;
		tls->cipher_count = 0;
		tls->cipher_list  = NULL;
		tls->sec_tag_count = 0;
		tls->sec_tag_list  = NULL;
		tls->hostname      = pub->creds->mqtt_host;  /* SNI */
	} else {
		pub->client.transport.type = MQTT_TRANSPORT_NON_SECURE;
	}

	pub->client.evt_cb = mqtt_evt_handler;

	return 0;
}

/* ========== MQTT poll loop ========== */

static int get_sock(struct publisher *pub)
{
	if (pub->creds->mqtt_tls) {
		return pub->client.transport.tls.sock;
	}
	return pub->client.transport.tcp.sock;
}

/* Wait for socket to be readable, with a timeout_ms cap.
 * Returns > 0 if data available, 0 if timeout, < 0 on error/hangup. */
static int poll_socket(int sock, int timeout_ms)
{
	struct zsock_pollfd pfd = {
		.fd     = sock,
		.events = ZSOCK_POLLIN,
	};
	int rc = zsock_poll(&pfd, 1, timeout_ms);
	if (rc < 0) {
		return -errno;
	}
	if (pfd.revents & (ZSOCK_POLLHUP | ZSOCK_POLLERR)) {
		return -ECONNRESET;
	}
	return rc; /* 0 = timeout, 1 = data ready */
}

static void run_poll_loop(struct publisher *pub)
{
	int sock = get_sock(pub);

	for (;;) {
#if defined(CONFIG_ZEPHCORE_HYBRID_REPEATER)
		if (!k_event_test(&g_wifi_events, WIFI_READY_BIT)) {
			atomic_clear(&pub->connected);
			return;
		}
#endif
		/* Check for external reconnect request */
		if (k_event_test(pub->events, PUB_RECONNECT_BIT)) {
			k_event_clear(pub->events, PUB_RECONNECT_BIT);
			LOG_INF("Reconnect requested");
			break;
		}

		/* Drain publish queue */
		while (k_msgq_get(pub->queue, &pub->drain, K_NO_WAIT) == 0) {
			const char *topic = pub->topics[pub->drain.topic];
			int rc = do_publish(pub, topic,
					    pub->drain.payload, pub->drain.payload_len,
					    IS_ENABLED(CONFIG_ZEPHCORE_HYBRID_REPEATER) &&
					    pub->drain.topic == MQTT_PUB_TOPIC_STATUS);
			if (rc < 0) {
				LOG_WRN("Publish failed: %d", rc);
				atomic_clear(&pub->connected);
				return;
			}
		}

		/* Wait up to 100ms for incoming data (keepalive PINGRESP, etc.) */
		int pr = poll_socket(sock, 100);
		if (pr < 0) {
			LOG_WRN("Socket error in poll loop: %d", pr);
			atomic_clear(&pub->connected);
			return;
		}
		if (pr > 0) {
			int rc = mqtt_input(&pub->client);
			if (rc < 0 && rc != -EAGAIN && rc != -EWOULDBLOCK) {
				LOG_WRN("mqtt_input error: %d", rc);
				atomic_clear(&pub->connected);
				return;
			}
		}

		/* Keepalive ping, a quarter of the keepalive early. mqtt_live()
		 * pings only once the keepalive has fully elapsed, and a broker
		 * that enforces it without grace closes the session first
		 * (devdocs/lld/13-power-management.md, section 12). */
		int left_ms = mqtt_keepalive_time_left(&pub->client);

		if (left_ms >= 0 && left_ms <= (int)pub->client.keepalive * 250) {
			int rc = mqtt_ping(&pub->client);

			if (rc < 0 && rc != -EAGAIN) {
				LOG_WRN("mqtt_ping error: %d", rc);
				atomic_clear(&pub->connected);
				return;
			}
		}

		if (!atomic_get(&pub->connected)) {
			return;
		}
	}
}

/* ========== Publisher thread ========== */

#define MQTT_THREAD_STACK_SIZE 12288
#define MQTT_THREAD_PRIORITY   5

static void backoff_sleep(struct publisher *pub)
{
	LOG_INF("MQTT retry in %u s", pub->retry_backoff_s);
	k_sleep(K_SECONDS(pub->retry_backoff_s));
	pub->retry_backoff_s = MIN(pub->retry_backoff_s * 2, RETRY_BACKOFF_MAX_S);
}

static void mqtt_thread_fn(void *p1, void *p2, void *p3);
K_THREAD_DEFINE(mqtt_pub_thread, MQTT_THREAD_STACK_SIZE,
		mqtt_thread_fn, &publishers[0], NULL, NULL,
		MQTT_THREAD_PRIORITY, 0, 0);

#if defined(CONFIG_ZEPHCORE_HYBRID_REPEATER)
K_THREAD_DEFINE(mqtt_pub_thread_2, MQTT_THREAD_STACK_SIZE,
		mqtt_thread_fn, &publishers[1], NULL, NULL,
		MQTT_THREAD_PRIORITY, 0, 0);
#endif

static void mqtt_thread_fn(void *p1, void *p2, void *p3)
{
	struct publisher *pub = p1;
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	k_event_wait(pub->events, PUB_STARTED_BIT, false, K_FOREVER);

	LOG_INF("MQTT publisher thread started");

	for (;;) {
		atomic_clear(&pub->connected);

		/* Wait until WiFi is ready (blocks indefinitely) */
		LOG_INF("Waiting for WiFi ready...");
		k_event_wait(&g_wifi_events, WIFI_READY_BIT, false, K_FOREVER);

		if (!pub->creds || pub->creds->mqtt_host[0] == '\0') {
			LOG_WRN("No MQTT host configured — set with: set mqtt.host <hostname>");
			k_sleep(K_SECONDS(10));
			continue;
		}

		/* Clear reconnect flag before connecting */
		k_event_clear(pub->events, PUB_RECONNECT_BIT);

		/* Resolve broker hostname */
		int rc = resolve_host(pub->creds->mqtt_host, pub->creds->mqtt_port,
				      &pub->broker_addr);
		if (rc < 0) {
			LOG_WRN("DNS failed");
			backoff_sleep(pub);
			continue;
		}

		/* Configure MQTT client */
		setup_client(pub);

		/* Connect */
		LOG_INF("Connecting to MQTT broker %s:%u (TLS=%u)",
			pub->creds->mqtt_host, pub->creds->mqtt_port,
			(unsigned)pub->creds->mqtt_tls);

		rc = mqtt_connect(&pub->client);
		if (rc < 0) {
			LOG_WRN("mqtt_connect failed: %d", rc);
			backoff_sleep(pub);
			continue;
		}

		/* Wait for CONNACK — poll up to 5s total, 500ms per iteration */
		{
			int sock = get_sock(pub);
			for (int i = 0; i < 10 && !atomic_get(&pub->connected); i++) {
				int pr = poll_socket(sock, 500);
				if (pr < 0) {
					LOG_WRN("CONNACK wait: socket error %d", pr);
					break;
				}
				if (pr > 0) {
					int rc2 = mqtt_input(&pub->client);
					if (rc2 < 0 && rc2 != -EAGAIN &&
					    rc2 != -EWOULDBLOCK) {
						LOG_WRN("CONNACK wait: mqtt_input error %d", rc2);
						break;
					}
				}
			}
		}

		if (!atomic_get(&pub->connected)) {
			LOG_WRN("CONNACK not accepted (broker rejected or no response)");
#if defined(CONFIG_ZEPHCORE_HYBRID_REPEATER)
			mqtt_abort(&pub->client);
#else
			mqtt_disconnect(&pub->client, NULL);
#endif
			backoff_sleep(pub);
			continue;
		}

		/* Connected — reset the failure backoff */
		pub->retry_backoff_s = RETRY_BACKOFF_MIN_S;

#if !defined(CONFIG_ZEPHCORE_HYBRID_REPEATER)
		zc_wifi_station_session_up(true);
#endif

		/* Publish retained "online" status */
		publish_status(pub, true);

		/* Run poll loop until disconnect or reconnect request */
		run_poll_loop(pub);

#if !defined(CONFIG_ZEPHCORE_HYBRID_REPEATER)
		zc_wifi_station_session_up(false);
#endif

		/* Publish "offline" before closing (best-effort) */
		if (atomic_get(&pub->connected)) {
			publish_status(pub, false);
			mqtt_disconnect(&pub->client, NULL);
		} else if (IS_ENABLED(CONFIG_ZEPHCORE_HYBRID_REPEATER)) {
			mqtt_abort(&pub->client);
		} else {
			mqtt_disconnect(&pub->client, NULL);
		}

		LOG_INF("MQTT session ended");
		backoff_sleep(pub);
	}
}

/* ========== Public API ========== */

static void publisher_start(struct publisher *pub, const struct ObserverCreds *creds,
			    const char *client_id, const char *status_topic,
			    const char *packets_topic)
{
	pub->creds = creds;
	snprintf(pub->client_id, sizeof(pub->client_id), "%s", client_id);
	snprintf(pub->topics[MQTT_PUB_TOPIC_STATUS], PUB_TOPIC_MAX, "%s", status_topic);
	snprintf(pub->topics[MQTT_PUB_TOPIC_PACKETS], PUB_TOPIC_MAX, "%s", packets_topic);
	k_event_post(pub->events, PUB_STARTED_BIT);
}

#if defined(CONFIG_ZEPHCORE_HYBRID_REPEATER)
void mqtt_publisher_start_slot(unsigned int slot, const struct ObserverCreds *creds,
			       const char *client_id, const char *status_topic,
			       const char *packets_topic, const char *raw_topic,
			       void (*connect_cb)(void))
{
	struct publisher *pub = &publishers[slot];
	pub->connect_cb = connect_cb;
	snprintf(pub->topics[MQTT_PUB_TOPIC_RAW], PUB_TOPIC_MAX, "%s", raw_topic);
	publisher_start(pub, creds, client_id, status_topic, packets_topic);
}

bool mqtt_publisher_slot_connected(unsigned int slot)
{
	return atomic_get(&publishers[slot].connected);
}

bool mqtt_publisher_captures(enum mqtt_pub_topic topic)
{
	for (unsigned int slot = 0; slot < ARRAY_SIZE(publishers); ++slot) {
		if (mqtt_publisher_slot_connected(slot) && publishers[slot].topics[topic][0]) {
			return true;
		}
	}
	return false;
}

unsigned int mqtt_publisher_slot_dropped(unsigned int slot)
{
	return (unsigned int)atomic_get(&publishers[slot].dropped);
}
#endif

void mqtt_publisher_start(const struct ObserverCreds *creds,
			  const char *client_id,
			  const char *status_topic,
			  const char *packets_topic)
{
	publisher_start(&publishers[0], creds, client_id, status_topic, packets_topic);
}

char *mqtt_publisher_stage(size_t *size)
{
	if (size) {
		*size = sizeof(s_stage.payload);
	}
	return s_stage.payload;
}

void mqtt_publisher_commit(enum mqtt_pub_topic topic, int payload_len)
{
	if (payload_len <= 0) {
		return;
	}
	if (payload_len >= (int)sizeof(s_stage.payload)) {
		payload_len = (int)sizeof(s_stage.payload) - 1;
	}
	s_stage.payload[payload_len] = '\0';
	s_stage.payload_len = (uint16_t)payload_len;
	s_stage.topic = (uint8_t)topic;

#if defined(CONFIG_ZEPHCORE_HYBRID_REPEATER)
	for (unsigned int slot = 0; slot < ARRAY_SIZE(publishers); ++slot) {
		struct publisher *pub = &publishers[slot];
		if (atomic_get(&pub->connected) && pub->topics[topic][0] &&
		    k_msgq_put(pub->queue, &s_stage, K_NO_WAIT) != 0) {
			atomic_inc(&pub->dropped);
		}
	}
#else
	if (k_msgq_put(publishers[0].queue, &s_stage, K_NO_WAIT) != 0) {
		LOG_WRN("Publish queue full — message dropped");
	}
#endif
}

bool mqtt_publisher_is_connected(void)
{
	return atomic_get(&publishers[0].connected);
}

void mqtt_publisher_reconnect(void)
{
	k_event_post(publishers[0].events, PUB_RECONNECT_BIT);
}

void mqtt_publisher_set_connect_cb(void (*cb)(void))
{
	publishers[0].connect_cb = cb;
}
