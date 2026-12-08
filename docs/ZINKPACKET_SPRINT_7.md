# ZInkPacket Sprint 7 – KISS über BLE

Das Heltec-V3-BLE-Profil stellt AX.25-KISS als eigenen GATT-Dienst
auf derselben authentifizierten BLE-Verbindung wie MeshCore-NUS bereit.
USB-UART bleibt bei 115200 Baud und 8N1 ein KISS-Port. UART und BLE
verwenden je einen KISS-Decoder und denselben AX.25-Codec sowie die
gemeinsame LoRa-Sendewarteschlange mit CAD und Airtime-Abrechnung.
Ein gültiger AX.25-Funkempfang geht an UART und den abonnierten
BLE-KISS-Client.

| Attribut | UUID | Verwendung |
| --- | --- | --- |
| Dienst | `670a10fa-ca81-4c7b-aaf3-8e50150fc5a5` | Nach dem Verbinden per GATT entdecken |
| RX | `475c74dc-210f-4066-8db5-21980342ad3b` | Write Request mit Antwort |
| TX | `a67b7a21-846c-4251-8321-c1d2dcc35ee4` | Notifications über den CCC-Deskriptor abonnieren |

Die MeshCore-Ankündigung und die NUS-UUIDs bleiben gleich. Ein zentraler
BLE-Client kann beide Dienste gleichzeitig abonnieren. Beim Wechsel der
GATT-Tabelle verwendet die Firmware die vorhandene Service-Changed-Logik.
Nach einem Reconnect abonniert der Client die Notifications erneut.
Restdaten aus der alten BLE-Verbindung werden verworfen. Bereits an den
Funk-Dispatcher übergebene Aufträge bleiben in dessen Warteschlange.

RX und TX transportieren einen KISS-Bytestrom. Der Client kann den Frame
mit Write Requests zu je höchstens 20 Byte schicken und setzt die
TX-Notifications bis zum nächsten FEND wieder zusammen. KISS arbeitet
mit Port 0 Data und AX.25 ohne FCS, wie in [Sprint 4](ZINKPACKET_SPRINT_4.md)
beschrieben. Der BLE-Empfangspuffer fasst 512 Byte. Passt ein
Schreibvorgang nicht hinein, antwortet der Server mit ATT
Insufficient Resources, ohne einen Teil des Schreibvorgangs zu übernehmen.
Für die Ausgabe hält der Adapter einen vollständigen KISS-Frame vor.
Die Notifications laufen über die Zephyr-System-Workqueue.

`get kiss.ble.stats` über MeshCore zeigt die BLE-KISS-Zähler.
`get kiss.stats` zeigt im BLE-Profil weiterhin die UART-KISS-Zähler.
`tx_sent` zählt alle über den gemeinsamen AX.25-Pfad gesendeten Frames.

## Heltec V3 bauen

Das [Build-Kommando aus Sprint 4](ZINKPACKET_SPRINT_4.md#heltec-v3-bauen)
aktiviert den Dienst über `ax25_kiss.conf`. Das WLAN-Profil wird weiterhin
als eigenes Image gebaut.

## Abnahme auf zwei Heltec V3 am 8. Dezember 2026

Python mit Bleak 3.0.2 und PySerial nutzte die Geräte an USB-Port 4 und 8.
Beide GATT-Dienste wurden pro Gerät über dieselbe BLE-Verbindung
abonniert. Die Prüfungen liefen mit Diagnose- und Release-Images.
Die LoRa-Strecke lief über die angeschlossenen Antennen auf
869,525 MHz bei 62,5 kHz Bandbreite, SF8, CR 4/8 und −9 dBm eingestellter
Sendeleistung. [Bundesnetzagentur Vfg. 91/2025, Tabelle 3](https://www.bundesnetzagentur.de/DE/Fachthemen/Telekommunikation/Frequenzen/Allgemeinzuteilungen/_DL/vfg91_2025.pdf?__blob=publicationFile&v=3#page=17)

| Prüfung | Beobachtung |
| --- | --- |
| BLE-KISS und UART | Je ein AX.25-UI-Frame pro Richtung über BLE gesendet. Ein weiterer Frame kam über UART ins Gerät. Alle drei Frames kamen bytegenau über BLE und UART am jeweils anderen Gerät an. Jeder Frame brauchte vier BLE-Notifications und enthielt die maskierten KISS-Steuerbytes. |
| MeshCore parallel zu KISS | Die Geräteabfrage über NUS funktionierte zwischen zwei KISS-Schreibvorgängen. Ein MeshCore-Paket pro Richtung kam bytegenau über NUS an, ohne Ausgabe an den KISS-Ports. Beide Geräte meldeten Companion-Protokoll 14 und 120 Kontakte. |
| Reconnect | Trennung mitten in einer KISS-Escape-Sequenz. Der alte Rest löste nach dem erneuten Abonnieren keine AX.25-Sendung aus. Komplette neue Frames wurden anschließend übertragen. |
| Eingabeprüfung und Funkzugang | Ein AX.25-Frame mit zu kurzem Adressfeld wurde abgewiesen. CAD meldete drei freie Sendegelegenheiten auf USB-Port 4 und zwei auf USB-Port 8, ohne erzwungenen Sendestart. |

Die Sendeleistung beider Geräte wurde auf die ursprünglichen Werte
zurückgestellt und zurückgelesen. Das signierte WLAN-Applikationsimage
ist bytegleich mit Sprint 6 und wurde nach der Abnahme wieder auf USB-Port 8
gespielt. USB-Port 4 behält das Sprint-7-BLE-Release.

## RAM

Der BLE-Release belegt 290.112 von 380.672 Byte statischem DRAM.
Gegenüber dem zuvor eingesetzten BLE-Image sind das 1.400 Byte mehr.
90.560 Byte bleiben in dieser Linker-Region frei.

| Spitzenwert im Diagnose-Build unter Testlast | Belegt | Reserviert |
| --- | ---: | ---: |
| Systemheap | 29.932 B | mindestens 44.804 B |
| Main-Stack | 2.996 B | 6.144 B |
| Stack der System-Workqueue | 1.076 B | 4.096 B |
| Stack der BLE-RX-Workqueue | 1.588 B | 4.096 B |

Die Laufzeitwerte wurden auf beiden Geräten mit `CONFIG_ZEPHCORE_MEM_STATS=y`
über NUS ausgelesen. Heap und Stacks liegen innerhalb der statisch
reservierten Bereiche. Der ThinkNode-M1-Companion wurde ebenfalls gebaut.
Die 272 Host-Tests bestanden unter ASan/UBSan bei deaktiviertem LeakSanitizer.
