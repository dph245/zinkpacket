/*
 * SPDX-License-Identifier: MIT
 * ZephCore - Repeater
 *
 * The repeater role's entry point: its mesh object, and the ServerRole that
 * hands it to the shared server code (server_main_common.cpp).
 */

#include "server_main_common.h"
#include <app/RepeaterMesh.h>

#ifdef ZEPHCORE_LORA
static RepeaterShared repeater_shared;
static StaticPoolPacketManager repeater_packets;
static RepeaterMesh repeater_mesh(zephyr_board, lora_radio, ms_clock, zephyr_rng, rtc_clock, mesh_tables,
				  repeater_shared, repeater_packets);
#endif

#if IS_ENABLED(CONFIG_ZEPHCORE_HYBRID_REPEATER)
#include <stdlib.h>
#include <app/Ax25Digi.h>
#include <app/Ax25Kiss.h>
#include <app/Ax25Link.h>
#include <app/Wa8dedHost.h>
#include <adapters/transport/ZephyrUartStream.h>
#include "mesh_events.h"

static ZephyrUartStream kiss_uart;
static Ax25Kiss ax25_kiss(kiss_uart, repeater_mesh);
static auto &ax25_mesh = repeater_mesh;
static const auto &ax25_packets = repeater_packets;
static const auto &ax25_prefs = *repeater_mesh.getNodePrefs();
static struct k_event *ax25_events;
static bool ax25_uart_started;
static RepeaterDataStore *hybrid_store;
static void ax25_timer_notify() { k_event_post(ax25_events, MESH_EVENT_AX25_TIMER); }
static bool ax25_uart_can_switch() { return !ax25_uart_started; }

#include "ax25_role.inc"

bool hybrid_start_ax25(const struct device *dev)
{
	if (!ax25_link_idle() || (!ax25_uart_wa8ded && ax25_links.enabled())) return false;
	if (!kiss_uart.begin(dev, [] { k_event_post(ax25_events, MESH_EVENT_AX25_UART); },
			     [] { k_event_post(ax25_events, MESH_EVENT_AX25_UART); })) {
		return false;
	}
	ax25_mesh.setAx25RxCallback([](const uint8_t *frame, size_t length) {
		ax25_kiss.onPacket(frame, length);
	});
	ax25_uart_started = true;
	return true;
}

static bool hybrid_ax25_cli(char *line, char *reply)
{
	while (*line == ' ') ++line;
	if (strlen(line) > 4 && line[2] == '|') line += 3;

	const bool was_intelligent = ax25_digi_intelligent;
	if (!ax25_link_cli(line, reply)) return false;
	if (was_intelligent != ax25_digi_intelligent) {
		auto &prefs = *repeater_mesh.getNodePrefs();
		prefs.ax25_digi_intelligent = ax25_digi_intelligent;
		if (!hybrid_store->savePrefs(prefs)) {
			prefs.ax25_digi_intelligent = was_intelligent;
			ax25_digi_intelligent = was_intelligent;
			ax25_mesh.setAx25DigiRx(was_intelligent ? receive_ax25_digi : nullptr);
			strcpy(reply, "Error: save failed");
		}
	}
	return true;
}

void hybrid_ax25_init(struct k_event *events)
{
	ax25_events = events;
}

void hybrid_ax25_event(uint32_t events)
{
	if (events & MESH_EVENT_AX25_TIMER) process_ax25_timer();
	if ((events & MESH_EVENT_AX25_UART) && ax25_uart_started) {
		if (!process_wa8ded()) ax25_kiss.poll();
	}
}
#endif

static const ServerRole repeater_role = {
#if IS_ENABLED(CONFIG_ZEPHCORE_HYBRID_REPEATER)
	.name = "Hybrid Repeater",
#else
	.name = "Repeater",
#endif
	.name_prefix = "Repeater",
#ifdef ZEPHCORE_LORA
	.mesh = &repeater_mesh,
	.callbacks = &repeater_mesh,
	.prefs = repeater_mesh.getNodePrefs(),
	.begin = [](RepeaterDataStore *store) {
		repeater_mesh.begin(store);
#if IS_ENABLED(CONFIG_ZEPHCORE_HYBRID_REPEATER)
		hybrid_store = store;
		ax25_digi_intelligent = ax25_prefs.ax25_digi_intelligent;
		ax25_mesh.setAx25DigiRx(ax25_digi_intelligent ? receive_ax25_digi : nullptr);
#endif
	},
	.loop = [] {
		repeater_mesh.loop();
#if IS_ENABLED(CONFIG_ZEPHCORE_HYBRID_REPEATER)
		if (ax25_uart_started) process_wa8ded_connect_text();
#endif
	},
	.handle_command = [](char *command, char *reply) {
#if IS_ENABLED(CONFIG_ZEPHCORE_HYBRID_REPEATER)
		if (hybrid_ax25_cli(command, reply)) return;
#endif
		repeater_mesh.handleCommand(0, command, reply);
	},
	.note_gps_time_sync = [] { repeater_mesh.noteGPSTimeSync(); },
#endif
};

int main(void)
{
	return server_main(repeater_role);
}
