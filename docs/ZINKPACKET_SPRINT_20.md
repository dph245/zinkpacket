# ZInkPacket Sprint 20 – XPacket nach dem Connect

## Ursache

XPacket 1.81b8 sendet nach der WA8DED-Linkmeldung `CONNECTED` automatisch
`O` mit dem für die Gegenstation eingestellten MAXFRAME. Im geprüften
Profil war das `O2`. Der Befehl fehlte in `Wa8dedHost::handlePacket()`.
Der Handler antwortete deshalb auf dem richtigen Kanal mit Code 2 und
`INVALID COMMAND`, obwohl die AX.25-Verbindung bereits aufgebaut war.
[XPacket `XPLIB1.PAS`](https://github.com/DeltaLima/Xpacket/blob/77d78cd8587302956aaa46f9a5ae7fe1031ad16a/XPLIB1.PAS#L1487)

Die historische Hostmode-Anleitung führt `O` als kanalbezogenen Befehl.
Der Befehlsreferenz von TheFirmware 2.6 zufolge gibt `O` die Obergrenze
für ausstehende I-Frames an und akzeptiert Werte von 1 bis 7.
[WICEN WA8DED Host Mode User’s Guide](https://www.vic.wicen.org.au/?page_id=578) · [TheFirmware 2.6, Befehl `O`](https://ralfzimmermann.de/tf26_2.html)

ZInkPacket akzeptiert diese Obergrenze mit WA8DED-Code 0. Die AX.25-
Implementierung hält weiterhin höchstens einen ausstehenden I-Frame
pro Link. Eine Abfrage `O` ohne Argument meldet mit Code 1 das wirksame
Fenster `1`. Ungültige Werte liefern Code 2. Ein neues AX.25-Fenster
oder zusätzlicher Speicher ist dafür nicht nötig.

## Serieller Vergleich

DOSBox 0.74-3 verband XPacket über sein COM1-Nullmodem mit einem lokalen
Byte-Adapter am physischen UART von USB 4. Der Adapter schrieb alle
übertragenen Blöcke beider Richtungen als Hexdump mit UTC-Zeit und
monotoner Nanosekundenmarke. Die Aufzeichnung umfasst den Startdialog,
die binäre Sitzung und das Verlassen des Hostmode. Die folgende Tabelle
zeigt daraus zusammengesetzte WA8DED-Frames. Die Zeiten sind in MEZ
und beziehen sich auf das erste Byte des protokollierten Blocks.

| Stand | Zeit MEZ | Richtung | WA8DED-Frame | Bedeutung |
| --- | --- | --- | --- | --- |
| `4567a8f` | 08:11:02.518039 | XPacket → TNC | `01 01 00 47` | `G` auf Kanal 1 |
| `4567a8f` | 08:11:02.521403 | TNC → XPacket | `01 03 28 31 29 20 43 4F 4E 4E 45 43 54 45 44 20 74 6F 20 5A 50 31 30 42 2D 32 00` | `(1) CONNECTED to ZP10B-2` |
| `4567a8f` | 08:11:02.584519 | XPacket → TNC | `01 01 01 4F 32` | `O2` auf Kanal 1 |
| `4567a8f` | 08:11:02.587850 | TNC → XPacket | `01 02 49 4E 56 41 4C 49 44 20 43 4F 4D 4D 41 4E 44 00` | `INVALID COMMAND` |
| Sprint 20 | 08:12:07.359702 | TNC → XPacket | `01 03 28 31 29 20 43 4F 4E 4E 45 43 54 45 44 20 74 6F 20 5A 50 31 30 42 2D 32 00` | `(1) CONNECTED to ZP10B-2` |
| Sprint 20 | 08:12:07.426109 | XPacket → TNC | `01 01 01 4F 32` | `O2` auf Kanal 1 |
| Sprint 20 | 08:12:07.429187 | TNC → XPacket | `01 00` | Erfolg auf Kanal 1 |

Der Mitschnitt enthält weitere Fehlerantworten zu `U` im Start- und
Beendigungsdialog sowie zu absichtlich ungültigen Ctrl-A-Befehlen zur
seriellen Resynchronisierung. Sie lassen sich anhand der zugehörigen
Anfragen vom `O2` direkt nach `CONNECTED` unterscheiden.
[WICEN WA8DED Host Mode User’s Guide, Appendix](https://www.vic.wicen.org.au/?page_id=578)

## Testaufbau

Drei Heltec V3 mit BLE-Companion, UART mit 115200 Baud und 8N1.
XPacket auf USB 4 nutzte die Hostmode-Kanäle 1 und 2. USB 8 war die
Gegenstation. USB 5 diente in den VIA-Läufen als Digipeater und im
Mehrkanallauf als zweite Gegenstation. Beide Gegenstationen wurden
über die lokale BLE-CLI gesteuert. Testprofil waren 869,525 MHz,
62,5 kHz Bandbreite, SF8, CR 4/8 und −9 dBm eingestellte Leistung.
Für die Versuche galt das gemeinsame TX-Band von 869,4 bis
869,65 MHz mit 90 Promille Airtime.

| Image | SHA-256 |
| --- | --- |
| Ausgangsstand Sprint 19, `4567a8f` | `54dee453850a318b85ccfe5a6c25fd65a3016cce11819674392da6c041d4cb94` |
| Sprint-20-Korrektur | `580e3408ff884d05d97af971634e9ec54dfd93b44cf7cd657de82c4bba7f8696` |
| `XPACKET.EXE` 1.81b8 | `8968f2aa0bae484eb883d0110512c4c369a3b38b93a7f390ca34b2fcd076dd1f` |

## XPacket-Funkprüfung

| Strecke | Kanal | Beobachtung |
| --- | ---: | --- |
| Direkt zu `ZP10B-2` | 1 | `O2` → `01 00`, Nutzdaten in beide Richtungen bytegenau, `DISCONNECTED`. |
| Transparent über `ZP20R-7` | 1 | VIA im seriellen `C`-Befehl, kein segmentiertes Link-Paar am Relais, `O2` → `01 00`, Nutzdaten in beide Richtungen bytegenau, `DISCONNECTED`. |
| Intelligent über `ZP20R-7` | 1 | Beide Relais-Segmente `up`, `O2` → `01 00`, Nutzdaten in beide Richtungen bytegenau, `DISCONNECTED`. |
| Zwei direkte Links gleichzeitig zu `ZP10B-2` und `ZP20B-3` | 1, 2 | `O2` → `01 00` bzw. `02 00`. Kanal 2 übertrug in beide Richtungen und wurde geschlossen. Kanal 1 blieb verbunden, übertrug danach bytegenau in beide Richtungen und wurde getrennt. |

Die [vollständigen UART-Mitschnitte](benchmarks/zinkpacket-sprint-20-uart.tar.gz)
enthalten den Referenzlauf und alle vier korrigierten Läufe. Jede
Zeile enthält UTC-Zeit, monotonen Nanosekundenwert, Richtung und die
Hexbytes eines unveränderten Blocks. Die Auswertung setzte über
Blockgrenzen hinweg 1.989 WA8DED-Anfrage-Antwort-Paare zusammen.
Alle fünf `O2` der korrigierten Läufe erhielten Code 0 auf ihrem
jeweiligen Kanal.

Nach den Läufen wurden die ursprünglichen TX-Band-Einstellungen
zurückgelesen und bestätigt. Die gesicherten App-Images wurden auf
alle drei Heltec zurückgespielt und per Schreibprüfsumme verifiziert.

## Hosttests und Builds

Der neue Regressionstest `UNIT-WA8DED-010` scheiterte am bisherigen
`O2`-Verhalten. Er prüft die exakten Bytes nach `CONNECTED` auf zwei
Kanälen, die Rückfrage `O`, die Ablehnung ungültiger Werte und die
weiterhin getrennten Sendepuffer für jeweils einen I-Frame.
323 von 323 Hosttests bestanden regulär und unter ASan/UBSan bei
deaktivierter Lecksuche.

Die Firmware-Builds Heltec V3 BLE und ThinkNode M1 Companion waren
erfolgreich. Beim Heltec blieben der statische DRAM bei 299.384 Byte
und der Linker-Flash bei 654.660 Byte. Der separat ausgewiesene IROM
stieg von 433.984 auf 434.000 Byte. Beim M1 blieben Linker-Flash
und RAM bei 508.824 und 226.400 Byte.
