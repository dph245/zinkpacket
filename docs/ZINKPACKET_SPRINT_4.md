# ZInkPacket Sprint 4 – AX.25 über KISS

Im KISS-Build ist der USB-UART des Heltec V3 dem binären KISS-Port
zugeordnet. MeshCore nutzt die vorhandene Companion-Schnittstelle über
BLE. Die KISS-Anwendung verwendet denselben AX.25-Codec, dieselbe
Sendewarteschlange und denselben LoRa-Dispatcher wie Sprint 3.

## Protokoll und Bedienung

Der USB-UART läuft mit 115200 Baud und 8N1. Der Host sendet und empfängt
KISS-Datenframes für Port 0 mit Typbyte `00`. FEND und FESC
werden im Datenfeld maskiert. Die AX.25-Daten auf der seriellen Seite
enthalten Adressen, Control, bei Bedarf PID und Information. Die FCS
gehört zum Funkpaket. Beim Senden ergänzt sie der Codec. Beim Empfang
prüft der Dispatcher sie und gibt den Frame ohne FCS an KISS aus.
[KISS-Spezifikation von Chepponis und Karn](https://www.ka9q.net/papers/kiss.html)

Der gemeinsame Sendepool nimmt bis zu 182 AX.25-Bytes ohne FCS an.
KISS gibt empfangene AX.25-Frames bis 253 Byte ohne FCS aus.
Der Codec unterstützt die in [Sprint 2](ZINKPACKET_SPRINT_2.md)
aufgeführten Frametype-Varianten. Andere KISS-Ports und Steuerbefehle
werden ignoriert. CAD und die gemeinsame SRD-Sendepause gelten
entsprechend [Sprint 3](ZINKPACKET_SPRINT_3.md). Wenn im UART-TX-Puffer
kein Platz für einen vollständigen Frame ist, wird der Frame im Ganzen
verworfen. Der lokale Companion-Befehl `get kiss.stats` über BLE zeigt
angenommene, abgewiesene und bestätigte Sendungen sowie weitergereichte
und verworfene Empfangsframes.

Die Anwendung und MCUboot geben auf diesem UART keine Konsole aus.
Nach einem Reset kann der ESP32-S3-ROM-Bootloader seine Startmeldung
vor der Initialisierung von KISS ausgeben. Ein Client kann den Port nach
dem Boot öffnen oder bis zum ersten FEND synchronisieren.
Die vorhandene UART-Textbedienung bleibt über das separate
[Sprint-3-Profil](ZINKPACKET_SPRINT_3.md#heltec-v3-mit-uart-und-ble) verfügbar.

## Heltec V3 bauen

Aus dem West-Workspace mit dem Anwendungsverzeichnis `zephcore`:

```bash
west build --pristine --sysbuild -b heltec_wifi_lora32_v3/esp32s3/procpu zephcore -- \
  '-DEXTRA_CONF_FILE=boards/esp32/heltec_wifi_lora32_v3/ax25_kiss.conf;boards/common/no_wifi_companion.conf' \
  "-Dmcuboot_EXTRA_CONF_FILE=$PWD/zephcore/sysbuild/mcuboot.conf;$PWD/zephcore/sysbuild/mcuboot-quiet.conf"
```

Das Heltec-Profil verwendet UART und BLE. Für die Erstinstallation
das zusammengeführte Image mit leiser MCUboot-Konfiguration verwenden.
App-Updates genügen, wenn dieser Bootloader bereits installiert ist.

## Abnahme auf zwei Heltec V3 am 8. Dezember 2026

Auf beiden Geräten lief das zusammengeführte KISS/BLE-Image mit SHA-256
`53667ef644b2908591201dbb8a74fdebce485545f1af45e77cb9c897b4a4ca6a`.
Der Python-Client verwendete PySerial für KISS und Bleak für die
MeshCore-Companion-Verbindungen. Geprüft wurde über die angeschlossenen
868-MHz-Antennen auf 869,525 MHz bei 62,5 kHz, SF8, CR 4/8 und
−9 dBm eingestellter Sendeleistung. Die ursprünglichen
Leistungseinstellungen wurden anschließend wiederhergestellt und
zurückgelesen. [Bundesnetzagentur Vfg. 91/2025, Tabelle 3](https://www.bundesnetzagentur.de/DE/Fachthemen/Telekommunikation/Frequenzen/Allgemeinzuteilungen/_DL/vfg91_2025.pdf?__blob=publicationFile&v=3#page=17)

| Prüfung | Beobachtung |
| --- | --- |
| KISS und AX.25 | 3/3 bytegenau in beiden Richtungen, mit `C0`, `DB`, `00` und `FF` in den Prüfdaten. Zwei UI-Frames, davon einer mit Via, und ein AX.25-TEST-Frame. |
| MeshCore parallel über BLE | Je ein direkter MeshCore-Frame pro Richtung, bytegenau bestätigt. Beide Geräte meldeten Companion-Protokoll 14 und 120 Kontakte. |
| UART-Trennung | Beim Reset erschienen Startmeldungen des ESP32-S3-ROMs. Nach der Initialisierung enthielt der UART während der Messung ausschließlich die erwarteten KISS-Frames. |
| Ungültige Eingaben | Text, ungeeigneter Port und Steuerbefehl, ungültiges Escape, Überlänge und eine ungültige AX.25-Adresse lösten keine Aussendung und kein UART-Echo aus. |
| Gemeinsamer TX-Pfad | Fünf erfolgreiche CAD-Prüfungen für drei AX.25- und zwei MeshCore-Sendungen. Die KISS-Bridge verwarf keinen gültigen Empfang wegen eines vollen UART-Puffers. |

272 Host-Tests bestanden regulär und mit ASan/UBSan bei deaktiviertem
LeakSanitizer. Der Heltec-KISS/BLE-Companion und der ThinkNode-M1-Companion
wurden gebaut. Das Heltec-KISS-Profil belegte 288.712 von 380.672 Byte
statischem DRAM. Beide Heltecs bleiben auf Sprint 4.
