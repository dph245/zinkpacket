# ZInkPacket Sprint 8 – AX.25-Verbindungsaufbau

Der eigene Link-Layer führt eine direkte Modulo-8-Verbindung und verarbeitet
SABM, UA, DISC und DM. Lokale SABM- und DISC-Kommandos setzen P. Antworten
übernehmen P als F. C-Bits, Zieladresse und SSID bestimmen die Zuordnung.
Bei einer belegten Verbindung erhält ein anderer Absender auf SABM ein DM.
Die Datenübertragung über I- und S-Frames ist in [Sprint 9](ZINKPACKET_SPRINT_9.md)
beschrieben. [AX.25 2.2, Abschnitt 6.3](https://files.tapr.org/tech_docs/AX25/AX25.2.2.pdf#page=46)

## Bedienen

Die bestehenden Heltec-Builds für [BLE mit UART-KISS](ZINKPACKET_SPRINT_7.md)
und [WLAN mit TCP-KISS](ZINKPACKET_SPRINT_6.md) enthalten den Link-Layer.
Auf den beiden Geräten im lokalen Companion-CLI unterschiedliche
AX.25-Adressen setzen. Die folgenden Adressen sind Beispiele.

```text
set ax25.local ZPS8A-1
```

Auf dem zweiten Gerät `set ax25.local ZPS8B-2` eingeben. Danach am ersten
Gerät den Aufbau, die Statusabfrage und nach dem Aufbau den Abbau auslösen.

```text
ax25 connect ZPS8B-2
get ax25.link
ax25 disconnect
get ax25.link
```

Im Firmware-Modus besitzt der Link-Layer den AX.25-Empfang und der
Dispatcher weist AX.25-Sendeaufträge über die KISS-Ports ab. MeshCore
bleibt bedienbar. `set ax25.local off` gibt AX.25 wieder an die transparenten
KISS-Ports. Der Wechsel setzt eine geschlossene Firmware-Verbindung und
leere AX.25-Sendewarteschlangen voraus. Beim Boot ist KISS aktiv.

Die vorhandene Funkwarteschlange, CAD und Airtime-Abrechnung gelten für
Anfragen und Antworten. T1 läuft 10 Sekunden ab Verarbeitung des
bestätigten Sendeabschlusses des konkreten SABM oder DISC. Wartezeit in
der Queue und CAD-Blockade laufen außerhalb von T1. N2 erlaubt zwei
Wiederholungen, also höchstens drei abgeschlossene Sendeversuche.
Ein endgültig gescheiterter Funkversand wird als `tx-failed` gemeldet.

## Abnahme auf zwei Heltec V3 am 8. Dezember 2026

Auf USB-Port 4 und 8 lief für die Abnahme dasselbe signierte BLE-Release
mit SHA-256 `2c5f69adb5523e64438f6814b1b37ca434f3cc2e01c9fc0b44d15c4b90ee874f`. Der Test
verwendete die lokale Companion-CLI über Bleak und kontrollierte
AX.25-Bytes zusätzlich über KISS an BLE und UART. Funkparameter waren
869,525 MHz, 62,5 kHz Bandbreite, SF8, CR 4/8 und −9 dBm eingestellte
Sendeleistung. [Bundesnetzagentur Vfg. 91/2025, Tabelle 3](https://www.bundesnetzagentur.de/DE/Fachthemen/Telekommunikation/Frequenzen/Allgemeinzuteilungen/_DL/vfg91_2025.pdf?__blob=publicationFile&v=3#page=17)

| Prüfung | Beobachtung |
|---|---|
| Nativer Verbindungsaufbau | Beide Geräte meldeten `up` nach SABM/UA im ersten Versuch. Ein zweiter Aufbau und der Wechsel zu KISS wurden bei aktiver Verbindung abgewiesen. |
| MeshCore parallel | Je ein MeshCore-RAW-Paket pro Richtung kam bytegenau an, während der AX.25-Link aktiv war. |
| Nativer Abbau und KISS-Trennung | Beide Geräte meldeten `down` nach DISC/UA im ersten Versuch. KISS bekam die nativen Kontrollframes nicht. Ein über KISS eingereichter DISC wurde im Firmware-Modus abgewiesen. |
| Referenz-Gegenstelle über KISS | Die unabhängig kodierten Control-Bytes `53` (DISC P=1), `2f` (SABM P=0) und erneut `53` ergaben `1f` (DM F=1), `63` (UA F=0) und `73` (UA F=1). Adressen, C-Bits und Kontrollfelder stimmten auf BLE und UART bytegenau. |
| T1 und N2 auf der Funkstrecke | Während der vom vorigen MeshCore-Sendestart ausgelösten Funkpause stand SABM mit null Versuchen und inaktivem T1 in der Queue. Die stumme KISS-Gegenstelle empfing danach genau drei SABM. Der Sender meldete `timeout` und `down`. |

Die CAD-Statistik verzeichnete 10 freie Sendegelegenheiten am ersten und
6 am zweiten Gerät. Die Firmware meldete keinen erzwungenen Sendestart.
Die ursprüngliche Sendeleistung wurde auf beiden Geräten zurückgestellt
und zurückgelesen. USB-Port 4 behält das geprüfte BLE-Release. Auf
USB-Port 8 wurde das bisherige WLAN-Applikationsimage wiederhergestellt.

## Builds und Host-Tests

| Companion-Build | Statischer DRAM bzw. RAM | Änderung zu Sprint 7 | Linker-Flash | Änderung |
|---|---:|---:|---:|---:|
| Heltec V3 BLE | 290.368 B | +256 B | 652.932 B | +448 B |
| Heltec V3 WLAN | 340.736 B | +272 B | 880.500 B | +448 B |
| ThinkNode M1 | 226.272 B | 0 B | 506.792 B | +200 B |

277 Host-Tests bestanden regulär und unter ASan/UBSan bei deaktivierter Lecksuche.
Die neuen Fälle prüfen C- und P/F-Bits, fremde SSIDs, doppelte und
gekreuzte Aufrufe, einen verspäteten Final während einer wartenden
Wiederholung, T1 über einen 32-Bit-Zeitüberlauf, N2 für SABM und DISC
sowie die exklusive Zustellung und den konkreten TX-Abschluss im Dispatcher.
