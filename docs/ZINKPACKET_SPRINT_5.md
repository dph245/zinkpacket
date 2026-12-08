# ZInkPacket Sprint 5 – KISS über TCP

Der Heltec V3 verwendet getrennte Companion-Profile für WLAN und BLE.
Beide verwenden denselben AX.25-Codec, dieselbe KISS-Verarbeitung und
den gemeinsamen LoRa-Sendepfad. Das WLAN-Profil hält zwei getrennte
TCP-Verbindungen offen.

| Profil | MeshCore Companion | AX.25 KISS |
| --- | --- | --- |
| WLAN | TCP 5000 | TCP 8001 |
| BLE | BLE NUS | USB-UART mit 115200 Baud, 8N1 |

Der KISS-Port spricht KISS Port 0 Data mit demselben Drahtformat wie
der serielle Port aus [Sprint 4](ZINKPACKET_SPRINT_4.md). Der Client
sendet den AX.25-Frame ohne FCS. Die AX.25-FCS im LoRa-Nutzdatenfeld wird
für den Funk ergänzt und vor der Ausgabe geprüft. Die gemeinsamen CAD- und
Airtime-Regeln aus [Sprint 3](ZINKPACKET_SPRINT_3.md) gelten für beide
Profile. KISS und MeshCore verwenden im WLAN-Profil unverschlüsselte
TCP-Verbindungen ohne Transportauthentifizierung.

Der TCP-KISS-Listener bedient einen Client zugleich. Ein
Verbindungswechsel leert die Transportpuffer und setzt den Decoder
zurück. Bereits in die gemeinsame Funkwarteschlange übernommene
Frames bleiben dort. Ein langsamer KISS-Client blockiert den
MeshCore-Dispatcher nicht. Bei fehlendem Platz im KISS-Ausgabepuffer
wird der Empfangsframe im Ganzen verworfen. `get kiss.stats` ist über
den jeweiligen MeshCore-Companion erreichbar.

## Builds

Im West-Workspace mit dem Anwendungsverzeichnis `zephcore` das
WLAN-Profil bauen. Die vorhandene UART-Text-CLI bleibt in diesem
Profil für die WLAN-Konfiguration verfügbar.

```bash
west build --pristine --sysbuild -b heltec_wifi_lora32_v3/esp32s3/procpu -d build-wlan zephcore -- \
  '-DEXTRA_CONF_FILE=boards/esp32/heltec_wifi_lora32_v3/ax25_kiss_tcp.conf;boards/common/serial_companion.conf'
```

WLAN wie beim bestehenden MeshCore-Companion über die UART-CLI mit
`set wifi.ssid`, `set wifi.pwd`, `set wifi.enabled 1` und `reboot`
einrichten. `get wifi.ip` zeigt nach der Verbindung die Adresse
beider TCP-Dienste. Ein alternativer KISS-Port kann über
`CONFIG_ZEPHCORE_AX25_KISS_TCP_PORT` gesetzt werden. Die Ports für
KISS und MeshCore müssen verschieden sein.

Seit [Sprint 6](ZINKPACKET_SPRINT_6.md) bindet das WLAN-Profil die
UART-Konsole automatisch ein. Die zweite Konfigurationsdatei im
obigen Sprint-5-Buildaufruf kann entfallen.

Das BLE-Profil wird wie in [Sprint 4](ZINKPACKET_SPRINT_4.md#heltec-v3-bauen)
gebaut. Der Standard-Companion-Build für Heltec V3 verwendet WLAN.
Für KISS über TCP und die serielle WLAN-Einrichtung das explizite
WLAN-Profil oben wählen.

## Abnahme auf zwei Heltec V3 am 8. Dezember 2026

Der Heltec an USB-Port 8 nutzte WLAN über einen temporären
WPA2-Hotspot am Host. Der zweite Heltec an USB-Port 4 nutzte
das BLE-Profil mit KISS über UART. Die Funkstrecke lief in Deutschland
mit angeschlossenen Antennen auf 869,525 MHz bei 62,5 kHz, SF8,
CR 4/8 und −9 dBm eingestellter Leistung. [Bundesnetzagentur Vfg. 91/2025, Tabelle 3](https://www.bundesnetzagentur.de/DE/Fachthemen/Telekommunikation/Frequenzen/Allgemeinzuteilungen/_DL/vfg91_2025.pdf?__blob=publicationFile&v=3#page=17)

| Prüfung | Beobachtung |
| --- | --- |
| KISS TCP 8001 ↔ UART | Je ein AX.25-UI-Frame pro Richtung bytegenau empfangen, darunter ein Frame mit Via. Beide enthielten maskierte KISS-Steuerbytes. |
| MeshCore TCP 5000 ↔ BLE | Je ein direkter MeshCore-Frame pro Richtung bytegenau empfangen. Beide Companions meldeten Protokoll 14 und 120 Kontakte. |
| Parallele Verbindungen | Beide WLAN-Ports waren gleichzeitig verbunden. Beim KISS-Reconnect wurde eine unvollständige Escape-Sequenz verworfen. Die Companion-Verbindung blieb bestehen. |
| Profiltrennung | Der WLAN-Heltec hatte Bluetooth auskompiliert und kündigte sich im BLE-Scan nicht an. Im BLE-Build sind WLAN und Netzwerkstack auskompiliert. |

Der Test wurde mit Diagnose- und Release-Images durchgeführt. Beide
Heltecs bleiben auf ihren Release-Profilen. Nach dem Test wurden die
ursprüngliche Sendeleistung und WLAN-Konfiguration wiederhergestellt.
Der temporäre Hotspot wurde entfernt.

Beim Aufbau des Paralleltests wurde das Zephyr-Limit für registrierte
Netzwerkverbindungen von vier auf zehn erhöht. Damit bleiben Plätze
für die beiden Listener, aktive Clients, DHCP und ablaufende TCP-Sessions.
Bei der ersten TCP-KISS-Rückrichtung zeigte der Neustartdatensatz einen
CPU-Fehler im KISS-Thread. Die verwendete Zephyr-Konfiguration kopiert
bei `ring_buf_get(..., nullptr, ...)` trotzdem in die Zieladresse,
solange `CONFIG_RING_BUFFER` deaktiviert ist. Der Worker übergibt jetzt
einen zusammenhängenden Abschnitt an den Socket und konsumiert nur die
von TCP übernommenen Bytes über `ring_buf_consume`.

## RAM

| Messung | WLAN | BLE |
| --- | ---: | ---: |
| Statischer Linker-DRAM im Release-Build | 340.464 von 380.672 B | 288.712 von 380.672 B |
| Freier Platz in dieser Region | 40.208 B | 91.960 B |
| Gemessene Systemheap-Spitze im Diagnose-Build | 34.164 von 73.384 B | 29.932 von 44.808 B |
| Gemessene Main-Stack-Spitze im Diagnose-Build | 3.444 von 6.144 B | 2.788 von 6.144 B |

Der KISS-TCP-Thread nutzte im Lauf 1.492 von 3.072 B Stack. Die
Laufzeitwerte wurden mit `CONFIG_ZEPHCORE_MEM_STATS=y` nach dem
Funkverkehr bei offenen TCP-Verbindungen abgerufen. Heap und reservierte
Stacks sind bereits Teil der Linker-Belegung. Die 272 Host-Tests
bestanden regulär und unter ASan/UBSan bei deaktiviertem LeakSanitizer.
Zusätzlich wurden der ThinkNode-M1-Companion gebaut und die Konfiguration
des UART/BLE-Profils aus Sprint 3 geprüft.
