# ZInkPacket Sprint 13 – AX.25 Connected-Mode-Digipeating

Basis ist `0a233b6`. Der gemeinsame Dispatcher wiederholt gültige
I-, S- und U-Frames, wenn der erste unbenutzte VIA-Eintrag zum
konfigurierten Rufzeichen samt SSID passt. Er ändert in der Sendekopie
nur das H-Bit dieses Eintrags und die FCS. Poll/Final, Sequenznummern,
PID und Nutzdaten bleiben bytegenau erhalten. Jede legitime
Wiederholung wird erneut anhand ihres eigenen VIA-Pfads geprüft.
Sendewarteschlange, CAD und Airtime-Budget werden mit MeshCore geteilt.
Die Link-Quittierung liegt bei den Endpunkten.
[AX.25 2.2, §§ 3.12.4–3.12.5 und 4.2.1](https://files.tapr.org/tech_docs/AX25/AX25.2.2.pdf)

`set ax25.digi CALL[-SSID]` aktiviert den Digipeater. Die Voreinstellung
bleibt `off`. Die vorhandenen Modulo-8-Endpunkte akzeptieren eine VIA-Liste
über `ax25 connect CALL[-SSID] [VIA DIGI ...]` und über das entsprechende
WA8DED-Kommando `C`. Sie verarbeiten geroutete Frames erst, wenn alle
H-Bits gesetzt sind. Ein eingehender SABM übernimmt den umgekehrten
VIA-Pfad für Antworten. Der transparente Sendepfad kann auch erweiterte
I/S-Frames anhand ihrer Struktur annehmen. Die lokale Link-Implementierung
verwendet weiterhin Modulo 8.

## Hosttests und Firmware-Builds

306 von 306 Hosttests bestanden regulär und unter ASan/UBSan mit
deaktivierter Lecksuche. Die neuen Tests prüfen I/S/U und eine identische
I-Frame-Wiederholung, P/F, ein erweitertes RR, die umgekehrte VIA-Reihenfolge
am Endpunkt und das WA8DED-Connect-Kommando. Die Firmware wurde für Heltec V3
Companion BLE und WLAN, ThinkNode M1 Companion, Repeater und Room Server
sowie RAK4631 Forwarder gebaut.

| Firmware-Build | Linker-Flash | Delta | Statischer DRAM bzw. RAM | Delta |
| --- | ---: | ---: | ---: | ---: |
| Heltec V3 BLE | 654.212 B | +96 B | 291.360 B | +56 B |
| Heltec V3 WLAN | 881.044 B | +96 B | 341.368 B | +56 B |
| ThinkNode M1 Companion | 508.696 B | +184 B | 226.336 B | 0 B |
| ThinkNode M1 Repeater | 304.712 B | +152 B | 92.124 B | 0 B |
| ThinkNode M1 Room Server | 298.660 B | +152 B | 91.676 B | 0 B |
| RAK4631 Forwarder | 297.996 B | +152 B | 105.884 B | 0 B |

Die Deltas beziehen sich auf `0a233b6`. Zusätzlich wuchs auf Heltec der
separat ausgewiesene IROM um 1.200 B (BLE) bzw. 864 B (WLAN).

## Drei-Heltec-Test mit XPacket

USB 4 war der XPacket-Endpunkt, USB 5 der Digipeater und USB 8 der
WA8DED-Endpunkt mit unabhängigem Python-Client. XPacket 1.81b8 lief unter
DOSBox 0.74-3. COM1 war über einen bytegetreuen lokalen Nullmodem-Adapter
mit dem physischen UART verbunden. Auf allen drei Geräten lief das
reguläre BLE-Companion-Image mit SHA-256
`3cbf147ab70fbb413f88d18dbb06b39ecf2843530be6aed7f746e70ff601e38b`.

Die Funkstrecke nutzte 869,525 MHz bei 62,5 kHz, SF8, CR 4/8 und
−9 dBm eingestellter Leistung. Für die Abnahme war der gemeinsame
TX-Bereich auf 869,4 bis 869,65 MHz und 90 Promille begrenzt.
[Bundesnetzagentur Vfg. 91/2025, Tabelle 3](https://www.bundesnetzagentur.de/DE/Fachthemen/Telekommunikation/Frequenzen/Allgemeinzuteilungen/_DL/vfg91_2025.pdf?__blob=publicationFile&v=3#page=17)

| Test | Beobachtung |
| --- | --- |
| Digipeating aus | USB 5 sah den SABM mit unmarkiertem VIA. USB 8 blieb getrennt. |
| XPacket `C ZP10B-2 VIA ZP13R-7` | Mit aktivem Digipeater bestätigten beide Endpunkte den Verbindungsaufbau. Der UART-Mitschnitt enthält das VIA-Kommando aus XPacket. |
| Verbundene Daten | `xp to peer` und `peer to xp` kamen in den jeweiligen Richtungen einschließlich CR bytegenau an. |
| MeshCore parallel | Je ein MeshCore-RAW-Frame pro Richtung kam am anderen Endpunkt und am Digipeater bytegenau über BLE an. |
| Disconnect | XPacket sendete `D`. Beide Endpunkte meldeten den Verbindungsabbau. Der Funkmitschnitt enthält drei DISC-Sendeversuche und die zugehörigen Antworttypen UA und DM. |

USB 5 erfasste 13 Originalframes dieser Sitzung mit dem unmarkierten VIA
`ZP13R-7`, darunter SABM, UA, I, RR und DISC. Beim ersten Blick auf den
Sendezähler waren 11 Wiederholungen abgeschlossen. Der Zähler wurde
beim späteren Neuöffnen des UART zurückgesetzt. Aus dem Mitschnitt
allein lässt sich die Gesamtzahl abgeschlossener Wiederholungen der
XPacket-Sitzung deshalb nicht bestimmen.

Im anschließenden KISS-Funktest empfing USB 8 jeweils das Original und
die Funkkopie für zwei identische I-Frames mit Binärdaten, einen
RR-Poll und einen DISC. Bei allen vier Kopien war nach Prüfung der
FCS im Empfänger und Übergabe an KISS nur das VIA-H-Bit verändert.
USB 5 meldete für diesen Test vier abgeschlossene Sendungen. USB 4
empfing dieselben vier markierten Wiederholungen.

Die lokalen Testnachweise liegen unter `build-tests/sprint-13/`. Das
XPacket-UART-Protokoll heißt `xpacket-uart.hex`, der Mitschnitt der
Originale `digi-ingress.hex`.

Die vor dem Test gesicherten App-Images wurden auf allen drei Heltec
wiederhergestellt. Das Flashwerkzeug bestätigte alle Schreibprüfsummen.
