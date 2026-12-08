# ZInkPacket Sprint 14 – Vier unabhängige AX.25-Links

Basis ist `eb189f9`. Der Modulo-8-Link-Layer hält maximal vier feste
Kontexte mit einem gemeinsamen lokalen Rufzeichen. Jeder Kontext hat
eigene Sequenznummern, T1 und T2, Wiederholungen, Sende- und
Empfangspuffer sowie RR/RNR/REJ-Zustand. Pro Richtung gibt es höchstens
einen gepufferten I-Frame je Link. Der Dispatcher liefert den
Sendeabschluss an den richtigen Kontext und rechnet die Airtime weiterhin
gemeinsam ab. Der vorhandene Systemtimer wird auf die früheste
Link-Frist gestellt. [ADR 0022](adr/0022-ax25-link-contexts.md)

Die lokale CLI nummeriert die Verbindungen von 1 bis 4. Die bisherige
Syntax ohne Kanalnummer wählt Kanal 1. Beispielsweise öffnet
`ax25 connect 2 ZP14C-8` den zweiten Link und `get ax25.link 2` zeigt
seinen Zustand. Im Heltec-BLE-Profil stehen dieselben Kontexte als
WA8DED-Kanäle 1–4 zur Verfügung. Eingehende SABM belegen den ersten
freien Kontext. Gleichzeitig aktive Links verwenden unterschiedliche
Gegenrufzeichen einschließlich SSID. [CLI-Referenz](CLI_commands.md#companion-ax25-link)

## Hosttests und Firmware

310 von 310 Hosttests bestanden regulär und unter ASan/UBSan bei
deaktivierter Lecksuche. Die neuen Tests decken die vier Plätze,
die Ablehnung eines fünften Links, unabhängige Timer und Empfangspuffer,
TX-Abbruch und Sendeabschluss pro Kontext sowie WA8DED-Status und Daten
pro Kanal ab.

| Firmware-Build | Linker-Flash | Delta | Statischer DRAM bzw. RAM | Delta |
| --- | ---: | ---: | ---: | ---: |
| Heltec V3 BLE | 654.308 B | +96 B | 293.504 B | +2.144 B |
| Heltec V3 WLAN | 881.140 B | +96 B | 343.304 B | +1.936 B |
| ThinkNode M1 Companion | 508.792 B | +96 B | 226.400 B | +64 B |
| ThinkNode M1 Repeater | 304.776 B | +64 B | 92.188 B | +64 B |
| ThinkNode M1 Room Server | 298.756 B | +96 B | 91.740 B | +64 B |
| RAK4631 Forwarder | 298.060 B | +64 B | 106.012 B | +128 B |

Die Deltas beziehen sich auf `eb189f9`. Zusätzlich wuchs auf Heltec der
separat ausgewiesene IROM um 1.456 B (BLE) bzw. 1.104 B (WLAN).

## Drei-Heltec-Test

USB 5 war die gemeinsame Station `ZP14H-5` mit einem unabhängigen
WA8DED-Client über UART. USB 4 (`ZP14A-1`) und USB 8 (`ZP14C-8`) waren
die Gegenstationen, bedient über die lokale Companion-CLI. Alle drei
liefen mit dem BLE-Image mit SHA-256
`71d3e41ca4d20664139a1ef2ff57be05000d5db76bf0e617cb7e0e0efacd6224`.

Der Funkversuch verwendete 869,525 MHz bei 62,5 kHz, SF8, CR 4/8 und
−9 dBm eingestellter Leistung. Das konfigurierte Sendeband war
869,4 bis 869,65 MHz mit 90 Promille Airtime.
[Bundesnetzagentur Vfg. 91/2025, Tabelle 3](https://www.bundesnetzagentur.de/DE/Fachthemen/Telekommunikation/Frequenzen/Allgemeinzuteilungen/_DL/vfg91_2025.pdf?__blob=publicationFile&v=3#page=17)

| Test | Beobachtung |
| --- | --- |
| Zwei aktive Verbindungen | USB 5 reihte zwei Connects ein. WA8DED meldete Kanal 1 und 2 gleichzeitig verbunden. Beide Gegenstationen bestätigten den Link. Dieselbe Gegenstation wurde für einen weiteren Kanal abgewiesen. |
| Bidirektionale Nutzdaten | Beide Links transportierten unterschiedliche binäre Nutzdaten in beide Richtungen bytegenau. Kanal 2 wurde zuerst abgeholt, während die Daten auf Kanal 1 im Empfangspuffer blieben. |
| MeshCore parallel | USB 5 sendete während beider Verbindungen einen RAW-Frame. USB 4 und USB 8 empfingen ihn bytegenau über BLE. |
| Unabhängiger Abbau | USB 5 trennte Kanal 1. Kanal 2 blieb verbunden und übertrug weitere Daten. Danach baute USB 8 seinen Link separat ab. |
| KISS und Digipeating | Nach `JHOST0` wechselte USB 5 zurück zu transparentem KISS. USB 8 empfing einen explizit gerouteten UI-Frame als bytegenaues Original und als Kopie mit geändertem VIA-H-Bit. USB 4 hörte dieselbe Kopie und USB 5 zählte genau eine Wiederholung. |

Im Funkversuch waren zwei gleichzeitige Verbindungen aktiv. Vier aktive
Kontexte und die Abweisung eines fünften wurden im Hosttest geprüft.

Das lokale Prüfprotokoll liegt unter `build-tests/sprint-14/hardware-multilink.log`.

Die vor dem Test gesicherten App-Images wurden auf allen drei Heltec
wiederhergestellt. Das Flashwerkzeug bestätigte alle Schreibprüfsummen.
