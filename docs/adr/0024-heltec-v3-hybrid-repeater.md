# 0024. Heltec V3 Hybrid uses the repeater composition root

The hybrid image runs MeshCore repeating, MQTT observation and AX.25 on a Heltec V3 with a single
SX1262 and internal SRAM. It selects the existing repeater role and uses the existing dispatcher
for CAD, queues and airtime. The two MQTT workers consume independently bounded copies of the
observer messages. This keeps broker timeouts outside the radio and UART processing path.

The CP2102 starts in CLI mode and gives the UART to a single binary host after an explicit command.
A reboot restores the CLI. The hybrid image omits SoC light sleep because UART0 must remain
available for host input. It also omits SoftAP/HTTP OTA and keeps the existing MCUboot flash
layout. AX.25 has four local links, four intelligent relay pairs and a pool of 24 entries.
This sizing applies to the separate hybrid image.

The hybrid repeater exposes the same MQTT and Wi-Fi configuration commands on USB-UART
and to authenticated MeshCore administrators. Both paths use the same settings handler.
Password reads return only whether a value is configured.
