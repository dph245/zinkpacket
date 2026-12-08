# ZInkPacket Sprint 18 – Airtime-Vergleich der Digipeater-Modi

Basis ist `23aa9a3`. Der Vergleich verwendet dieselbe
Companion-Firmware mit einem separaten Messaufsatz. Die
Verlustinjektion und zusätzlichen Zähler liegen im Messaufsatz.

## Ergebnis

Alle 20 Durchläufe stellten die Nutzlast bytegenau zu. Davon
wurden 18 bis zum Ende bestätigt.

| Fall | TX-Airtime transparent | TX-Airtime intelligent | Ersparnis |
| --- | ---: | ---: | ---: |
| Ohne Verlustinjektion | 5.706 ms | 5.706 ms | 0 % |
| I-Frame auf Segment 1 | 11.429 ms | 7.329 ms | 35,9 % |
| I-Frame auf Segment 2 | 12.232 ms | 7.329 ms | 40,1 % |
| RR auf Segment 1 | 7.346 ms | 6.526 ms | 11,2 % |
| Zwei I-Frames auf Segment 2 | 12.198 ms | 8.952 ms | 26,6 % |

Ohne Verlustinjektion dauerte der Aufbau bis zur Betriebsbereitschaft
im Mittel 7,0 s im transparenten und 8,9 s im intelligenten Modus.
Aufbau und Disconnect belegten bei beiden Modi je 1.640 ms Airtime
pro Lauf. Die Einsparung bei Verlusten entstand in der Datenphase
einschließlich ihres Funk-Nachlaufs.

## Messaufbau

| Gerät | Aufgabe | Rufzeichen |
| --- | --- | --- |
| Heltec V3 an USB 4 | Ursprung | `ZP10A-1` |
| Heltec V3 an USB 5 | Digipeater, Modus je Lauf gewählt | `ZP18R-7` |
| Heltec V3 an USB 8 | Ziel | `ZP10B-2` |

Alle Geräte behielten 869,525 MHz, 62,5 kHz, SF8, CR 4/8 und −9 dBm
eingestellte Leistung. Das gemeinsame Sendeband blieb 869,4 bis
869,65 MHz mit 90 Promille Airtime. Das Messskript liest diese
Einstellungen vor und nach den Läufen zurück.
[Bundesnetzagentur Vfg. 91/2025, Tabelle 3, Band 54](https://www.bundesnetzagentur.de/DE/Fachthemen/Telekommunikation/Frequenzen/Allgemeinzuteilungen/_DL/vfg91_2025.pdf?__blob=publicationFile&v=3#page=17)

Jeder Lauf baut einen frischen Modulo-8-Link über einen expliziten
VIA-Hop auf, sendet genau einen I-Frame mit denselben 48 binären
Nutzdatenbytes und baut den Link ab. Die Payload hat den SHA-256
`c6d9d5ff04db66731e681030a063ff3a69ff1ca9f92d8237d2e497cf3db842b8`.
Ursprung und Ziel werden über
die lokale Companion-CLI per BLE bedient. Zwischen den Phasen
liegen jeweils 4,5 s geplante Pause außerhalb der gemessenen
Phasenzeiten. Der Airtime-Kredit und die Sendepausenplanung laufen
über die Durchläufe hinweg weiter.

Zwei Messrunden enthalten jeden Fehlerfall einmal je Modus. In der
ersten Runde läuft Transparent vor Intelligent, in der zweiten
Runde umgekehrt. Der Empfangsfilter verwirft nach gültiger FCS und
passendem VIA-H-Bit genau die folgenden Frames.

| Verlustfall | Eingriff |
| --- | --- |
| Ohne Verlustinjektion | Kein Filter aktiv. |
| I-Frame auf Segment 1 | Erste unmarkierte I-Übertragung am Digipeater verwerfen. |
| I-Frame auf Segment 2 | Ersten markierten I-Frame am Ziel verwerfen. |
| RR auf Segment 1 | Erste markierte RR-Antwort mit N(R) = 1 am Ursprung verwerfen. |
| Zwei I-Frames auf Segment 2 | Die ersten beiden markierten I-Übertragungen am Ziel verwerfen. |

Der Zähler läuft bei erfolgreichem Sendeabschluss und erfasst die
LoRa-Airtime-Schätzung des Dispatchers. Eine absichtlich am Empfänger
verworfene Übertragung zählt zur Airtime ihres Senders. Die
Airtime-Werte beziehen sich auf die Testverbindung. Der gemeinsame
Airtime-Zähler der Geräte wurde zusätzlich abgefragt. Wiederholungen
sind weitere TX-Abschlüsse mit derselben I-Sequenznummer und Richtung
auf demselben Gerät. Eine erstmalige weitergeleitete Kopie zählt als
I-Frame des Digipeaters. Polls sind in den Steuerframes enthalten.

Die Aufbauzeit läuft vom lokalen Connect-Auftrag bis beide Endpunkte
und im intelligenten Modus beide Relais-Segmente aktiv sind. Die
Datenphase endet nach der letzten Quittung und leeren Sendepuffern.
Der Nutzdurchsatz teilt die am Ziel gelesenen Bytes durch die Zeit
vom Sendeauftrag bis zur ersten bytegenau bestätigten Zielausgabe.
Der Disconnect endet nach Abbau und Leeren der Funkwarteschlangen.
Die Zeiten stammen aus der monotonen Host-Uhr und enthalten
BLE-Abfragezeiten. Der Durchsatz beschreibt diese Ein-Frame-Last.

Die Tabellen verwenden Mittelwerte pro Lauf. **Zyklus B/s**
verwendet die gesamte bis zur Quittung abgeschlossene Datenphase,
einschließlich der Warteschlangenprüfung. **ms/Byte** teilt die
summierte TX-Airtime in einer Gruppe durch deren erfolgreich
zugestellte Bytes. Der Zähler umfasst Aufbau, Daten, Disconnect und
gegebenenfalls Funk-Nachlauf zwischen den Messfenstern. **Bestanden**
bezeichnet einen vollständig bestätigten Durchlauf. Die Byte-Spalte
zählt die bytegenau am Ziel gelesenen Daten auch bei anschließendem
Quittungs-Timeout am Ursprung.

## Gesamtvergleich

| Verlust | Modus | Bestanden | Bytes | Aufbau s | Nutzdurchsatz B/s | Zyklus B/s | TX-Airtime ms | Davon Nachlauf ms | ms/Byte |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Ohne Verlustinjektion | Transparent | 2/2 | 96 | 7,0 | 24,3 | 4,4 | 5706,0 | 0,0 | 118,88 |
| Ohne Verlustinjektion | Intelligent | 2/2 | 96 | 8,9 | 24,2 | 4,5 | 5706,0 | 0,0 | 118,88 |
| I-Frame auf Segment 1 | Transparent | 2/2 | 96 | 8,5 | 2,2 | 1,0 | 11429,0 | 0,0 | 238,10 |
| I-Frame auf Segment 1 | Intelligent | 2/2 | 96 | 9,2 | 2,7 | 1,8 | 7329,0 | 0,0 | 152,69 |
| I-Frame auf Segment 2 | Transparent | 2/2 | 96 | 8,3 | 2,2 | 1,0 | 12232,0 | 0,0 | 254,83 |
| I-Frame auf Segment 2 | Intelligent | 2/2 | 96 | 9,2 | 2,4 | 2,2 | 7329,0 | 0,0 | 152,69 |
| RR auf Segment 1 | Transparent | 2/2 | 96 | 8,0 | 24,2 | 2,4 | 7346,0 | 0,0 | 153,04 |
| RR auf Segment 1 | Intelligent | 2/2 | 96 | 9,2 | 24,2 | 3,1 | 6526,0 | 0,0 | 135,96 |
| Zwei I-Frames auf Segment 2 | Transparent | 0/2 | 96 | 8,2 | 1,2 | 1,0 | 12198,0 | 410,0 | 254,12 |
| Zwei I-Frames auf Segment 2 | Intelligent | 2/2 | 96 | 9,2 | 1,3 | 1,3 | 8952,0 | 0,0 | 186,50 |

## TX-Airtime je Gerät über alle Phasen

| Verlust | Modus | USB 4 ms | USB 5 ms | USB 8 ms | Summe ms |
| --- | --- | ---: | ---: | ---: | ---: |
| Ohne Verlustinjektion | Transparent | 1623,0 | 2853,0 | 1230,0 | 5706,0 |
| Ohne Verlustinjektion | Intelligent | 1623,0 | 2853,0 | 1230,0 | 5706,0 |
| I-Frame auf Segment 1 | Transparent | 3656,0 | 5313,0 | 2460,0 | 11429,0 |
| I-Frame auf Segment 1 | Intelligent | 2836,0 | 3263,0 | 1230,0 | 7329,0 |
| I-Frame auf Segment 2 | Transparent | 3656,0 | 6116,0 | 2460,0 | 12232,0 |
| I-Frame auf Segment 2 | Intelligent | 1623,0 | 4066,0 | 1640,0 | 7329,0 |
| RR auf Segment 1 | Transparent | 2033,0 | 3673,0 | 1640,0 | 7346,0 |
| RR auf Segment 1 | Intelligent | 2033,0 | 3263,0 | 1230,0 | 6526,0 |
| Zwei I-Frames auf Segment 2 | Transparent | 4049,0 | 6099,0 | 2050,0 | 12198,0 |
| Zwei I-Frames auf Segment 2 | Intelligent | 1623,0 | 5279,0 | 2050,0 | 8952,0 |

## Verbindungsaufbau

| Verlust | Modus | Dauer s | USB 4 ms | USB 5 ms | USB 8 ms | Summe ms | ms/Byte | I-Frames | Steuerframes | I-Wdh. | Polls |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Ohne Verlustinjektion | Transparent | 7,0 | 410,0 | 820,0 | 410,0 | 1640,0 | 34,17 | 0,0 | 4,0 | 0,0 | 0,0 |
| Ohne Verlustinjektion | Intelligent | 8,9 | 410,0 | 820,0 | 410,0 | 1640,0 | 34,17 | 0,0 | 4,0 | 0,0 | 0,0 |
| I-Frame auf Segment 1 | Transparent | 8,5 | 410,0 | 820,0 | 410,0 | 1640,0 | 34,17 | 0,0 | 4,0 | 0,0 | 0,0 |
| I-Frame auf Segment 1 | Intelligent | 9,2 | 410,0 | 820,0 | 410,0 | 1640,0 | 34,17 | 0,0 | 4,0 | 0,0 | 0,0 |
| I-Frame auf Segment 2 | Transparent | 8,3 | 410,0 | 820,0 | 410,0 | 1640,0 | 34,17 | 0,0 | 4,0 | 0,0 | 0,0 |
| I-Frame auf Segment 2 | Intelligent | 9,2 | 410,0 | 820,0 | 410,0 | 1640,0 | 34,17 | 0,0 | 4,0 | 0,0 | 0,0 |
| RR auf Segment 1 | Transparent | 8,0 | 410,0 | 820,0 | 410,0 | 1640,0 | 34,17 | 0,0 | 4,0 | 0,0 | 0,0 |
| RR auf Segment 1 | Intelligent | 9,2 | 410,0 | 820,0 | 410,0 | 1640,0 | 34,17 | 0,0 | 4,0 | 0,0 | 0,0 |
| Zwei I-Frames auf Segment 2 | Transparent | 8,2 | 410,0 | 820,0 | 410,0 | 1640,0 | 34,17 | 0,0 | 4,0 | 0,0 | 0,0 |
| Zwei I-Frames auf Segment 2 | Intelligent | 9,2 | 410,0 | 820,0 | 410,0 | 1640,0 | 34,17 | 0,0 | 4,0 | 0,0 | 0,0 |

## Datenübertragung

| Verlust | Modus | Dauer s | USB 4 ms | USB 5 ms | USB 8 ms | Summe ms | ms/Byte | I-Frames | Steuerframes | I-Wdh. | Polls |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Ohne Verlustinjektion | Transparent | 10,9 | 803,0 | 1213,0 | 410,0 | 2426,0 | 50,54 | 2,0 | 2,0 | 0,0 | 0,0 |
| Ohne Verlustinjektion | Intelligent | 10,7 | 803,0 | 1213,0 | 410,0 | 2426,0 | 50,54 | 2,0 | 2,0 | 0,0 | 0,0 |
| I-Frame auf Segment 1 | Transparent | 48,8 | 2836,0 | 3673,0 | 1640,0 | 8149,0 | 169,77 | 3,0 | 14,0 | 1,0 | 6,0 |
| I-Frame auf Segment 1 | Intelligent | 26,3 | 2016,0 | 1623,0 | 410,0 | 4049,0 | 84,35 | 3,0 | 4,0 | 1,0 | 1,0 |
| I-Frame auf Segment 2 | Transparent | 48,7 | 2836,0 | 4476,0 | 1640,0 | 8952,0 | 186,50 | 4,0 | 14,0 | 2,0 | 6,0 |
| I-Frame auf Segment 2 | Intelligent | 21,8 | 803,0 | 2426,0 | 820,0 | 4049,0 | 84,35 | 3,0 | 4,0 | 1,0 | 1,0 |
| RR auf Segment 1 | Transparent | 20,1 | 1213,0 | 2033,0 | 820,0 | 4066,0 | 84,71 | 2,0 | 6,0 | 0,0 | 2,0 |
| RR auf Segment 1 | Intelligent | 15,3 | 1213,0 | 1623,0 | 410,0 | 3246,0 | 67,62 | 2,0 | 4,0 | 0,0 | 1,0 |
| Zwei I-Frames auf Segment 2 | Transparent | 45,8 | 3229,0 | 4049,0 | 1230,0 | 8508,0 | 177,25 | 6,0 | 9,0 | 4,0 | 4,0 |
| Zwei I-Frames auf Segment 2 | Intelligent | 37,3 | 803,0 | 3639,0 | 1230,0 | 5672,0 | 118,17 | 4,0 | 6,0 | 2,0 | 2,0 |

## Disconnect

| Verlust | Modus | Dauer s | USB 4 ms | USB 5 ms | USB 8 ms | Summe ms | ms/Byte | I-Frames | Steuerframes | I-Wdh. | Polls |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| Ohne Verlustinjektion | Transparent | 5,9 | 410,0 | 820,0 | 410,0 | 1640,0 | 34,17 | 0,0 | 4,0 | 0,0 | 0,0 |
| Ohne Verlustinjektion | Intelligent | 6,4 | 410,0 | 820,0 | 410,0 | 1640,0 | 34,17 | 0,0 | 4,0 | 0,0 | 0,0 |
| I-Frame auf Segment 1 | Transparent | 5,8 | 410,0 | 820,0 | 410,0 | 1640,0 | 34,17 | 0,0 | 4,0 | 0,0 | 0,0 |
| I-Frame auf Segment 1 | Intelligent | 6,4 | 410,0 | 820,0 | 410,0 | 1640,0 | 34,17 | 0,0 | 4,0 | 0,0 | 0,0 |
| I-Frame auf Segment 2 | Transparent | 5,8 | 410,0 | 820,0 | 410,0 | 1640,0 | 34,17 | 0,0 | 4,0 | 0,0 | 0,0 |
| I-Frame auf Segment 2 | Intelligent | 7,4 | 410,0 | 820,0 | 410,0 | 1640,0 | 34,17 | 0,0 | 4,0 | 0,0 | 0,0 |
| RR auf Segment 1 | Transparent | 6,0 | 410,0 | 820,0 | 410,0 | 1640,0 | 34,17 | 0,0 | 4,0 | 0,0 | 0,0 |
| RR auf Segment 1 | Intelligent | 6,6 | 410,0 | 820,0 | 410,0 | 1640,0 | 34,17 | 0,0 | 4,0 | 0,0 | 0,0 |
| Zwei I-Frames auf Segment 2 | Transparent | 7,3 | 410,0 | 820,0 | 410,0 | 1640,0 | 34,17 | 0,0 | 4,0 | 0,0 | 0,0 |
| Zwei I-Frames auf Segment 2 | Intelligent | 7,4 | 410,0 | 820,0 | 410,0 | 1640,0 | 34,17 | 0,0 | 4,0 | 0,0 | 0,0 |


Beim transparenten Modus gab es nach zwei aufeinanderfolgenden Verlusten
in beiden Läufen einen Quittungs-Timeout am Ursprung. Das Ziel hatte
jeweils alle 48 Byte gelesen. In beiden intelligenten Läufen kam auch
die Quittung an. Der Nachlauf des Digipeaters von je 410 ms in den
transparenten Läufen steht in der Gesamttabelle und liegt außerhalb
der drei Phasenfenster.

## Reproduktion

Der [Messaufsatz](../tests/bench/ax25_airtime/instrument.py) wird auf
eine isolierte Kopie von `zephcore` angewendet. Gebaut wurde die BLE-
Companion-Firmware für `heltec_wifi_lora32_v3/esp32s3/procpu` mit
`ax25_kiss.conf` und `no_wifi_companion.conf`. Das signierte
Messimage hatte den SHA-256
`101c751c4b232133b53a76d68ecd18318993d2cade4d201e3451266199bca990`.
Der [Runner](../tests/bench/ax25_airtime/run.py) verwendet Bleak und
erwartet die BLE-Adressen des Ursprungs, Repeaters und Ziels als
Argumente. Die [Auswertung](../tests/bench/ax25_airtime/report.py)
rendert aus den Einzelmessungen Markdown und einen CSV-Export pro
Phase und Gerät.

Die [Rohdaten](benchmarks/zinkpacket-sprint-18.jsonl) enthalten
alle 20 Einzelmessungen. Die Auswertung kann zusätzlich einen
CSV-Export erzeugen.

```sh
python3 tests/bench/ax25_airtime/report.py --format csv docs/benchmarks/zinkpacket-sprint-18.jsonl
```

Die 318 regulären Hosttests und dieselben 318 Tests unter ASan/UBSan
bei deaktivierter Lecksuche bestanden.

Die vor der Messreihe gesicherten App-Images wurden auf allen drei
Heltec V3 wiederhergestellt. Das Flashwerkzeug bestätigte alle
Schreibprüfsummen. Das bestehende Test-Funkprofil blieb erhalten.
