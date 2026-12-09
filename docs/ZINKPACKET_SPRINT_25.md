# ZInkPacket Sprint 25 – RAM und AX.25-Pufferverwaltung

Basis ist `9c8fc56`. Die Bestandswerte stammen aus den Heltec-V3-Linkermaps
und den Xtensa-DWARF-Typinformationen der beiden Sprint-24-ELFs. Die
Variantenrechnung verändert weder Firmware noch Buildprofile. Die
Linkergrenze für die verglichene DRAM-Region beträgt jeweils 380.672 B.

## RAM des Bestands

| Baustein | Bytes | Zusammensetzung |
| --- | ---: | --- |
| `Ax25Link` pro Segment | 1.612 | 1.183 TX-Ring, 243 RX-Daten und RX-Metadaten, 186 Link-Zustand und Ausrichtung |
| TX-Eintrag | 169 | 167 B für PID und Nutzdaten, zwei Längenbytes |
| `Ax25Digi` pro Paar | 3.336 | Zwei Segmente zu je 1.612 B und 112 B für Route und Paarzustand |
| Lokale Linkbank | 6.452 | Vier Links und 4 B Bankzustand |
| Intelligente Relaisbank | 13.356 | Vier Paare und 12 B Bankzustand |
| Dispatcher AX.25 | 336 | 21 Einträge zu 16 B im bestehenden `companion_mesh`-Objekt |
| WA8DED im BLE-Profil | 2.060 | 304 B Kanalstatus, 1.344 B Monitor-FIFO, 412 B für Ein-/Ausgabe und übrigen Zustand |
| Gemeinsamer Packet-Pool mit Tabellen | 9.036 | 32 Pakete zu 264 B, 292 B Freiliste, 296 B Packet-Manager mit Sendewarteschlange |

Damit belegen Link- und Relaisbank mit Dispatcher-Einträgen 20.144 B.
Mit WA8DED sind es 22.204 B. Beide Summen sind bereits in der
Linker-Belegung enthalten. Der Packet-Pool kommt als gemeinsamer
Bestandteil hinzu und ist ebenfalls bereits im Linkerwert enthalten.
Der Vergleich zu Sprint 23 weist für das MAXFRAME-Upgrade insgesamt
11.568 B zusätzlich aus. Beim wirksamen Fenster 1 bleiben weiterhin
sieben Einträge pro Segment reserviert. Sechs Einträge je Segment
belegen zusammen 12.168 B Rohspeicher in den zwölf Segmenten.
[Messwerte aus Sprint 24](ZINKPACKET_SPRINT_24.md)

| Heltec-V3-Hybridprofil | Linker-DRAM | Frei in der Linker-Region | Konfigurierter Systemheap | Main-Stack |
| --- | ---: | ---: | ---: | ---: |
| BLE | 312.576 B | 68.096 B | 45.056 B | 6.144 B |
| WLAN | 360.872 B | 19.800 B | 73.728 B | 6.144 B |

Die Linkerwerte enthalten die reservierten Heap- und Stackbereiche.
Der AX.25-Zustand selbst fordert beim Aufbau, bei der Aufnahme eines
I-Frames und bei Wiederholungen **0 B zusätzlichen Heap pro Link** an.
Dynamisch belegt werden Einträge im statischen TX-Ring, in der
RX-Mailbox und während der Funkabwicklung im gemeinsamen Packet-Pool.
Lokale Codec-, CLI- und UART-Arbeitsdaten kosten Stack pro Aufruf.
Die Segmente laufen nacheinander auf dem Mesh-Thread und haben keine
eigenen Stacks. Der aktuelle Release-Build sammelt keine Heap- und
Stack-Spitzen. Als historische Größenordnung meldeten die Sprint-5-
Diagnose-Builds unter Funk- und Transportlast Heap-Spitzen von
29.932 B (BLE) und 34.164 B (WLAN) sowie Main-Stack-Spitzen von
2.788 B und 3.444 B. Die Werte stammen aus anderen ELF-Builds.
[Diagnosemessungen aus Sprint 5](ZINKPACKET_SPRINT_5.md#ram)

## 4, 8, 16 und 32 Verbindungen

Ein lokaler Endpunkt belegt ein Segment. Ein intelligentes Relaispaar
belegt zwei. Gemischt bedeutet gleich viele Endpunkte und Paare.
Die Rechnung lässt den TX-Ring mit sieben Einträgen je Segment und
den 32er-Radiopool unverändert. `L` bezeichnet Endpunkte und `P`
Relaispaare. Für die Kernobjekte gilt

```text
32 + 1.628 × L + 3.400 × P Byte
32 = 4 B Linkbank + 12 B Paarbank + 16 B Ablehnungs-Slot
1.628 = 1.612 B Link + 16 B verfolgter TX
3.400 = 3.336 B Paar + vier Dispatcher-Einträge zu 16 B
WA8DED im BLE-Modell = 1.756 + 76 × L Byte
```

Der Hybridvergleich übernimmt die übrige Belegung des jeweiligen
BLE- und WLAN-Builds unverändert. Das reine AX.25-Modell behält
denselben Hosttransport und dieselben Heap- und Stackreserven. Es
zieht nur vier exakt zuordenbare MeshCore-Datenbestände ab, zusammen
69.648 B. Das sind 23.552 B Kontakte, 512 B Sortierindizes, 44.288 B
Offline-Nachrichten und 1.296 B Mesh-Tabellen. Der Rest des
Companion-Objekts bleibt als Budget für Funk, Transport und
Ersatzlogik in der Rechnung. Fertige reine AX.25-Images mit diesen
Link-Kontexten liegen nicht vor. Die bestehende Raw-KISS-Modemrolle
arbeitet ohne Dispatcher und ohne diese Link-Zustandsautomaten.

Alle Werte in Byte. **Fett** liegt über der Linkergrenze; kleinere
Werte weisen nur das rechnerische DRAM-Budget aus.

| Verbindungen | Typ | Segmente | AX.25-Kern | Hybrid BLE | Hybrid WLAN | Reines AX.25 BLE | Reines AX.25 WLAN |
| ---: | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 4 | Endpunkte | 4 | 6.544 | 298.976 | 347.272 | 229.328 | 277.624 |
| 4 | Gemischt | 6 | 10.088 | 302.368 | 350.816 | 232.720 | 281.168 |
| 4 | Relaispaare | 8 | 13.632 | 305.760 | 354.360 | 236.112 | 284.712 |
| 8 | Endpunkte | 8 | 13.056 | 305.792 | 353.784 | 236.144 | 284.136 |
| 8 | Gemischt | 12 | 20.144 | 312.576 | 360.872 | 242.928 | 291.224 |
| 8 | Relaispaare | 16 | 27.232 | 319.360 | 367.960 | 249.712 | 298.312 |
| 16 | Endpunkte | 16 | 26.080 | 319.424 | 366.808 | 249.776 | 297.160 |
| 16 | Gemischt | 24 | 40.256 | 332.992 | **380.984** | 263.344 | 311.336 |
| 16 | Relaispaare | 32 | 54.432 | 346.560 | **395.160** | 276.912 | 325.512 |
| 32 | Endpunkte | 32 | 52.128 | 346.688 | **392.856** | 277.040 | 323.208 |
| 32 | Gemischt | 48 | 80.480 | 373.824 | **421.208** | 304.176 | 351.560 |
| 32 | Relaispaare | 64 | 108.832 | **400.960** | **449.560** | 331.312 | 379.912 |

Bei 32 gemischten Hybrid-Verbindungen bleiben BLE rechnerisch 6.848 B.
Die reine WLAN-Rechnung für 32 Relaispaare lässt 760 B. Das sind
keine nachgewiesenen Betriebsreserven. Konstruktoren, Callback-Tabellen
und WA8DED-Kanalgrenzen sind im Bestand auf vier lokale Kanäle bzw.
vier Paare zugeschnitten. Die Zahl der zugleich belegbaren
Funkaufträge bleibt außerdem durch den Dispatcher und seinen
32er-Pool begrenzt.

## Eignung des gemeinsamen Packet-Pools

Der Dispatcher nimmt für einen Funkauftrag einen Pool-Eintrag,
kopiert den bereits kodierten Frame in dessen Payload und gibt das Paket nach Abschluss
oder Abbruch zurück. Das AX.25-Fenster hält die Nutzdaten dagegen von
der Hostannahme bis zur kumulativen Quittung. Zwischen beiden
Zeitpunkten können mehrere TX-Versuche liegen. Empfangsdaten am
Endpunkt können sogar über DISC hinaus bis zur WA8DED-Abfrage `G`
gebunden bleiben. Ein intelligentes Relais darf einen empfangenen
Frame erst quittieren, wenn die Mailbox seine Übernahme gesichert
hat. Diese Lebensdauern sind länger als die eines Funkauftrags.
[`Ax25Link.cpp`](../zephcore/app/Ax25Link.cpp) · [`Ax25Digi.cpp`](../zephcore/app/Ax25Digi.cpp) · [`Dispatcher.cpp`](../zephcore/src/Dispatcher.cpp)

Bei `S = L + 2P` Segmenten und Fenster `W` benötigt vollständige
Pooldeckung `S × W` dauerhaft belegbare TX-Einträge und optional
`S` RX-Einträge. Funkaufträge für Daten und Steuerframes benötigen
weiterhin eigene Plätze, solange der Dispatcher Kopien besitzt.
Heute prüft er bei intelligenten Segmenten vor der Aufnahme noch
mehr als vier freie Plätze, beim Ablehnungs-Slot mehr als fünf.
Diese Prüfung stellt keine allgemeine Reserve für Transport und
MeshCore dar.

| Segmente | TX + RX bei W=1 | TX + RX bei W=7 | Poolgröße bei W=7 plus bisherige 32 Funkplätze |
| ---: | ---: | ---: | ---: |
| 4 | 8 | 32 | 64 |
| 8 | 16 | 64 | 96 |
| 12 (heute) | 24 | 96 | 128 |
| 16 | 32 | 128 | 160 |
| 24 | 48 | 192 | 224 |
| 32 | 64 | 256 | 288 |
| 48 | 96 | 384 | 416 |
| 64 | 128 | 512 | 544 |

Schon vier Endpunkte bei W=7 würden ohne Funkreserve alle 32 Plätze
belegen. Bei zwölf Segmenten wären für TX allein 84 Plätze nötig.
Die letzte Spalte ist ein Kapazitätsmodell, das die bisherige
Funkkapazität im Hybridbetrieb erhält. Ein zusätzlicher Poolplatz
kostet auf Xtensa 264 B plus je 9 B in Freiliste und Sendetabelle,
insgesamt 282 B bei den gezeigten Tabellengrößen und einem Manager.
Bei zwölf Segmenten kosten 84 weitere Plätze damit 23.688 B als
Ersatz für 14.196 B vorhandenen TX-Ring. TX und RX gemeinsam kosten
27.072 B Poolwachstum als Ersatz für 17.064 B bisherige
TX-Einträge und RX-PID/Nutzdaten. Verweise und Verwaltungszustand
kämen hinzu. Der vorhandene Pool lässt sich folglich nur mit
harten Kontingenten und kleinerer garantierter Fensterbelegung
wirtschaftlich mitnutzen. In den Companion-Builds greift die
32er-Fallbackgröße. Die existierende Kconfig-Größe ist an die
Server-/Forwarder-Rollen gebunden und auf 64 begrenzt.
[`StaticPoolPacketManager.h`](../zephcore/include/mesh/StaticPoolPacketManager.h) · [`StaticPoolPacketManager.cpp`](../zephcore/src/StaticPoolPacketManager.cpp) · [`Kconfig`](../zephcore/Kconfig)

## Konkrete Optimierungsvorschläge

1. **Funk-Pool für kurzfristige Aufträge belassen.** Quittierte
   RX-Daten und akzeptierte TX-Daten bleiben bis zur jeweiligen
   Freigabe im Besitz des AX.25-Links. Eine spätere Wiederverwendung
   desselben Pakets im Dispatcher setzt explizite Besitzübergänge
   an TX_DONE, Abbruch, Queue-Verdrängung und Quittung voraus.
   Bei Portüberlast müssen RR/RNR, Poll/Final und DISC weiterhin
   in die Funkqueue gelangen.
2. **Bei Bedarf kompakte AX.25-TX-Einträge aus einem eigenen
   statischen Kontingent vergeben.** Als erste Vergleichsgröße
   ergeben 24 Einträge zu 169 B plus sieben 16-Bit-Indizes pro
   heutigem Segment 4.224 B vor Verwaltung und Ausrichtung.
   Gegenüber 14.196 B TX-Ring sind das rund 10 kB weniger. Ein
   festes Mindestkontingent von einem Eintrag je aktivem Segment
   und ein fair geteilter Überschuss begrenzen die Verdrängung.
   Volle MAXFRAME-7-Fenster auf allen Segmenten erfordern weiterhin
   84 Einträge. Bei Ausschöpfung muss WA8DED Busy melden und das
   Relais den Empfang mit RNR bremsen, bevor es verbindlich
   quittiert. Replays und kumulative ACKs geben Einträge genau
   einmal frei. Die RX-Mailbox je Segment bleibt in dieser ersten
   Ausbaustufe erhalten.
3. **Compilezeitgrenzen nur bei konkretem Profilbedarf anbieten.**
   Die heutige Laufzeitvorgabe 1 spart keinen RAM. Ein Build mit
   ausschließlich einem TX-Eintrag je Segment spart bei zwölf
   Segmenten rund 12,2 kB. Dafür müsste er die kleinere wirksame
   Obergrenze offen ausweisen. Die bestehenden WA8DED-Profile mit
   `O 1–7` brauchen die Siebenerfähigkeit. Für ein konkretes
   Anschluss- oder Relaisprofil zuerst die tatsächlich benötigten
   Endpoint- und Paarzahlen festlegen. Im Hybridbetrieb bleiben
   Kontakt- und Offlinekapazität erhalten.
4. **Spitzenbelegung vor einer größeren Freigabe erfassen.** Ein
   gezielter Diagnose-Build kann den niedrigsten freien
   Funk-Poolbestand, gleichzeitig belegte AX.25-Einträge, Ablehnungen
   und Queue-Maxima mit `get mem` unter Last korrelieren. Prüffälle
   sind paralleles MeshCore, RNR und REJ, T1-Wiederholung, DISC mit
   ungelesener Mailbox und mehrere voll belegte Relaispaare.
   Release-ELF und Diagnose-Hochwasserstände bleiben getrennte
   Nachweise.
   [CLI-Referenz zu `get mem`](CLI_commands.md)

## USB 8 vor dem nächsten Funkversuch

Der Port wurde über USB-Pfad 8 und den ESP32-ROM-Bootloader
identifiziert. Der ESP32-S3 meldete 8 MB Flash. Der erneut gelesene
1-MiB-App-Slot ab `0x10000` ist bytegleich mit der Sicherung aus
Sprint 24. Sein signiertes App-Image ist bytegleich mit dem
WLAN-Release aus Sprint 5/6. Dessen Kconfig hat
`CONFIG_ZEPHCORE_COMPANION_WIFI=y` und
`CONFIG_ZEPHCORE_AX25_KISS_TCP=y`. Bluetooth ist auskompiliert.
Das erklärt den fehlenden BLE-Eintrag nach dem Rückspielen.
[WLAN-Profil und ursprüngliche USB-8-Abnahme](ZINKPACKET_SPRINT_6.md)

SHA-256 des gelesenen App-Slots
`20181ba1656e3340691f864dcd633b2fb8f70e954ee29ec2c783e584d48d1959`.

Die Anwendung antwortete über USB-UART mit ZInkCore 0.2.6 auf
Basis ZephCore 1.18.3. Funkprofil und Repeat-Zustand waren
869,525 MHz, 62,5 kHz, SF8, CR 4/8 und `repeat off`.
Über das bestehende WLAN antwortete MeshCore-Companion auf TCP 5000
mit Protokollversion 14, während KISS TCP 8001 gleichzeitig eine
Verbindung annahm. Der KISS-Sendezähler war bei der UART-Abfrage 0.
Die Prüfung nutzte den vorhandenen WLAN-Zugang. Sie umfasste
keine LoRa-Funkprobe und keine Flash-Schreibaktion.

Lokale Nachweise liegen in `build-tests/sprint-25/` unter
`usb-8-readback.log`, `usb-8-uart.log` und `usb-8-tcp.log`.
