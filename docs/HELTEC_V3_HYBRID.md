# ZInkPacket Hybrid für Heltec WiFi LoRa 32 V3

Das Profil `0.2.6-zinkcore+hybrid` verbindet MeshCore-Repeater, MQTT-Beobachtung und AX.25 auf dem SX1262. MeshCore und AX.25 nutzen dieselben LoRa-Parameter, dieselbe Sendewarteschlange sowie dieselbe CAD- und Airtime-Regelung. Die Baugruppen arbeiten im Funkwechselbetrieb. Das Radio kann zu einem Zeitpunkt einen Empfang, CAD oder eine Aussendung bearbeiten.

## Flashen und Betrieb

Das Release-Paket enthält ein 8-MB-ESP32-S3-Image mit MCUboot bei `0x0` und der Anwendung bei `0x10000`. Die Anwendung trägt einen MCUboot-Integritätshash. Die Bootkette nutzt das bestehende MCUboot-Profil des Projekts.

Vor dem Wechsel von einem Companion die MeshCore-Identität exportieren. Der Wechsel auf das Server-Speicherlayout kann LittleFS beim ersten Start formatieren. Der Flash-Befehl schreibt nur das gemergte Bootloader- und Anwendungsimage.

```sh
python3 -m esptool --chip esp32s3 --port /dev/ttyUSB0 write-flash \
  0x0 zinkpacket-0.2.6-heltec-v3-hybrid-merged.bin
```

## Erstkonfiguration über USB-UART

1. Nach dem Flashen den CP2102-Port im Terminal öffnen. Unter Linux lässt er sich über `/dev/serial/by-id/` oder `/dev/serial/by-path/` finden. **115200 Baud, 8N1, keine Flusssteuerung**, Zeilenende CR oder LF. `ver` prüft die Verbindung und zeigt `+hybrid` in der Version. Befehle einzeln senden und die jeweilige Antwort abwarten. Die Firmware gibt getippte Zeichen nicht zurück. Für Zugangsdaten und private Schlüssel das lokale Echo und die Terminalaufzeichnung ausschalten.
2. `get public.key` zeigt die beim ersten Start erzeugte MeshCore-Identität. Mit `set name <Knotenname>` und `password <Admin-Passwort>` den Knoten einrichten. Der bestehende `password`-Befehl zeigt das Admin-Passwort in der Antwort an. Wer eine bestehende Identität übernimmt, kann sie mit `set prv.key <128 Hexzeichen>` importieren. Nach `reboot` muss `get public.key` den erwarteten öffentlichen Schlüssel zeigen.
3. `set radio <MHz>,<kHz>,<SF>,<CR>` und `set tx <dBm>` setzen die Funkparameter. Bei Bedarf `set radio.txband <untere_Hz> <obere_Hz> <Promille>` setzen. Nach `reboot` mit `get radio`, `get tx` und `get radio.txband` kontrollieren. `set repeat off` schaltet die MeshCore-Weiterleitung ab. Das Repeater-Profil kann nach dem Start einen Advert aussenden. Für vollständig passiven MeshCore-Empfang steht das Observer-Profil bereit.
4. WLAN und beide MQTT-Slots wie unten einrichten. Funkprofil, importierter Schlüssel und MQTT-Konfiguration können mit demselben `reboot` übernommen werden. Nach `OK - rebooting` das Startbanner `=== ZInkCore Hybrid Repeater ===` abwarten. `get mqtt.status` zeigt den Verbindungszustand für WLAN und beide Broker. Erst danach den UART an KISS oder WA8DED übergeben.

## MQTT

Beide Slots sind initial aus. Ein WLAN versorgt beide Slots. Die Hybrid-CLI verwendet `wifi.*`, `mqtt1.*` und `mqtt2.*`. Die Befehle `uplink.*` gehören zum Standard-Repeater mit einem Broker. Die folgenden Befehle funktionieren über USB-UART und nach einem Admin-Login auch über MeshCore Remote Admin. Der Fernzugriff bleibt während der UART-Nutzung durch KISS oder WA8DED verfügbar. Konfiguration und Zugangsdaten liegen in den Repeater-Einstellungen auf LittleFS und werden nach `reboot` übernommen. Abfragen von WLAN- und Brokerpasswörtern liefern `(set)` oder `(empty)`. Die [CLI-Referenz](CLI_commands.md#heltec-v3-hybrid-repeater) listet alle Lese- und Schreibbefehle.

```text
set wifi.ssid <SSID>
set wifi.pwd <WLAN-Passwort>
set mqtt1.server <Hostname-oder-IPv4>
set mqtt1.port 8883
set mqtt1.iata DUS
set mqtt1.tls on
set mqtt1.username <Benutzer>
set mqtt1.password <Passwort>
set mqtt1.preset custom
set mqtt2.server <Zweiter-Hostname-oder-IPv4>
set mqtt2.port 8883
set mqtt2.iata CGN
set mqtt2.tls on
set mqtt2.username <Benutzer>
set mqtt2.password <Passwort>
set mqtt2.preset custom
reboot
get mqtt.status
```

`preset none` deaktiviert den jeweiligen Slot, seine Einstellungen bleiben gespeichert. Die IATA-Kennung besteht aus drei Großbuchstaben. `set mqttN.raw on` aktiviert zusätzlich den RAW-Strom dieses Slots. Ein leerer Wert löscht Benutzer oder Passwort. Für TCP ohne TLS sind `tls off` und in der Regel Port 1883 einzustellen. TLS nutzt die Verschlüsselung des bestehenden ZephCore-Uplinks mit deaktivierter Serverzertifikatsprüfung. Das Profil unterstützt eigene Broker mit MQTT über TCP oder TLS und optionaler Benutzer/Passwort-Anmeldung. WebSockets, JWT-Anmeldung und die öffentlichen Gessaman-Broker-Presets gehören nicht zum Profil.

| Topic | Inhalt |
| --- | --- |
| `meshcore/{IATA}/{PUBLIC_KEY}/packets` | Empfangene, dekodierbare MeshCore-Pakete mit vollständigem Funk-Frame in `raw`, SNR, RSSI und Hash. |
| `meshcore/{IATA}/{PUBLIC_KEY}/status` | Retained Online-Status mit Funkdaten, Zählern und `repeat`. Retained Offline-Last-Will bei Verbindungsverlust. |
| `meshcore/{IATA}/{PUBLIC_KEY}/raw` | Optionaler Empfangsdatenstrom mit denselben Funkbytes in `data`. |

Alle drei Ströme werden mit QoS 0 gesendet. Jeder Slot hat einen eigenen MQTT-Client und eine Warteschlange für drei Nachrichten. Ein Ausfall blockiert keinen anderen Slot. Wiederverbindungen haben einen eigenen exponentiellen Backoff von 5 bis 300 Sekunden je Slot. Nur verbundene Slots nehmen neue Nachrichten an. `get mqtt.status` zeigt WLAN, Broker-Verbindungen, Queue-Verwerfungen und ausstehende Neustarts. OnAir kann die Standardtopics für Pakete und Status abonnieren. MQTT empfängt keine Funk- oder Steuerbefehle.

Funktionale Referenz ist MeshCore-Gessaman `2cd3241288b90f2b5a0a93c187aa7a0759b4e1ea`. Ausgewertet wurden `MQTT_IMPLEMENTATION.md` sowie die Implementierung der Topic- und Payload-Erzeugung. Verwendet werden die MQTT- und JSON-Bausteine von ZephCore. Es wurde kein Gessaman-Code übernommen. [Gessaman MQTT-Referenz](https://github.com/agessaman/MeshCore/blob/2cd3241288b90f2b5a0a93c187aa7a0759b4e1ea/MQTT_IMPLEMENTATION.md)

## AX.25

`set ax25.digi CALL[-SSID]` aktiviert Digipeating für die eigene Via-Adresse. `set ax25.digi off` schaltet es ab. Transparentes Digipeating ist die Voreinstellung. `set ax25.digi.mode intelligent` aktiviert segmentierte Modulo-8-Verbindungen. Digipeater-Adresse und Modus werden gespeichert. Das Profil bietet bis zu vier segmentierte Paare, vier lokale WA8DED-Kanäle und einen gemeinsamen AX.25-TX-Pool mit 24 Einträgen. Der Digi-Betrieb läuft auch bei aktiver Konfigurations-CLI.

Für den Hostbetrieb `set ax25.uart kiss` oder `set ax25.uart wa8ded` wählen. Danach `start ax25` senden und `OK - AX25 host active` abwarten. Das Terminal schließen und den AX.25-Host mit demselben Port verbinden. WLAN, MQTT und beide Funkprotokolle laufen während der UART-Übergabe weiter. MeshCore-Remote-Admin bleibt auch im Hostmodus nutzbar.

**Lokal zurück zur CLI.** Hostprogramm schließen, am Heltec **RST** drücken oder die Versorgung kurz trennen. Den BOOT-/PRG-Taster beim Einschalten loslassen. Den CP2102-Port wieder im Terminal öffnen und `ver` senden. Nach jedem Reset gehört der UART der CLI. Die Übergabe und die Auswahl des Hostprotokolls gelten bis zum Reset. MeshCore-, Funk-, WLAN- und Broker-Einstellungen bleiben im Flash erhalten. Die Rückkehr funktioniert auch bei ausgefallenem WLAN und ohne MeshCore-Gegenstelle.

- **KISS** verwendet Port 0 und Datenrahmen. `ax25.local` muss für die Übergabe an KISS auf `off` stehen. Der Host verwaltet die lokalen AX.25-Verbindungen.
- **WA8DED** nimmt nach der Übergabe `JHOST1` entgegen. Der Host setzt seine lokale AX.25-Adresse mit `I`. Alternativ lässt sich vor der Übergabe `set ax25.local CALL[-SSID]` setzen.

## Build und Abnahme

```sh
west build -b heltec_wifi_lora32_v3/esp32s3/procpu zephcore --sysbuild --pristine -- \
  '-DEXTRA_CONF_FILE=boards/common/repeater.conf;boards/common/repeater_uplink.conf;boards/esp32/heltec_wifi_lora32_v3/hybrid_repeater.conf' \
  "-Dmcuboot_EXTRA_CONF_FILE=$PWD/zephcore/sysbuild/mcuboot.conf;$PWD/zephcore/sysbuild/mcuboot-quiet.conf"
```

Für die Abnahme der Erstkonfiguration ein Testgerät mit bekanntem Ausgangsstand verwenden. Mit `python3 -m esptool --chip esp32s3 --port <Port> erase-flash` vollständig löschen und anschließend nur das gemergte Release-Image bei `0x0` schreiben. Beim ersten Start `ver`, den erzeugten öffentlichen Schlüssel und die inaktiven Broker abfragen. Die Einstellungen ausschließlich per CLI eingeben und nach dem Neustart zurücklesen. Anschließend beide Hostmodi aufrufen und nach jedem Übergang mit einem Hardware-Reset zur CLI zurückkehren. Die Wiederkehr bei abgeschaltetem Test-WLAN kontrollieren.

Für die Hardwareabnahme unter definierten Funkparametern beide Broker verbinden, einen Broker trennen und die durchgehende Lieferung am zweiten prüfen. Gleichzeitig MeshCore-Floods und AX.25-Folgen für beide Digi-Modi einspeisen. KISS und WA8DED in getrennten Durchläufen prüfen. CAD, TX-Reihenfolge, AX.25-Wiederholungen und gemeinsame Airtime anhand der Funkaufzeichnung vergleichen. Für Stack- und Kernel-Heap-Wasserstände einen Diagnosebuild mit `CONFIG_ZEPHCORE_MEM_STATS=y` verwenden. Die LittleFS- und Funkparameter vor der Abnahme aus dem tatsächlichen Gerät auslesen.

## Paket zur Erstkonfiguration vom 9. Dezember 2026

Firmware-Quellstand `c79088df5222ce5d7bb6cf6a899e440ef4b55ac2`. Die im Paket enthaltene `source.patch` ergänzt die Dokumentation zu diesem Stand. Der Pristine-Sysbuild für `heltec_wifi_lora32_v3/esp32s3/procpu` mit Zephyr `add26c03d61f469481fefca6256da82a3aff831a` und Zephyr SDK 1.0.1 lieferte das bytegleiche Hybrid-Image mit SHA-256 `6759ff41d21624189c5617fda53ecc5a8f1e13e65b4db7826a3205eab87a3d20`. ESP-Boot-Hash und MCUboot-App-Hash wurden geprüft. Die Anwendung im Paket liegt ab `0x10000`. Jeweils 361 Hosttests bestanden regulär und unter ASan/UBSan mit deaktivierter Lecksuche.

Am Heltec V3 wurden alle 8 MiB vollständig gelöscht und vor dem Flashen gegen `0xff` verifiziert. Beim ersten Start mit dem Release-Image antwortete die CLI über den CP2102, erzeugte eine MeshCore-Identität und meldete beide Broker als deaktiviert. Identitätsimport, Knotenname, Funkparameter, WLAN und beide Broker wurden über diese CLI eingerichtet und nach `reboot` zurückgelesen. Nach der KISS-Übergabe antwortete der UART nicht mehr auf `ver`. Im WA8DED-Modus beantwortete das Gerät einen Host-Poll mit `00 00`. Nach beiden Übergaben stellte ein Hardware-Reset bei ausgeschaltetem WLAN die CLI wieder her. Die Abnahme des Rückwegs lief ohne MeshCore-Gegenstelle.

Beide lokalen Testbroker erhielten den MQTT-Status mit dem importierten öffentlichen Schlüssel. Slot 1 nutzte TLS, Slot 2 MQTT über TCP. In einem separaten Lauf mit TLS für beide Slots war nur die Verbindung zu Slot 1 nachweisbar. Die Ursache blieb offen.

## Build und frühere Funkabnahme vom 9. Dezember 2026

Quellbasis des früheren Pakets `b2fa1b6c2905e23103627d972d9fd092234ee379` plus dessen `source.patch`. Zephyr `add26c03d61f469481fefca6256da82a3aff831a`, Zephyr SDK 1.0.1. OnAir `dc3a5eb10148600b6fa1bb66f28544b8068247d4` verarbeitete beide Paket- und Statuspfade im lokalen Ingest-Test. Das gemergte Image umfasst 1.022.348 Byte. ESP-Boot-Hash und MCUboot-App-Hash wurden geprüft. Das App-Image ist bei `0x10000` bytegleich enthalten.

| Heltec-V3-Linkerbericht | Flash | Internes DRAM |
| --- | ---: | ---: |
| Repeater mit einem MQTT-Uplink am Basisstand | 965.204 B | 363.848 B |
| ZInkPacket Hybrid | 956.644 B | 377.768 B von 380.672 B |
| Delta | −8.560 B | +13.920 B |

361 Hosttests bestanden regulär und mit ASan/UBSan bei deaktivierter Lecksuche. Acht gezielte ASan/UBSan-Fälle mit den Hybrid-Kapazitäten bestanden zusätzlich, einschließlich gemeinsamem Airtime-Limit, vier Relaispaaren, Pool-Druck und Persistenz. Die vorhandenen Heltec-V3-Profile für BLE/KISS, WLAN/KISS-TCP, Repeater-Uplink und Observer sowie der ThinkNode M1 Companion bauten erfolgreich.

Die Funkprobe nutzte drei echte Heltec V3 mit 869,525 MHz, 62,5 kHz, SF8, CR 4/8, −9 dBm eingestellter Leistung und 90 Promille TX-Limit im Band 869,4–869,65 MHz. Der unabhängige Empfänger sah den weitergeleiteten MeshCore-Flood mit einem Hop. Beide TLS-Broker meldeten die gleichen ursprünglichen Funkbytes. Beim Abbruch von Slot 1 lieferte Slot 2 den nächsten Funkempfang durchgehend. Slot 1 verband sich danach wieder. Im transparenten Betrieb wurde der UI-Frame mit gesetztem VIA-H-Bit empfangen. Intelligent wurden beide Segmente aufgebaut und ein I-Frame bytegleich zugestellt. KISS lief auf beiden Endpunkten. Nach Übergabe an WA8DED quittierte das Relais einen Hostmode-Poll mit `00 00`.


Im separaten Diagnosebuild liefen zwei TLS-1.2-Sitzungen mit P-256-Testzertifikaten während des intelligenten Digipeatings. Der Diagnosebuild belegte 378.448 B Linker-DRAM. Im selben Funkdurchlauf stieg der gemeinsame Zähler von 3 auf 6 CAD-Clear-Sendungen und die kumulierte TX-Airtime von 2 auf 4 ganze Sekunden.

| Messung am Relais | Spitze im Diagnose-Funklauf | Vorhandener Speicher |
| --- | ---: | ---: |
| Systemheap | 44.756 B | 57.004 B vom Allokator am Messpunkt gemeldet |
| mbedTLS-Heap | 26.364 B Nutzlast | 72.000 B reserviert |
| MQTT-Thread-Stack je Slot | 2.692 B | 12.288 B |
| Hauptthread-Stack | 3.476 B | 8.192 B |

In der zusätzlichen Startmessung mit zwei TLS-Sitzungen lagen die Spitzen bei 47.148 B für den Systemheap und 26.584 B für mbedTLS. Heap-Nutzlast und freie Linker-Bytes sind verschiedene Messgrößen. Für Volllast und Dauerbetrieb liegen keine Messwerte vor.

Die lokalen Rohdaten liegen in `build-tests/hybrid/hardware/` unter `device.log`, `hardware-events.json` und `diagnostic-retry-device.log`. Release und Diagnosebuild sind getrennte Images.

Nach der Abnahme wurde der vollständige ursprüngliche 8-MB-Flash auf allen drei Heltecs zurückgespielt und vor dem Neustart per Digest verifiziert. Das temporäre Labor-WLAN wurde entfernt.
