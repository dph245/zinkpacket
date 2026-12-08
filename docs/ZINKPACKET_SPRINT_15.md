# ZInkPacket Sprint 15 – Segmentierter AX.25-Verbindungsaufbau

Basis ist `3c2ed78`. Die lokale Companion-CLI richtet den intelligenten
Betrieb ein und zeigt die beiden Linkzustände an.

```text
set ax25.digi ZP15R-7
set ax25.digi.mode intelligent
get ax25.digi.link
```

Der Modus unterstützt ein segmentiertes Modulo-8-Linkpaar zusätzlich zu
den vier lokalen AX.25-Links. Er gilt bis zum Neustart. Transparentes
Digipeating ist die Voreinstellung. Der Dispatcher nutzt für beide Modi
denselben Paketpool, CAD und die gemeinsame Airtime-Verwaltung.
[Konzept und VIA-Semantik](adr/0023-ax25-segmented-digipeating.md)

Ein erfolgreich gesendetes lokales UA gibt den nachgelagerten SABM
frei. T1 beginnt je Segment erst nach tatsächlichem Sendeabschluss.
Die Zielstation hat mit N2 = 2 bis zu drei nachgelagerte SABM-Versuche.
Bei endgültigem Fehlschlag baut der Digipeater den vorgelagerten Link
mit DISC ab. Während dieses Sprints bleibt N(R) auf beiden Segmenten
bei null. RNR meldet den Empfang blockiert, ohne Nutzdaten zu quittieren.

## Hosttests und Firmware

313 von 313 Hosttests bestanden regulär und unter ASan/UBSan bei
deaktivierter Lecksuche. Die drei neuen Tests prüfen die gerichteten
VIA-Listen mitsamt H-Bits und FCS, verzögerte UA und getrennte T1-Fristen,
RNR in beiden Richtungen, den Abbau nach ausgeschöpftem N2 und einen
fehlgeschlagenen vorgelagerten UA-Sendeabschluss.

| Firmware-Build | Linker-Flash | Delta | Statischer DRAM bzw. RAM | Delta |
| --- | ---: | ---: | ---: | ---: |
| Heltec V3 BLE | 654.516 B | +208 B | 294.904 B | +1.400 B |
| Heltec V3 WLAN | 881.364 B | +224 B | 344.704 B | +1.400 B |
| ThinkNode M1 Companion | 508.840 B | +48 B | 226.400 B | 0 B |
| ThinkNode M1 Repeater | 304.824 B | +48 B | 92.188 B | 0 B |
| ThinkNode M1 Room Server | 298.788 B | +32 B | 91.804 B | +64 B |
| RAK4631 Forwarder | 298.108 B | +48 B | 106.076 B | +64 B |

Die Deltas beziehen sich auf `3c2ed78`. Der separat ausgewiesene
IROM wuchs um 2.096 B im BLE-Build und um 2.112 B im WLAN-Build.

## Drei-Heltec-Test mit XPacket

Das signierte BLE-Testimage hatte den SHA-256
`28510dc8cef2bba0d2691f9b1db572e73cdc984a033c2520ffbf47300f0d253e`.
USB 4 war die XPacket-Station `ZP10A-1` über DOSBox und WA8DED. USB 5 war
der Digipeater `ZP15R-7`. USB 8 war das Ziel `ZP10B-2` mit dem
Firmware-Link-Layer beim ersten Aufbau und anschließend mit einem
unabhängigen Python-KISS-Client zum gezielten Senden oder Auslassen von
UA. Nach der WA8DED-Initialisierung wurde das gemeinsame Rufzeichen für
USB 4 über die Companion-CLI gesetzt. XPacket hatte beim Start mehrere
kanalspezifische Rufzeichen geschrieben.

Der Funkversuch verwendete 869,525 MHz bei 62,5 kHz, SF8, CR 4/8 und
−9 dBm eingestellter Leistung. Das konfigurierte Sendeband war
869,4 bis 869,65 MHz mit 90 Promille Airtime.
[Bundesnetzagentur Vfg. 91/2025, Tabelle 3, Band 54](https://www.bundesnetzagentur.de/DE/Fachthemen/Telekommunikation/Frequenzen/Allgemeinzuteilungen/_DL/vfg91_2025.pdf?__blob=publicationFile&v=3#page=17)

| Test | Beobachtung |
| --- | --- |
| Aufbau | XPacket meldete `CONNECTED`. Beide Segmente des Digipeaters und der Firmware-Link der Zielstation waren aktiv. |
| Verzögerte Zielantwort | USB 8 empfing zwei nachgelagerte SABM mit gesetztem VIA-H und genau eine vorgelagerte UA. Der vorgelagerte Link blieb aktiv. Das per KISS gesendete UA der Zielstation öffnete anschließend das nachgelagerte Segment. |
| Unerreichbares Ziel | USB 8 ließ UA aus und empfing drei nachgelagerte SABM, eine vorgelagerte UA und danach den vorgelagerten DISC. XPacket meldete `DISCONNECTED`. Beide Segmente waren anschließend inaktiv. |
| Nutzdaten | USB 8 hörte den ursprünglichen I-Frame und eine RNR mit N(R) = 0. Der Digipeater sendete keine Kopie des I-Frames auf dem Zielsegment. Ein Poll-I-Frame von USB 8 mit PID `CF` erhielt in Gegenrichtung RNR mit F = 1 und N(R) = 0. |
| Disconnect | XPacket leitete DISC ein. Der Digipeater bestätigte und baute danach das Zielsegment mit einem eigenen DISC ab. Beide Endpunkte meldeten den Link als abgebaut. |
| MeshCore parallel | Je ein RAW-Frame von USB 4 und USB 8 erreichte bei beiden aktiven Segmenten die Gegenstation und den Digipeater bytegenau über BLE. |
| Transparenter Modus | USB 8 empfing einen UI-Frame und einen DISC jeweils als Original und als Wiederholung. Im KISS-Mitschnitt unterschied sich die Wiederholung vom Original nur im VIA-H-Bit. |

Der aktive Pfad im Funkversuch hatte einen VIA-Hop. Die Hosttests prüfen
zusätzlich einen Pfad mit Hops vor und nach dem Digipeater. Das lokale
Prüfprotokoll und die Funkmitschnitte liegen unter
`build-tests/sprint-15/hardware-xpacket.log` und
`build-tests/sprint-15/monitor.hex`.

Die vor dem Test gesicherten App-Images wurden auf allen drei Heltec V3
wiederhergestellt. Das Flashwerkzeug bestätigte alle drei Prüfsummen.
