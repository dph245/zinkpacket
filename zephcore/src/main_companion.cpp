/*
 * SPDX-License-Identifier: MIT
 * ZephCore companion: composition root and mesh event loop.
 *
 * Transports: adapters/ble/ZephyrBLE.cpp, adapters/usb/ZephyrCompanionUSB.cpp.
 * UI to mesh actions: helpers/ui/ui_mesh_actions.cpp.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/util.h>

#include <zephyr/logging/log.h>
LOG_MODULE_REGISTER(zephcore_main, CONFIG_ZEPHCORE_MAIN_LOG_LEVEL);
#include <zephyr/device.h>
#include <zephyr/devicetree.h>

#include <ZephyrDataStore.h>
#include <adapters/clock/ZephyrRTCClock.h>
#include <adapters/clock/ZephyrRTCDiscover.h>
#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/drivers/hwinfo.h>
#include <helpers/boot_info.h>
#include <helpers/LoopWakeStats.h>
#include "mesh_events.h"
#include <zephyr/sys/reboot.h>
#include <ZephyrSensorManager.h>
#include <helpers/time_sync.h>
#include "ui_task.h"
#include "ui_radio_state.h"
#include "ui_mesh_actions.h"
#if IS_ENABLED(CONFIG_ZEPHCORE_UI_DISPLAY)
#include "display.h"
#endif
#include "oled_power.h"
#include "led_gate.h"
#include "buzzer_gate.h"
#if IS_ENABLED(CONFIG_ZEPHCORE_UI_BUZZER)
#include "buzzer.h"
#endif

/* The companion transports (BLE, USB/UART, TCP) as upstream
 * BaseSerialInterfaces; also defines ZEPHCORE_USB_STACK. */
#include <CompanionInterfaces.h>
#include <helpers/MultiSerialInterface.h>
#include <app/CompanionSerial.h>
#if IS_ENABLED(CONFIG_ZEPHCORE_COMPANION_WIFI)
#include <app/CompanionWifi.h>
#endif
#if IS_ENABLED(CONFIG_ZEPHCORE_AX25_KISS)
#include <app/Ax25Kiss.h>
#include <adapters/transport/ZephyrUartStream.h>

#if DT_HAS_CHOSEN(zephcore_kiss_uart)
#define AX25_KISS_UART DT_CHOSEN(zephcore_kiss_uart)
#elif DT_HAS_CHOSEN(zephcore_companion_uart)
#define AX25_KISS_UART DT_CHOSEN(zephcore_companion_uart)
#else
#define AX25_KISS_UART DT_CHOSEN(zephyr_console)
#endif

#if DT_HAS_CHOSEN(zephyr_console)
BUILD_ASSERT(!IS_ENABLED(CONFIG_UART_CONSOLE) ||
	     !DT_SAME_NODE(AX25_KISS_UART, DT_CHOSEN(zephyr_console)),
	     "KISS needs a UART separate from the console");
#endif
#if DT_HAS_CHOSEN(zephyr_shell_uart)
BUILD_ASSERT(!IS_ENABLED(CONFIG_SHELL_BACKEND_SERIAL) ||
	     !DT_SAME_NODE(AX25_KISS_UART, DT_CHOSEN(zephyr_shell_uart)),
	     "KISS needs a UART separate from the shell");
#endif

#endif

#if IS_ENABLED(CONFIG_ZEPHCORE_AX25_KISS_TCP)
#include <adapters/transport/TcpAx25Kiss.h>
BUILD_ASSERT(CONFIG_ZEPHCORE_AX25_KISS_TCP_PORT != CONFIG_ZEPHCORE_TCP_PORT,
	     "KISS and MeshCore Companion must listen on different TCP ports");
#endif
#if IS_ENABLED(CONFIG_ZEPHCORE_AX25_KISS_BLE)
#include <adapters/ble/BleAx25Kiss.h>
#endif
#if IS_ENABLED(CONFIG_ZEPHCORE_AX25_LINK)
#include <app/Ax25Link.h>
#include <app/Ax25Digi.h>
static void process_ax25_timer();
static bool ax25_link_cli(const char *line, char *reply);
#endif
#if IS_ENABLED(CONFIG_ZEPHCORE_WA8DED)
#include <app/Wa8dedHost.h>
static bool process_wa8ded();
static void process_wa8ded_connect_text();
#endif

#define ZEPHCORE_KISS_ACTIVE (IS_ENABLED(CONFIG_ZEPHCORE_AX25_KISS) || \
			      IS_ENABLED(CONFIG_ZEPHCORE_AX25_KISS_TCP))
#if ZEPHCORE_KISS_ACTIVE
static void process_kiss_rx();
#endif

#if ZEPHCORE_USB_STACK || IS_ENABLED(CONFIG_ZEPHCORE_AX25_LINK)
#include <mesh/Ax25Address.h>
#endif

#if ZEPHCORE_USB_STACK
#include <ZephyrUSBCDC.h>
#include <zephpacket/ax25.h>
#endif

#if IS_ENABLED(CONFIG_ZEPHCORE_UI_DESIGN_JOYSTICK)
#include <joystick_ui_task.h>
#include <joystick_ui_hooks.h>
#endif

/* Radio + mesh includes (shared header selects LR1110 or SX126x) */
#include <src/RadioIncludes.h>
#ifdef ZEPHCORE_LORA
#include <app/CompanionMesh.h>
#include <helpers/CommonCLI.h>
#include <helpers/pm_sleep_guard.h>
#include <helpers/StatsFormatHelper.h>
#include <app/CompanionCLI.h>
#include <helpers/battery_curve.h>
#include <zephyr_poweroff.h>
#include <app/PowerPolicy.h>
#if IS_ENABLED(CONFIG_ZEPHCORE_BLE_OTA)
#include "ble_ota.h"
#endif
#endif

#if IS_ENABLED(CONFIG_ZEPHCORE_PACKET_LOGGING)
/* helpers/PacketLog.h hook, a no-op here: packet_logging.conf is for the
 * repeater, room server and observer consoles. A companion's USB port carries
 * the binary app protocol, and its text CLI echoes through its own TX ring
 * (adapters/usb/ZephyrCompanionUSB.cpp). */
extern "C" void zc_console_line_start(void) {}
#endif

/* Without this a BLE controller assert freezes the CPU at top IRQ priority
 * with no output; log the location and reboot. */
#if IS_ENABLED(CONFIG_BT_CTLR_ASSERT_HANDLER)
extern "C" void bt_ctlr_assert_handle(char *file, uint32_t line)
{
	LOG_ERR("!!! BLE CONTROLLER ASSERT: %s:%u !!!", file ? file : "?", line);
	k_sleep(K_MSEC(100));  /* let the log drain */
	sys_reboot(SYS_REBOOT_COLD);
}
#endif

/* The mesh thread blocks on these; ISRs and callbacks post them. The shared
 * bits are in mesh_events.h; these are the companion's own. */
#define MESH_EVENT_UI_ACTION     BIT(MESH_EVENT_ROLE_BASE)      /* Button action from UI (deferred to mesh thread) */
#define MESH_EVENT_JOYSTICK_LOOP BIT(MESH_EVENT_ROLE_BASE + 1)  /* Run the joystick UI loop (on input, notify or its timers) */
#define MESH_EVENT_PREFS_DIRTY   BIT(MESH_EVENT_ROLE_BASE + 2)  /* Prefs mutated off-main; main flushes to flash */
#define MESH_EVENT_CONTACT_ITER  BIT(MESH_EVENT_ROLE_BASE + 3)  /* Continue contact-dump iteration on main thread */
#define MESH_EVENT_LINK          BIT(MESH_EVENT_ROLE_BASE + 4)  /* A transport connected or disconnected */
#define MESH_EVENT_PERSIST       BIT(MESH_EVENT_ROLE_BASE + 5)  /* Flush deferred writes: a reboot/power-off waits on it */
#if IS_ENABLED(CONFIG_ZEPHCORE_AX25_LINK)
#define MESH_EVENT_AX25_TIMER       BIT(MESH_EVENT_ROLE_BASE + 6)
#else
#define MESH_EVENT_AX25_TIMER       0
#endif

#ifdef ZEPHCORE_LORA
static void save_prefs_to_flash(void);
static void power_policy_tick(void);
#endif

#define MESH_EVENT_BASE          (MESH_EVENT_LORA_RX | MESH_EVENT_LORA_TX_DONE | \
	MESH_EVENT_BLE_RX | MESH_EVENT_HOUSEKEEPING | MESH_EVENT_UI_ACTION |  \
	MESH_EVENT_GPS_ACTION | MESH_EVENT_TX_DRAIN | MESH_EVENT_PREFS_DIRTY | \
	MESH_EVENT_CONTACT_ITER | MESH_EVENT_LINK | MESH_EVENT_PERSIST | MESH_EVENT_AX25_TIMER)
#if IS_ENABLED(CONFIG_ZEPHCORE_UI_DESIGN_JOYSTICK)
#define MESH_EVENT_ALL           (MESH_EVENT_BASE | MESH_EVENT_JOYSTICK_LOOP)
#else
#define MESH_EVENT_ALL           MESH_EVENT_BASE
#endif

#define HOUSEKEEPING_INTERVAL_MS CONFIG_ZEPHCORE_HOUSEKEEPING_INTERVAL_MS

static struct k_event mesh_events;

static void process_companion_rx(void);   /* runs on MAIN thread (see link_on_rx) */
static void run_contact_iteration(void);  /* runs on MAIN thread (see MESH_EVENT_CONTACT_ITER) */
static void housekeeping_timer_fn(struct k_timer *timer);
#if ZEPHCORE_USB_STACK
static void companion_cli_run(const char *line);  /* main-thread text-CLI exec */
#endif

#if IS_ENABLED(CONFIG_ZEPHCORE_UI_DESIGN_JOYSTICK)
static JoystickUITask joystick_ui_task;

static void joystick_signal_refresh(void)
{
	k_event_post(&mesh_events, MESH_EVENT_JOYSTICK_LOOP);
}

static void joystick_signal_tx(void)
{
	k_event_post(&mesh_events, MESH_EVENT_TX_DRAIN);
}
#endif

/* Threading rule for everything below: the mesh state (packet pool,
 * dispatcher, contact table) belongs to the MAIN thread. Transport callbacks
 * run on sysworkq or in ISR context, so they only queue and post an event;
 * the work happens in the event loop. Breaking this caused the stuck
 * "Sending..." bug (a reply parsed on sysworkq raced loop()). */

#if ZEPHCORE_USB_STACK
/* Completed USB text-CLI lines, drained on MESH_EVENT_BLE_RX. */
#define CLI_LINE_BUF_SIZE 256
struct companion_cli_line { char buf[CLI_LINE_BUF_SIZE]; };
K_MSGQ_DEFINE(companion_cli_queue, sizeof(struct companion_cli_line), 4, 4);
#endif

K_TIMER_DEFINE(housekeeping_timer, housekeeping_timer_fn, NULL);

#ifdef ZEPHCORE_LORA
static CompanionMesh *companion_mesh_ptr;

/* The thread running mesh_event_loop(), once it is running. */
static k_tid_t mesh_thread;
static K_SEM_DEFINE(persist_done, 0, 1);

/* Bounds a reboot/power-off requested off the main thread. A full contacts
 * rewrite is a second or two on internal flash; past this the device goes
 * down anyway rather than hang on a wedged main thread. */
#define PERSIST_WAIT_MS 5000

/* Main thread: the deferred contacts/channels writes, and a prefs save still
 * waiting in the event mask. */
static void persist_pending_writes(void)
{
	if (k_event_clear(&mesh_events, MESH_EVENT_PREFS_DIRTY) & MESH_EVENT_PREFS_DIRTY) {
		save_prefs_to_flash();
	}
	companion_mesh_ptr->flushPendingWrites();
}

/* zephyr_poweroff.h: every clean reboot and power-off path calls this. The
 * lazy contacts deadline is long (CompanionMesh.h), so a clean shutdown that
 * skipped it would lose the last hour of contact updates. */
extern "C" void zephcore_persist_before_off(void)
{
	if (!companion_mesh_ptr) {
		return;
	}
	if (!mesh_thread || k_current_get() == mesh_thread) {
		persist_pending_writes();
		return;
	}
	/* The mesh state belongs to the main thread: hand the flush over. */
	k_sem_reset(&persist_done);
	k_event_post(&mesh_events, MESH_EVENT_PERSIST);
	if (k_sem_take(&persist_done, K_MSEC(PERSIST_WAIT_MS)) != 0) {
		LOG_WRN("persist before off: main thread did not flush in %d ms",
			PERSIST_WAIT_MS);
	}
}
#endif

/* ========== Companion transports ==========
 * As upstream's companion_radio/main.cpp: every transport this build has is a
 * BaseSerialInterface in one MultiSerialInterface. Every connected one gets
 * every frame; a command from any of them is served. */
static MultiSerialInterface interface_manager;
static CompanionSerial companion_serial(interface_manager);
#if IS_ENABLED(CONFIG_BT)
static ZephyrBLEInterface ble_interface;
#endif
#if ZEPHCORE_USB_STACK
static ZephyrSerialInterface usb_interface;
#endif
#if IS_ENABLED(CONFIG_ZEPHCORE_TRANSPORT_TCP)
static ZephyrTcpInterface tcp_interface;
#endif

/* The transports' callbacks run on their own threads (BT, sysworkq, ISR, the
 * TCP listener), so they only post; the work happens in the event loop. */
static void link_on_rx(void)
{
	k_event_post(&mesh_events, MESH_EVENT_BLE_RX);
}

/* A transport's TX drained: resume the contact dump and the TX drain. */
static void link_on_tx_idle(void)
{
	k_event_post(&mesh_events, MESH_EVENT_CONTACT_ITER);
	k_event_post(&mesh_events, MESH_EVENT_TX_DRAIN);
}

/* Counted, so the loop sees every edge even when several coalesce into one
 * MESH_EVENT_LINK. */
static atomic_t link_ups;
static atomic_t link_downs;

static void link_on_connected(void)
{
	atomic_inc(&link_ups);
	k_event_post(&mesh_events, MESH_EVENT_LINK);
}

static void link_on_disconnected(void)
{
	atomic_inc(&link_downs);
	k_event_post(&mesh_events, MESH_EVENT_LINK);
}

static const struct companion_link_cbs link_cbs = {
	.on_rx = link_on_rx,
	.on_tx_idle = link_on_tx_idle,
	.on_connected = link_on_connected,
	.on_disconnected = link_on_disconnected,
};

#if IS_ENABLED(CONFIG_BT)
#if IS_ENABLED(CONFIG_ZEPHCORE_BLE_DFU)
static void ble_on_dfu_request(void)
{
	mesh_reboot_to_ota_dfu();  /* GPREGRET 0xA8 + reset; never returns */
}
#endif

static const struct ble_callbacks ble_cbs = {
	.link = link_cbs,
#if IS_ENABLED(CONFIG_ZEPHCORE_BLE_DFU)
	.on_dfu_request = ble_on_dfu_request,
#endif
};
#endif

/* The last client went away: drop the contact dump (a stale
 * PACKET_CONTACT_END would confuse the next session), keep the un-ACKed
 * message queued for re-send, free an abandoned sign buffer, and drop a held
 * reply nobody will read. Not while another transport is still connected:
 * it shares the dump and the sync. */
static void companion_session_cleanup(void)
{
	companion_serial.drop();
#ifdef ZEPHCORE_LORA
	companion_mesh_ptr->cancelContactIterator();
	companion_mesh_ptr->cancelSyncPending();
	companion_mesh_ptr->cleanupSignState();
#endif
}

/* Which transports have a client right now, for the display (UI_LINK_*). */
static uint8_t link_transports(void)
{
	uint8_t mask = 0;

#if IS_ENABLED(CONFIG_BT)
	if (zephcore_ble_is_connected()) {
		mask |= UI_LINK_BLE;
	}
#endif
#if ZEPHCORE_USB_STACK
	if (zephcore_usb_companion_link_up()) {
		mask |= UI_LINK_USB;
	}
#endif
#if IS_ENABLED(CONFIG_ZEPHCORE_TRANSPORT_TCP)
	if (tcp_companion_is_connected()) {
		mask |= UI_LINK_TCP;
	}
#endif
	return mask;
}

/* MESH_EVENT_LINK: a transport (USB and TCP sessions included) connected or
 * disconnected. The app-connected events drive the UI's connection status;
 * the mask says which transport it is. */
static void process_link_change(void)
{
	ui_set_link_transports(link_transports());
	if (atomic_set(&link_ups, 0) > 0) {
		ui_notify(UI_EVENT_APP_CONNECTED);
	}
	if (atomic_set(&link_downs, 0) > 0 && !companion_serial.isConnected()) {
		companion_session_cleanup();
		ui_notify(UI_EVENT_APP_DISCONNECTED);
	}
}

/* A binary companion client is listening on some transport (a USB text-CLI
 * session is not one). */
static bool companion_transport_up(void)
{
	return companion_serial.isConnected();
}

/* Inbound binary frames, on MESH_EVENT_BLE_RX. */
static void process_companion_rx(void)
{
	uint8_t buf[MAX_FRAME_SIZE];
	size_t len;
	bool handled = false;

	/* CompanionSerial reads nothing while it holds a reply */
	while ((len = companion_serial.checkRecvFrame(buf)) > 0) {
		handled = true;
#ifdef ZEPHCORE_LORA
		/* A contact dump survives commands in between (the app talks to us
		 * mid-sync); only CMD_APP_START or a disconnect ends it. */
		if (!companion_mesh_ptr->handleCmdFrame(buf, len)) {
			LOG_DBG("rx_process: unknown cmd 0x%02x len=%u", buf[0], (unsigned)len);
			uint8_t err_rsp[] = { 0x01, 0x01 };  /* PACKET_ERROR, ERR_UNSUPPORTED */
			companion_serial.writeFrame(err_rsp, sizeof(err_rsp));
		}
#endif
	}

	/* A command may have started a multi-frame response (the contact dump);
	 * pump it. Only after a handled frame: CONTACT_ITER also runs this
	 * function, and an unconditional post spun the main thread at 100% CPU. */
	if (handled) {
		k_event_post(&mesh_events, MESH_EVENT_CONTACT_ITER);
	}
}

/* The contact dump, as far as every connected transport has room
 * (MESH_EVENT_CONTACT_ITER); a transport's TX idle brings us back. Only while a
 * client is connected: with none no write succeeds and the loop would not end. */
static void run_contact_iteration(void)
{
#ifdef ZEPHCORE_LORA
	if (!companion_mesh_ptr) {
		return;
	}
	while (companion_serial.isConnected() && !companion_serial.isWriteBusy()) {
		if (!companion_mesh_ptr->continueContactIteration()) {
			break;  /* iteration complete */
		}
	}
#endif
}

/* The main thread: blocks until an event, plus the housekeeping tick. */
static void mesh_event_loop(void)
{
	LOG_INF("starting event-driven loop");
#ifdef ZEPHCORE_LORA
	mesh_thread = k_current_get();
#endif

	k_timer_start(&housekeeping_timer, K_MSEC(HOUSEKEEPING_INTERVAL_MS),
		      K_MSEC(HOUSEKEEPING_INTERVAL_MS));

	for (;;) {
		uint32_t events = k_event_wait(&mesh_events, MESH_EVENT_ALL, false, K_FOREVER);
		k_event_clear(&mesh_events, events);
		loopWakeNote(events);

		/* TX-idle resumes both the retained reply and commands left in RX.
		 * Housekeeping is a fallback if a transport loses its drain kick. */
		companion_serial.retry();

		if (events & MESH_EVENT_LINK) {
			process_link_change();
		}

#ifdef ZEPHCORE_LORA
		/* A reboot/power-off on another thread is waiting for this. */
		if ((events & MESH_EVENT_PERSIST) && companion_mesh_ptr) {
			persist_pending_writes();
			k_sem_give(&persist_done);
		}
#endif

#ifdef ZEPHCORE_LORA
		/* UI button actions (advert, pref saves) */
		if (events & MESH_EVENT_UI_ACTION) {
			mesh_handle_ui_actions();
		}

		/* GPS wake/timeout. GNSS configuration blocks on a semaphore the
		 * system work queue signals, so it would deadlock there. */
		if (events & MESH_EVENT_GPS_ACTION) {
			gps_process_event();
			ui_set_gps_available(gps_is_available());  /* the boot probe may clear it */
			mesh_refresh_gps_ui_state();
		}

		/* Inbound frames and CLI lines, before loop() drains what they
		 * queued. */
		if (events & (MESH_EVENT_BLE_RX | MESH_EVENT_CONTACT_ITER |
			      MESH_EVENT_HOUSEKEEPING)) {
			process_companion_rx();
#if ZEPHCORE_KISS_ACTIVE
			process_kiss_rx();
#endif
#if ZEPHCORE_USB_STACK
			struct companion_cli_line c;
			while (k_msgq_get(&companion_cli_queue, &c, K_NO_WAIT) == 0) {
				companion_cli_run(c.buf);
			}
#endif
		}

		if (events & MESH_EVENT_CONTACT_ITER) {
			run_contact_iteration();
		}

		/* Radio/transport/TX events, and housekeeping for loop()'s own
		 * deadlines (lazy contact/channel flush, send timeout, keep-alive),
		 * which would otherwise wait for unrelated traffic. */
		if (companion_mesh_ptr &&
		    (events & (MESH_EVENT_LORA_RX | MESH_EVENT_LORA_TX_DONE |
			       MESH_EVENT_BLE_RX | MESH_EVENT_TX_DRAIN |
			       MESH_EVENT_HOUSEKEEPING))) {
			companion_mesh_ptr->loop();
#if IS_ENABLED(CONFIG_ZEPHCORE_WA8DED)
			process_wa8ded_connect_text();
#endif
		}
#if IS_ENABLED(CONFIG_ZEPHCORE_AX25_LINK)
		if (events & MESH_EVENT_AX25_TIMER) process_ax25_timer();
#endif

		if (events & MESH_EVENT_HOUSEKEEPING) {
			/* Noise floor, adaptive-CAD probe, RX watchdog: never on
			 * packet-driven events. */
			if (companion_mesh_ptr) {
				companion_mesh_ptr->maintenanceLoop();
			}

			/* Contact-dump watchdog: only the tx-idle callback pumps the
			 * dump, so one lost kick strands it. Re-kick only if the
			 * cursor did not move for a whole tick. */
			static int wd_last_iter_idx = -1;
			if (companion_mesh_ptr && companion_mesh_ptr->isContactIterActive()) {
				int idx = companion_mesh_ptr->getContactIterIdx();
				if (idx == wd_last_iter_idx) {
					LOG_WRN("contact dump watchdog: no progress at %d, resuming", idx);
					k_event_post(&mesh_events, MESH_EVENT_CONTACT_ITER);
				}
				wd_last_iter_idx = idx;
			} else {
				wd_last_iter_idx = -1;
			}

			/* Offline-queue watchdog (see msgWaitingWatchdog), only with
			 * a live client: a reconnect drains the queue anyway, and a
			 * prompt into a dead link would only delay the next one. */
			if (companion_mesh_ptr && companion_transport_up()) {
				companion_mesh_ptr->msgWaitingWatchdog();
			}

#if IS_ENABLED(CONFIG_BT)
			/* Advertising watchdog: a transient bt_le_adv_start failure
			 * otherwise leaves the node undiscoverable until reboot. */
			if (zephcore_ble_is_enabled() && !zephcore_ble_is_connected() && !zephcore_ble_is_advertising()) {
				LOG_WRN("BLE adv watchdog: not advertising, re-enabling");
				zephcore_ble_set_enabled(true);
			}
#endif

			mesh_housekeeping_ui_refresh();
#if IS_ENABLED(CONFIG_ZEPHCORE_COMPANION_WIFI) && defined(ZEPHCORE_LORA)
			companion_wifi_ui_refresh();
#endif

			if (companion_mesh_ptr) {
				companion_mesh_ptr->timeSyncTick();
			}

			/* Low-battery auto-shutdown and the v-contact alert, UI or
			 * not (app/PowerPolicy.cpp). */
			power_policy_tick();
		}

		/* Prefs changed off-main: the flash write happens here, and posts
		 * coalesce into one write. */
		if ((events & MESH_EVENT_PREFS_DIRTY) && companion_mesh_ptr) {
			save_prefs_to_flash();
		}
#endif

#if IS_ENABLED(CONFIG_ZEPHCORE_UI_DESIGN_JOYSTICK)
		if (events & MESH_EVENT_JOYSTICK_LOOP) {
			joystick_ui_task.loop();
		}
#endif
	}
}

static void housekeeping_timer_fn(struct k_timer *timer)
{
	ARG_UNUSED(timer);
	k_event_post(&mesh_events, MESH_EVENT_HOUSEKEEPING);
}

#ifdef ZEPHCORE_LORA
/* ISR context */
static void lora_rx_callback(void *user_data)
{
	ARG_UNUSED(user_data);
	k_event_post(&mesh_events, MESH_EVENT_LORA_RX);
}

/* Driver work queue, when an async TX finishes */
static void lora_tx_done_callback(void *user_data)
{
	ARG_UNUSED(user_data);
	k_event_post(&mesh_events, MESH_EVENT_LORA_TX_DONE);
}

/* The dispatcher queued a delayed packet: wake when the delay expires. */
static void tx_drain_work_fn(struct k_work *work)
{
	ARG_UNUSED(work);
	k_event_post(&mesh_events, MESH_EVENT_TX_DRAIN);
}

static K_WORK_DELAYABLE_DEFINE(tx_drain_work, tx_drain_work_fn);

static void tx_queued_callback(uint32_t delay_ms, void *user_data)
{
	ARG_UNUSED(user_data);
	k_work_reschedule(&tx_drain_work, K_MSEC(delay_ms));
}
#endif

static mesh::ZephyrRTCClock rtc_clock;
static ZephyrDataStore data_store(rtc_clock);

#ifdef ZEPHCORE_LORA
static mesh::ZephyrBoard zephyr_board;

/* main() binds the radio to companion_mesh.prefs (setPrefs) before begin(). */
static const struct device *const lora_dev = DEVICE_DT_GET(DT_ALIAS(lora0));
static mesh::LoRaRadio lora_radio(lora_dev, zephyr_board);

static uint16_t get_battery_mv(void)
{
	return zephyr_board.getBattMilliVolts();
}

static mesh::ZephyrMillisecondClock ms_clock;
static mesh::ZephyrRNG zephyr_rng;
static SimpleMeshTables mesh_tables;
static StaticPoolPacketManager packet_mgr;
/* A WiFi companion on a PSRAM board keeps this object (its contacts table and
 * offline queue are ~110 KB) in PSRAM, so WiFi and BLE fit in internal DRAM.
 * Safe: only the main thread touches it, never an ISR or a flash operation,
 * and the SoC boot zeroes .ext_ram.bss before any constructor runs. */
#if IS_ENABLED(CONFIG_ZEPHCORE_COMPANION_WIFI) && IS_ENABLED(CONFIG_SOC_FAMILY_ESPRESSIF_SPIRAM)
#define COMPANION_MESH_SECTION __attribute__((section(".ext_ram.bss.companion_mesh")))
#else
#define COMPANION_MESH_SECTION
#endif
static CompanionMesh companion_mesh COMPANION_MESH_SECTION (lora_radio, ms_clock, zephyr_rng,
	rtc_clock, packet_mgr, mesh_tables, data_store);

static void save_prefs_to_flash(void)
{
	data_store.savePrefs(companion_mesh_ptr->prefs);
}

/* ========== Companion CLI ==========
 * The CommonCLI behind CompanionMesh::handleCommand, whose front-ends are the
 * app's CMD_RUN_CLI_COMMAND, the USB text console (the '<' sync byte tells V3
 * frames from text; BLE NUS has no such marker, so it has no text console),
 * the v-contact chat, and over-the-air TXT_TYPE_CLI_COMMAND. Not gated on
 * ZEPHCORE_USB_STACK. */

/* No reply held, and every transport's TX drained. */
static bool companion_transport_tx_idle(void)
{
	if (companion_serial.holding()) {
		return false;
	}
#if IS_ENABLED(CONFIG_BT)
	if (!ble_interface.txIdle()) {
		return false;
	}
#endif
#if ZEPHCORE_USB_STACK
	if (!usb_interface.txIdle()) {
		return false;
	}
#endif
#if IS_ENABLED(CONFIG_ZEPHCORE_TRANSPORT_TCP)
	if (!tcp_interface.txIdle()) {
		return false;
	}
#endif
	return true;
}

#if IS_ENABLED(CONFIG_ZEPHCORE_AX25_KISS)
static ZephyrUartStream kiss_uart;
static Ax25Kiss ax25_kiss(kiss_uart, companion_mesh);
#if IS_ENABLED(CONFIG_ZEPHCORE_AX25_KISS_BLE)
static bool kiss_uart_ready;
static BleAx25Kiss ble_ax25_kiss(companion_mesh);
#endif
#elif IS_ENABLED(CONFIG_ZEPHCORE_AX25_KISS_TCP)
static TcpAx25Kiss ax25_kiss(companion_mesh);
#endif

#if ZEPHCORE_KISS_ACTIVE
static void process_kiss_rx()
{
#if IS_ENABLED(CONFIG_ZEPHCORE_WA8DED)
	if (process_wa8ded()) {
		ble_ax25_kiss.poll();
		return;
	}
#endif
#if IS_ENABLED(CONFIG_ZEPHCORE_AX25_KISS_BLE)
	if (kiss_uart_ready) ax25_kiss.poll();
	ble_ax25_kiss.poll();
#else
	ax25_kiss.poll();
#endif
}
#endif

static CompanionCLICallbacks companion_cli_cbs(data_store, companion_mesh, lora_radio, zephyr_board,
					       ms_clock, packet_mgr, companion_transport_tx_idle);
/* No region map and no client ACL: a companion has neither (nullptr both). */
static CommonCLI companion_cli(zephyr_board, rtc_clock, sensors, nullptr, nullptr,
			       &companion_mesh.prefs, &companion_cli_cbs);

/* CMD_SET_RADIO_PARAMS / CMD_SET_RADIO_TX_POWER (needs companion_cli, hence
 * here). Unlike the CLI's `set radio` this applies live, so the radio is
 * already on the new preset when the CAD state resets: preset_pending false. */
static void radio_reconfigure(bool preset_changed)
{
	lora_radio.reconfigure();

	if (preset_changed) {
		companion_cli.resetCadState(false);
	}
}

#if defined(CONFIG_ZEPHCORE_AUTO_SHUTDOWN_MILLIVOLTS) && \
	CONFIG_ZEPHCORE_AUTO_SHUTDOWN_MILLIVOLTS > 0
#define ZEPHCORE_HAS_AUTO_SHUTDOWN 1
#else
#define ZEPHCORE_HAS_AUTO_SHUTDOWN 0
#endif

/* ========== Low-battery policy (app/PowerPolicy.cpp) ==========
 * Auto-shutdown and the v-contact alert, on every companion that reads a
 * battery. These hooks are its only v-contact side. */

/* Just before a low-battery power-off: with an app connected, send the notice
 * live (the policy then waits a short grace). Otherwise the policy stores the
 * reason for the next boot, since the offline queue does not survive System
 * OFF. */
static bool power_notify_shutdown(void)
{
	if (companion_transport_up() && companion_mesh.isVContactEnabled()) {
		companion_mesh.vcontactNotify("Powering off: low battery");
		return true;
	}
	return false;
}

static void power_battery_alert(uint16_t mv, uint16_t threshold_mv)
{
	char msg[48];

	snprintf(msg, sizeof(msg), "Battery low: %u mV (alert at %u mV)", mv, threshold_mv);
	companion_mesh.vcontactNotify(msg);
}

static bool power_alert_enabled(void)
{
	return companion_mesh.isVContactEnabled();
}

static void power_prefs_dirty(void)
{
	k_event_post(&mesh_events, MESH_EVENT_PREFS_DIRTY);
}

static PowerPolicy power_policy(zephyr_board, companion_mesh.prefs,
				{power_notify_shutdown, power_battery_alert, power_alert_enabled,
				 power_prefs_dirty});

static void power_policy_tick(void)
{
	power_policy.tick();
}

/* The `v.*` commands (v-contact settings) and `help`. True if the line was one. */
static bool handle_vcontact_cli(const char *line, char *reply)
{
	if (strcmp(line, "help") == 0 || strcmp(line, "?") == 0) {
		/* There is no global help: list the companion extras only. */
		strcpy(reply,
		/* Short: the whole reply must fit one companion frame (the
		 * padded table this replaced lost its last line). */
		       "Companion extras (get|set):\r\n"
#if ZEPHCORE_HAS_AUTO_SHUTDOWN
		       " autoshutdown <mV>, 0 = off\r\n"
#endif
		       " v.contact on|off\r\n"
		       " v.batteryalert <mV>|0|default\r\n"
		       " msg.alerts dm|all|default"
#if IS_ENABLED(CONFIG_BT)
		       "\r\n ble.name <shortname>|default"
#endif
		);
		return true;
	}
	if (strcmp(line, "get v.contact") == 0) {
		snprintf(reply, CLI_REPLY_SIZE, "v.contact: %s",
			 companion_mesh.prefs.v_contact_enabled ? "on" : "off");
		return true;
	}
	if (strncmp(line, "set v.contact ", 14) == 0) {
		const char *arg = line + 14;
		while (*arg == ' ') arg++;
		bool en;
		if (strcmp(arg, "on") == 0 || strcmp(arg, "1") == 0) {
			en = true;
		} else if (strcmp(arg, "off") == 0 || strcmp(arg, "0") == 0) {
			en = false;
		} else {
			strcpy(reply, "ERROR: use on|off|1|0");
			return true;
		}
		bool was = companion_mesh.prefs.v_contact_enabled != 0;
		companion_mesh.prefs.v_contact_enabled = en ? 1 : 0;
		k_event_post(&mesh_events, MESH_EVENT_PREFS_DIRTY);
		if (en && !was) {
			companion_mesh.vcontactPushAdvert();
		} else if (!en && was) {
			companion_mesh.vcontactPushDeleted();
			/* The app drops the contact, and its flags with it. */
			companion_mesh.prefs.v_contact_flags = 0;
		}
		snprintf(reply, CLI_REPLY_SIZE, "OK - v.contact %s", en ? "on" : "off");
		return true;
	}
	if (strcmp(line, "get v.batteryalert") == 0) {
		uint16_t pref = companion_mesh.prefs.v_battery_alert_mv;
		if (pref == 0) {
			strcpy(reply, "v.batteryalert: off");
		} else if (pref == 0xFFFF) {
			snprintf(reply, CLI_REPLY_SIZE, "v.batteryalert: default (%u mV)",
				 power_policy.alertThresholdMv());
		} else {
			snprintf(reply, CLI_REPLY_SIZE, "v.batteryalert: %u mV", pref);
		}
		return true;
	}
	if (strncmp(line, "set v.batteryalert ", 19) == 0) {
		const char *arg = line + 19;
		while (*arg == ' ') arg++;
		uint16_t v;
		if (strncmp(arg, "default", 7) == 0) {
			v = 0xFFFF;
		} else {
			/* Numbers only, same validation as autoshutdown. */
			char *end = NULL;
			long n = strtol(arg, &end, 10);
			while (*end == ' ' || *end == '\r' || *end == '\n' || *end == '\t') {
				end++;
			}
			if (arg[0] < '0' || arg[0] > '9' || *end != '\0' || n > 5000) {
				strcpy(reply, "ERROR: use 0 (off), 1-5000 mV, or default");
				return true;
			}
			v = (uint16_t)n;
		}
		companion_mesh.prefs.v_battery_alert_mv = v;
		k_event_post(&mesh_events, MESH_EVENT_PREFS_DIRTY);
		power_policy.rearmAlert();
		if (v == 0) {
			strcpy(reply, "OK - v.batteryalert off");
		} else if (v == 0xFFFF) {
			snprintf(reply, CLI_REPLY_SIZE, "OK - v.batteryalert default (%u mV)",
				 power_policy.alertThresholdMv());
		} else {
			snprintf(reply, CLI_REPLY_SIZE, "OK - v.batteryalert %u mV", v);
		}
		return true;
	}
	return false;
}


/* The CompanionMesh::handleCommand callback (main thread). The v-contact and
 * autoshutdown commands never see a remote sender: handleCommand stops those. */
static_assert(COMPANION_CLI_REPLY_SIZE == CLI_REPLY_SIZE,
	      "companion CLI reply buffer must match CommonCLI reply size");

static void companion_cli_exec(const char *line, uint32_t sender_timestamp,
			       uint8_t reply_hdr_used, char *reply)
{
	reply[0] = '\0';
#if IS_ENABLED(CONFIG_ZEPHCORE_AX25_LINK)
	if (sender_timestamp == 0 && ax25_link_cli(line, reply)) return;
#endif
#if IS_ENABLED(CONFIG_ZEPHCORE_AX25_KISS_BLE)
	if (sender_timestamp == 0 && strcmp(line, "get kiss.ble.stats") == 0) {
		ble_ax25_kiss.formatStats(reply, CLI_REPLY_SIZE);
		return;
	}
#endif
#if ZEPHCORE_KISS_ACTIVE
	if (sender_timestamp == 0 && strcmp(line, "get kiss.stats") == 0) {
		ax25_kiss.formatStats(reply, CLI_REPLY_SIZE);
		return;
	}
#endif
	if (handle_vcontact_cli(line, reply)) {
		return;
	}
	if (power_policy.handleCommand(line, reply, CLI_REPLY_SIZE)) {
		return;
	}
#if IS_ENABLED(CONFIG_ZEPHCORE_COMPANION_WIFI)
	if (companion_wifi_cli(line, companion_mesh.prefs, save_prefs_to_flash, reply)) {
		return;
	}
#endif
#if IS_ENABLED(CONFIG_BT)
	auto &short_name = companion_mesh.prefs.ble_short_name;
	if (strcmp(line, "get ble.name") == 0) {
		snprintf(reply, CLI_REPLY_SIZE, "> %s", short_name[0] ? short_name : "default");
		return;
	}
	constexpr char set_ble_name[] = "set ble.name ";
	const bool reset_ble_name = strcmp(line, "set ble.name") == 0;
	if (reset_ble_name || strncmp(line, set_ble_name, sizeof(set_ble_name) - 1) == 0) {
		const char *arg = reset_ble_name ? "default" : line + sizeof(set_ble_name) - 1;
		if (strcmp(arg, "default") == 0) {
			arg = "";
		} else if (!validBleShortName(arg)) {
			snprintf(reply, CLI_REPLY_SIZE, "Error: use 1-%u chars A-Z a-z 0-9 _ - or default",
				 (unsigned)BLE_SHORT_NAME_MAX);
			return;
		}
		char previous[sizeof(short_name)];
		memcpy(previous, short_name, sizeof(previous));
		strcpy(short_name, arg);
		if (!data_store.savePrefs(companion_mesh.prefs)) {
			memcpy(short_name, previous, sizeof(previous));
			strcpy(reply, "Error: could not save BLE name");
			return;
		}
		strcpy(reply, "OK - reboot to apply");
		return;
	}
#endif
	companion_cli.setReplyHeaderUsed(reply_hdr_used);
	companion_cli.handleCommand(sender_timestamp, line, reply);
}

#if IS_ENABLED(CONFIG_ZEPHCORE_AX25_LINK)
static void ax25_timer_wake(struct k_timer *)
{
	k_event_post(&mesh_events, MESH_EVENT_AX25_TIMER);
}
K_TIMER_DEFINE(ax25_timer, ax25_timer_wake, nullptr);

static void update_ax25_timer();

template<uint8_t Slot>
static void ax25_link_completed(bool sent, uint32_t now);

static Ax25TxPool ax25_tx_pool;
static bool ax25_airtime_held()
{
	return companion_mesh.txAirtimeHeld();
}

static Ax25Links ax25_links(ax25_tx_pool, [](uint8_t slot, const ax25_frame &frame, bool tracked, uint32_t lifetime) {
	static constexpr void (*callbacks[])(bool, uint32_t) = {
		ax25_link_completed<0>, ax25_link_completed<1>, ax25_link_completed<2>, ax25_link_completed<3>,
		ax25_link_completed<4>, ax25_link_completed<5>, ax25_link_completed<6>, ax25_link_completed<7>,
	};
	uint8_t bytes[MAX_PACKET_PAYLOAD];
	size_t length;
	return ax25_encode(&frame, bytes, sizeof(bytes), &length) == AX25_OK &&
		companion_mesh.queueAx25Link(bytes, length, tracked ? callbacks[slot] : nullptr, lifetime, slot);
}, [](uint8_t slot, bool queuedOnly) { return companion_mesh.cancelAx25LinkTx(queuedOnly, slot); }, ax25_airtime_held);

template<uint8_t Segment>
static void ax25_digi_completed(bool sent, uint32_t now);

namespace {
bool ax25_digi_intelligent;
extern Ax25Digis ax25_digi;
Ax25Digis ax25_digi(ax25_tx_pool, [](uint8_t segment, const ax25_frame &frame, bool tracked, uint32_t lifetime) {
	static constexpr void (*callbacks[])(bool, uint32_t) = {
		ax25_digi_completed<0>, ax25_digi_completed<1>, ax25_digi_completed<2>, ax25_digi_completed<3>,
		ax25_digi_completed<4>, ax25_digi_completed<5>, ax25_digi_completed<6>, ax25_digi_completed<7>,
		ax25_digi_completed<8>, ax25_digi_completed<9>, ax25_digi_completed<10>, ax25_digi_completed<11>,
		ax25_digi_completed<12>, ax25_digi_completed<13>, ax25_digi_completed<14>, ax25_digi_completed<15>,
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
		companion_mesh.queueAx25Link(bytes, length, done, lifetime, slot);
}, [](uint8_t segment, bool queuedOnly) {
	return companion_mesh.cancelAx25LinkTx(queuedOnly, AX25_LINK_CONTEXTS + segment);
}, [](uint8_t firstSegment) {
	companion_mesh.cancelAx25LinkTx(false, AX25_DIGI_REPLY_BASE + firstSegment);
	companion_mesh.cancelAx25LinkTx(false, AX25_DIGI_REPLY_BASE + firstSegment + 1);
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
	const char *call = companion_mesh.prefs.ax25_digi_call;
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
	return unsigned(packet_mgr.getFreeCount() * sizeof(mesh::Packet) / 32);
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
	return ax25_links.idle() && companion_mesh.ax25TxIdle();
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
	companion_mesh.setAx25LinkRx(ownsAx25 ? +[](const ax25_frame &frame) {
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
	companion_mesh.setAx25Monitor(wa8ded.monitorEnabled() ? +[](const ax25_frame &frame, bool transmitted) {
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
		if (!kiss_uart_ready || !kiss_uart.txIdle() || !ax25_link_idle()) {
			strcpy(reply, "Error: AX25 UART, link or transmit is busy");
			return true;
		}
		for (int pending = kiss_uart.available(); pending > 0; --pending) kiss_uart.read();
		ax25_kiss.resetInput();
		wa8ded.reset();
		companion_mesh.setAx25Monitor(nullptr);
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
			companion_mesh.setAx25DigiRx(intelligent ? receive_ax25_digi : nullptr);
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

#if ZEPHCORE_USB_STACK
static void ax25_uart_command(const char *command, char *reply)
{
	if (strcmp(command, "stats") == 0) {
		snprintf(reply, CLI_REPLY_SIZE, "AX25 sent=%u tx_airtime_ms=%u",
			 (unsigned)companion_mesh.getNumSentAx25(),
			 (unsigned)companion_mesh.getTotalAirTime());
		return;
	}
	const bool send = strncmp(command, "send ", 5) == 0;
	const char *source = send ? command + 5 : nullptr;
	const char *destination = source ? strchr(source, ' ') : nullptr;
	const char *text = destination ? strchr(destination + 1, ' ') : nullptr;
	ax25_frame ui = {};
	if (!text || text[1] == '\0' ||
	    !parse_ax25_address(source, destination, ui.addresses[1]) ||
	    !parse_ax25_address(destination + 1, text, ui.addresses[0])) {
		strcpy(reply, "Usage: ax25 send SOURCE[-SSID] DEST[-SSID] TEXT");
		return;
	}
	ui.addresses[0].address_flag = true; // UI command, C set on destination
	ui.address_count = 2;
	ui.control.type = AX25_UI;
	ui.pid[0] = 0xf0;
	ui.pid_length = 1;
	ui.information = reinterpret_cast<const uint8_t *>(text + 1);
	ui.information_length = strlen(text + 1);
	uint8_t frame[MAX_PACKET_PAYLOAD];
	size_t length;
	if (ax25_encode(&ui, frame, sizeof(frame), &length) != AX25_OK) {
		strcpy(reply, "Error: invalid AX25 address or information length");
	} else if (companion_mesh.queueAx25(frame, length)) {
		strcpy(reply, "OK - AX25 UI queued");
	} else {
		strcpy(reply, "Error: AX25 queue full or outside configured TX limits");
	}
}

/* A USB text-CLI line. The reply is framed like the repeater's serial CLI
 * ("\r\n  -> <reply>\r\n") so web serial consoles render it the same. */
static void companion_cli_run(const char *line)
{
	char reply[COMPANION_CLI_PREFIX_ROOM + CLI_REPLY_SIZE];
	if (strncmp(line, "ax25 send ", 10) == 0 || strcmp(line, "ax25 stats") == 0) {
		ax25_uart_command(line + 5, reply);
	} else {
		companion_mesh.handleCommand(line, 0, reply);
	}
	if (reply[0] != '\0') {
		zephcore_usb_companion_write_text("\r\n  -> ", 7);
		zephcore_usb_companion_write_text(reply, strlen(reply));
	}
	zephcore_usb_companion_write_text("\r\n", 2);
}

/* USB adapter callback (sysworkq): queue the line for companion_cli_run(). */
static void companion_cli_dispatch(const char *line)
{
	struct companion_cli_line c;
	strncpy(c.buf, line, sizeof(c.buf) - 1);
	c.buf[sizeof(c.buf) - 1] = '\0';
	if (k_msgq_put(&companion_cli_queue, &c, K_NO_WAIT) == 0) {
		k_event_post(&mesh_events, MESH_EVENT_BLE_RX);
	} else {
		zephcore_usb_companion_write_text("\r\n  -> busy\r\n", 13);
	}
}

#endif  /* ZEPHCORE_USB_STACK */

#endif

/* GPS on/off (persisted by the CMD_SET_CUSTOM_VAR handler) */
static void gps_enable_callback(bool enabled)
{
	LOG_INF("GPS %s", enabled ? "enabled" : "disabled");
	ui_set_gps_enabled(enabled);
}

/* A GPS state transition for the main thread (from the system work queue). */
static void gps_event_callback(void)
{
	k_event_post(&mesh_events, MESH_EVENT_GPS_ACTION);
}

static uint32_t rtc_now(void)
{
	return rtc_clock.getCurrentTime();
}

/* A validated fix (main thread, from gps_process_event()): set the clock and
 * the node position. */
static void gps_fix_callback(double lat, double lon, int64_t utc_time)
{
	if (utc_time > 0) {
		LOG_INF("GPS fix: RTC sync time=%lld", utc_time);
		rtc_clock.setCurrentTime((uint32_t)utc_time);
		time_sync_report(TIME_SYNC_GPS);
#ifdef ZEPHCORE_LORA
		/* Arm the time-sync drift envelope; activate a deferred v-contact. */
		companion_mesh.noteGPSTimeSync();
		companion_mesh.vcontactClockSynced();
#endif
	}

	sensors.node_lat = lat;
	sensors.node_lon = lon;

#ifdef ZEPHCORE_LORA
	/* RAM only, as upstream: GPS jitter would otherwise rewrite prefs on
	 * nearly every fix. It reaches flash with the next real settings save. */
	if (lat != companion_mesh.prefs.node_lat || lon != companion_mesh.prefs.node_lon) {
		companion_mesh.prefs.node_lat = lat;
		companion_mesh.prefs.node_lon = lon;
#ifdef CONFIG_ZEPHCORE_UI_EINK_STATUS
		ui_notify_nearby_position_changed();
#endif
		/* Zephyr LOG has no %f by default */
		int lat_deg = (int)lat;
		int lon_deg = (int)lon;
		int lat_frac = (int)((lat - lat_deg) * 1000000);
		int lon_frac = (int)((lon - lon_deg) * 1000000);
		if (lat_frac < 0) lat_frac = -lat_frac;
		if (lon_frac < 0) lon_frac = -lon_frac;
		LOG_INF("GPS fix: position updated lat=%d.%06d lon=%d.%06d",
			lat_deg, lat_frac, lon_deg, lon_frac);
	}

	{
		struct gps_position gpos;

		gps_get_position(&gpos);
		int32_t lat_udeg = (int32_t)(lat * 1000000.0);
		int32_t lon_udeg = (int32_t)(lon * 1000000.0);

		ui_set_gps_data(true, (uint8_t)gpos.satellites,
				lat_udeg, lon_udeg, gpos.altitude_mm);
	}
#else
	ARG_UNUSED(lat);
	ARG_UNUSED(lon);
#endif
}

#if IS_ENABLED(CONFIG_BT)
/* bt_ready callback — BLE stack is up, start advertising */
static void bt_ready(int err)
{
	if (err) {
		LOG_ERR("bt_enable failed: %d", err);
		return;
	}

	/* Advertises only if still enabled: the ble_disabled pref was applied
	 * before bt_enable() (disableBluetooth() is recorded until start). */
#ifdef ZEPHCORE_LORA
	zephcore_ble_start(companion_mesh.getDeviceName());
#else
	zephcore_ble_start(NULL);
#endif
}
#endif /* CONFIG_BT */

int main(void)
{
	zephyr_board.clearBootloaderMagic();

	/* USB up first so the host can enumerate; wait up to 1 s for the port to
	 * open (DTR), else the banner is buffered for a later attach. */
#if ZEPHCORE_USB_STACK && DT_HAS_COMPAT_STATUS_OKAY(zephyr_cdc_acm_uart) && \
	!IS_ENABLED(CONFIG_CDC_ACM_SERIAL_INITIALIZE_AT_BOOT) && \
	(IS_ENABLED(CONFIG_USB_CDC_ACM) || IS_ENABLED(CONFIG_USBD_CDC_ACM_CLASS))
	zephcore_usbd_init();
	zephcore_usbd_wait_dtr(1000);
#endif
	LOG_INF("=== " ZINKCORE_VERSION_DESCRIPTION " starting ===");

	/* Restart-reason notice for the v-contact (cause captured at POST_KERNEL by
	 * helpers/boot_info.c), queued once the mesh is up. A power-integrity
	 * breadcrumb; a debugger reset or a button wake is quiet. Size: "Restarted:"
	 * (10) + every label (238) + shutdown reason (29) + NUL. */
	char boot_cause_msg[280];
	boot_cause_msg[0] = '\0';
	{
		const uint32_t quiet = RESET_LOW_POWER_WAKE | RESET_DEBUG;

		if ((zephcore_boot_reset_cause_labelled() & ~quiet) != 0) {
			int n = snprintf(boot_cause_msg, sizeof(boot_cause_msg), "Restarted:");
			(void)zephcore_boot_reset_cause_str(boot_cause_msg + n,
							    sizeof(boot_cause_msg) - n, true);
		}
	}

	if (!ZephyrDataStore::mount()) {
		LOG_ERR("LittleFS mount failed");
	}
	data_store.begin();

	/* A low-battery shutdown with no app connected left its reason in flash
	 * (see companion_shutdown_hook); the hardware cause cannot tell. */
	{
		uint8_t sdr = zephcore_shutdown_reason();
		if (sdr == ZC_SHUTDOWN_LOW_VOLTAGE) {
			size_t l = strlen(boot_cause_msg);
			snprintf(boot_cause_msg + l, sizeof(boot_cause_msg) - l,
				 "%sLast shutdown: low battery",
				 l ? " | " : "");
		}
	}

	/* Before bt_enable(): a first boot may have to erase the BLE bond store. */
	data_store.adoptVolume();

	sensors.begin();
#ifdef ZEPHCORE_LORA
	zephyr_board.captureBootVoltage();
#endif

	/* Wall-clock time from a battery-backed RTC, if one answers on I2C. */
	{
		uint32_t rtc_epoch;
		if (zephcore_rtc_restore(&rtc_epoch)) {
			rtc_clock.seedCurrentTime(rtc_epoch);
		}
	}

	/* Buttons, buzzer, display; without a display UI, put any OLED to sleep. */
	ui_init();
#if IS_ENABLED(CONFIG_ZEPHCORE_UI_DESIGN_JOYSTICK)
	joystick_ui_hooks_register(&joystick_ui_task, joystick_signal_refresh, joystick_signal_tx);
#endif
#if !IS_ENABLED(CONFIG_ZEPHCORE_UI_DISPLAY)
	oled_sleep();
#endif

	if (gps_is_available()) {
		LOG_INF("GPS available");
		gps_set_enable_callback(gps_enable_callback);
		gps_set_fix_callback(gps_fix_callback);
		gps_set_event_callback(gps_event_callback);
		gps_set_clock_source(rtc_now);
	}

	if (env_sensors_available()) {
		LOG_INF("Environment sensors available");
	}

#ifdef ZEPHCORE_LORA
	/* Defaults from initNodePrefs() only: a field defaulted here instead is
	 * missed by its other callers, and a missing default reads back as 0 on
	 * upgrade (that zeroed probe_interval and cad_auto once). The one override
	 * lets a board's Kconfig GPS duty win over the 300 s companion figure. */
	initNodePrefs(&companion_mesh.prefs);
	companion_mesh.prefs.gps_interval = CONFIG_ZEPHCORE_GPS_POLL_INTERVAL_SEC; /* 0 = always on */

	data_store.loadPrefs(companion_mesh.prefs);
#if IS_ENABLED(CONFIG_ZEPHCORE_UI_DESIGN_BUTTON) && IS_ENABLED(CONFIG_ZEPHCORE_UI_DISPLAY)
	ui_set_screen_off_secs(companion_mesh.prefs.screen_off_secs);
#endif
	/* A repeat flag stored on a non-off-grid frequency is dropped. */
	if (mesh::offgridNormalize(companion_mesh.prefs)) {
		LOG_WRN("offgrid mode dropped: not on an off-grid frequency");
		data_store.savePrefs(companion_mesh.prefs);
	}
	/* ESP32 light sleep: `powersaving off` holds a sleep lock. No-op elsewhere. */
	zc_pm_set_powersaving(companion_mesh.prefs.powersaving_enabled != 0);
	/* Until the first fix, the position is the configured one. */
	sensors.node_lat = companion_mesh.prefs.node_lat;
	sensors.node_lon = companion_mesh.prefs.node_lon;

	/* Saved BLE PIN (0 = Kconfig default) */
#if IS_ENABLED(CONFIG_BT)
	if (companion_mesh.prefs.ble_pin >= 100000 && companion_mesh.prefs.ble_pin <= 999999) {
		zephcore_ble_set_passkey(companion_mesh.prefs.ble_pin);
		LOG_INF("BLE passkey loaded from prefs: %06u", companion_mesh.prefs.ble_pin);
	}
#endif

	/* The radio reads its preset through this from Radio::begin() on. */
	lora_radio.setPrefs(&companion_mesh.prefs);

	data_store.loadContacts(&companion_mesh);
	data_store.loadChannels(&companion_mesh);

	/* First boot: the Public channel */
	if (companion_mesh.getNumChannels() == 0) {
		// "izOH6cXN6mrJ5e26oRXNcg==" decoded
		static const uint8_t public_psk[16] = {
			0x8b, 0x33, 0x87, 0xe9, 0xc5, 0xcd, 0xea, 0x6a,
			0xc9, 0xe5, 0xed, 0xba, 0xa1, 0x15, 0xcd, 0x72
		};
		companion_mesh.addChannel("Public", public_psk, 16);
		data_store.saveChannels(&companion_mesh);
		LOG_INF("Added default Public channel");
	}

	/* First boot generates the identity (ZephyrRNG::generateFirstBootIdentity). */
	mesh::LocalIdentity self_identity;
	if (!data_store.loadMainIdentity(self_identity)) {
		mesh::ZephyrRNG::generateFirstBootIdentity(self_identity);
		data_store.saveMainIdentity(self_identity);
	}
	companion_mesh.self_id = self_identity;

	/* Default node name: the first 4 bytes of the public key. */
	if (companion_mesh.prefs.node_name[0] == '\0') {
		snprintf(companion_mesh.prefs.node_name, sizeof(companion_mesh.prefs.node_name),
			 "%02X%02X%02X%02X",
			 self_identity.pub_key[0], self_identity.pub_key[1],
			 self_identity.pub_key[2], self_identity.pub_key[3]);
	}

	companion_mesh.setBatteryCallback(get_battery_mv);
	companion_mesh.setBoard(&zephyr_board);
	ui_set_battery_provider(get_battery_mv, []() { return zephyr_board.getBattPercent(); });
	companion_mesh.setRadioReconfigureCallback(radio_reconfigure);
	companion_mesh.setPinChangeCallback([](uint32_t new_pin) {
#if IS_ENABLED(CONFIG_BT)
		zephcore_ble_set_passkey(new_pin);
#else
		ARG_UNUSED(new_pin);
#endif
	});
	companion_mesh.setCLICallback(companion_cli_exec);
	companion_mesh_ptr = &companion_mesh;

	lora_radio.setRxCallback(lora_rx_callback, nullptr);
	lora_radio.setTxDoneCallback(lora_tx_done_callback, nullptr);
	companion_mesh.setTxQueuedCallback(tx_queued_callback, nullptr);

	companion_mesh.begin();

	/* After begin(), which derives the v-contact key. */
	if (boot_cause_msg[0] != '\0') {
		companion_mesh.vcontactNotify(boot_cause_msg);
	}

	/* Mounting orientation, as early as prefs allow (the splash may show
	 * upright first). A panel that cannot rotate stays native. */
	zephcore_input_set_flipped(companion_mesh.prefs.input_rotate != 0);
#if IS_ENABLED(CONFIG_ZEPHCORE_UI_DISPLAY)
	if (companion_mesh.prefs.display_rotate) {
		mc_display_set_rotated(true);
	}
#endif

	ui_set_node_name(companion_mesh.prefs.node_name);
	ui_push_radio_state(lora_radio);
	ui_set_battery(zephyr_board.getBattMilliVolts(), zephyr_board.getBattPercent());
	ui_set_gps_available(gps_is_available());
	ui_set_gps_enabled(companion_mesh.prefs.gps_enabled != 0);
	ui_set_ble_enabled(companion_mesh.prefs.ble_disabled != 1);  /* BLE starts advertising at boot */

	ui_set_offgrid_mode(companion_mesh.isOffgridActive());
	LOG_INF("offgrid mode: %s (from prefs)",
		companion_mesh.isOffgridActive() ? "on" : "off");

	ui_set_message_alert_dm_only(companion_mesh.prefs.message_alert_dm_only != 0);

	/* buzzer_init() starts quiet, so the saved mode is always applied. */
#if IS_ENABLED(CONFIG_ZEPHCORE_UI_BUZZER)
	{
		uint8_t bmode = zephcore_buzzer_mode_from_prefs(companion_mesh.prefs.buzzer_quiet);
		zephcore_buzzer_set_mode(bmode, false);
		ui_set_buzzer_mode(bmode);
		LOG_INF("buzzer: mode=%u (from prefs)", bmode);
	}
	ui_play_startup_chime();
#endif

	/* Straight to the LED gate: it also governs the TX LED and exists in every
	 * build, UI or not. */
	bool leds_off = companion_mesh.prefs.leds_disabled != 0;
	zephcore_leds_set_disabled(leds_off);
	zephcore_leds_set_radio_mode(companion_mesh.prefs.leds_radio_mode);
	zephcore_leds_set_hb_mode(companion_mesh.prefs.leds_hb_mode);
	zephcore_led_set_brightness_pct(companion_mesh.prefs.led_brightness);
	ui_set_heartbeat_led(!leds_off);
	LOG_INF("LEDs: %s (from prefs)", leds_off ? "disabled" : "enabled");

	/* The GPS is powered at boot: match its power to prefs, then start the
	 * state machine if enabled. */
	if (gps_is_available()) {
#ifdef CONFIG_ZEPHCORE_GPS_GUARD
		/* No reference on a companion: its lat/lon follows the GPS. */
		gps_guard_set_enabled(companion_mesh.prefs.gps_guard != 0);
		if (companion_mesh.prefs.gps_fence >= 0) {
			gps_guard_set_fence((uint32_t)companion_mesh.prefs.gps_fence);
		}
#endif
		if (companion_mesh.prefs.gps_first_fix >= 0) {
			gps_set_first_fix_timeout_sec((uint32_t)companion_mesh.prefs.gps_first_fix);
		}
		gps_set_poll_interval_sec(companion_mesh.prefs.gps_interval);
		gps_set_standby_max_sec(companion_mesh.prefs.gps_standby_max);
		gps_ensure_power_state(companion_mesh.prefs.gps_enabled);

		if (companion_mesh.prefs.gps_enabled) {
			LOG_INF("GPS: Restoring enabled state from prefs");
			gps_enable(true);
		}
	}

	/* Apply RX boost and duty cycle from prefs */
	lora_radio.setRxBoost(companion_mesh.prefs.rx_boost != 0);
	lora_radio.setFemRxEnable(companion_mesh.prefs.fem_rxgain != 0);
	lora_radio.enableRxDutyCycle(companion_mesh.prefs.rx_duty_cycle != 0);
	lora_radio.setCadParams(companion_mesh.prefs.cad_auto != 0,
				companion_mesh.prefs.cad_offset,
				companion_mesh.prefs.probe_interval,
				companion_mesh.prefs.cad_busycap,
				companion_mesh.prefs.cad_base);
	/* Persist the (offset, base) in force if setCadParams() re-anchored it
	 * across a base-table change, so the next upgrade has an anchor too. */
	if (companion_mesh.prefs.cad_base != lora_radio.cadBasePeak() ||
	    companion_mesh.prefs.cad_offset != lora_radio.getCadOffset()) {
		companion_mesh.prefs.cad_offset = lora_radio.getCadOffset();
		companion_mesh.prefs.cad_base = lora_radio.cadBasePeak();
		data_store.savePrefs(companion_mesh.prefs);
	}

	/* LR2021 side detectors (multi-SF RX). A set rejected for the current
	 * SF/BW leaves them off; other radios report them unsupported. */
	{
		uint8_t n = 0;
		while (n < EXTRA_SF_MAX && companion_mesh.prefs.extra_sf[n] != 0) n++;
		if (n > 0 && !lora_radio.configSideDetectors(companion_mesh.prefs.extra_sf, n)) {
			LOG_WRN("extra.sf %u SFs rejected for current SF/BW — side detectors off", n);
		}
	}
	ui_push_radio_state(lora_radio);  /* side detectors changed the runtime state */

	/* ADC multiplier override (0 = devicetree default) */
	zephyr_board.setAdcMultiplier(companion_mesh.prefs.adc_multiplier);

	k_event_init(&mesh_events);

#if IS_ENABLED(CONFIG_ZEPHCORE_AX25_KISS_BLE)
#if IS_ENABLED(CONFIG_ZEPHCORE_WA8DED)
	kiss_uart_ready = kiss_uart.begin(DEVICE_DT_GET(AX25_KISS_UART), link_on_rx, link_on_rx);
#else
	kiss_uart_ready = kiss_uart.begin(DEVICE_DT_GET(AX25_KISS_UART), link_on_rx, nullptr);
#endif
	if (!kiss_uart_ready) LOG_ERR("AX.25 KISS UART could not start");
	ble_ax25_kiss.start(link_on_rx);
	companion_mesh.setAx25RxCallback([](const uint8_t *frame, size_t length) {
		if (kiss_uart_ready) ax25_kiss.onPacket(frame, length);
		ble_ax25_kiss.onPacket(frame, length);
	});
#elif ZEPHCORE_KISS_ACTIVE
#if IS_ENABLED(CONFIG_ZEPHCORE_AX25_KISS)
	if (kiss_uart.begin(DEVICE_DT_GET(AX25_KISS_UART), link_on_rx, nullptr)) {
#elif IS_ENABLED(CONFIG_ZEPHCORE_AX25_KISS_TCP)
	if (ax25_kiss.start(CONFIG_ZEPHCORE_AX25_KISS_TCP_PORT, link_on_rx)) {
#endif
		companion_mesh.setAx25RxCallback([](const uint8_t *frame, size_t length) {
			ax25_kiss.onPacket(frame, length);
		});
	} else {
		LOG_ERR("AX.25 KISS transport could not start");
	}
#endif

	ui_mesh_actions_init(&mesh_events, MESH_EVENT_UI_ACTION,
			     &companion_mesh, &data_store,
			     &lora_radio, &zephyr_board, &rtc_clock);

#if IS_ENABLED(CONFIG_ZEPHCORE_UI_DESIGN_JOYSTICK)
	joystick_ui_task.begin(&companion_mesh, &rtc_clock, &companion_mesh.prefs);
#endif
#endif

	/* Register every transport this build has, as upstream's main.cpp does. */
#if IS_ENABLED(CONFIG_BT)
#ifdef ZEPHCORE_LORA
	zephcore_ble_init(&ble_cbs, companion_mesh.prefs.ble_short_name);
#else
	zephcore_ble_init(&ble_cbs, "");
#endif
	interface_manager.addInterface(InterfaceType::Bluetooth, &ble_interface);
#endif
#if ZEPHCORE_USB_STACK
	zephcore_usb_companion_init(&link_cbs);
	/* The text CLI starts when the first byte is not '<'. */
	zephcore_usb_companion_set_cli_line_cb(companion_cli_dispatch);
	interface_manager.addInterface(InterfaceType::USB, &usb_interface);
#endif
#if IS_ENABLED(CONFIG_ZEPHCORE_TRANSPORT_TCP)
	tcp_companion_init(&link_cbs);
	interface_manager.addInterface(InterfaceType::WiFi, &tcp_interface);
#endif

	/* Enables every interface; the ble_disabled pref then turns BLE back off
	 * before the stack starts advertising. */
#ifdef ZEPHCORE_LORA
	companion_mesh.startInterface(companion_serial);
	if (companion_mesh.prefs.ble_disabled) {
		interface_manager.disableBluetooth();
	}
#else
	companion_serial.enable();
#endif

#if IS_ENABLED(CONFIG_ZEPHCORE_TRANSPORT_TCP)
	tcp_companion_start(CONFIG_ZEPHCORE_TCP_PORT);
#endif
#if IS_ENABLED(CONFIG_ZEPHCORE_COMPANION_WIFI) && defined(ZEPHCORE_LORA)
	companion_wifi_start(companion_mesh.prefs);
#endif
#if IS_ENABLED(CONFIG_ZEPHCORE_BLE_OTA)
	ble_ota_init();  /* before bt_enable(): SMP service out of the boot GATT table */
#endif
#if IS_ENABLED(CONFIG_BT)
	if (bt_enable(bt_ready) != 0) {
		LOG_ERR("bt_enable failed");
	}
#endif

	/* The main thread becomes the mesh event loop (see MESH_EVENT_*). */
#ifdef ZEPHCORE_LORA
	mesh_event_loop();  /* Never returns */
#else
	for (;;) {
		k_sleep(K_FOREVER);
	}
#endif

	return 0;
}
