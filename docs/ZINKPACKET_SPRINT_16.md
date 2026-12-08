# ZInkPacket Sprint 16 – Segmentierte AX.25-Datenübertragung

Basis ist `81c7c2f`. Ein intelligenter Digipeater leitet I-Frames in
beiden Richtungen weiter, sobald beide Segmente aufgebaut sind. Er
quittiert den Eingang erst nach dem Kopieren von PID und Nutzdaten in
den Empfangspuffer. Die Gegenrichtung übernimmt den Frame anschließend
in ihren eigenen Sendepuffer und vergibt ihre eigene Sequenznummer.

Pro Richtung gibt es höchstens einen wartenden Frame im Eingangspuffer
und einen ausstehenden Frame im Sendepuffer. Ein voller Eingangspuffer
signalisiert RNR mit dem aktuellen N(R). Nach der Übernahme in den
Sendepuffer gibt RR den Eingang wieder frei. Wiederholte I-Frames
erzeugen keinen zweiten Puffereintrag. Die Link-Puffer liegen im RAM
und gelten für ihre jeweilige Sitzung. Eine Quittung bestätigt die
Übernahme auf dem jeweiligen Segment. [ADR 0023](adr/0023-ax25-segmented-digipeating.md)

Die maximale I-Frame-Größe richtet sich nach dem bestehenden Funklimit
von 184 Byte einschließlich Adressen, VIA, Steuerbyte, PID und FCS.
Ein I-Frame mit einem VIA-Hop und einem Byte PID kann bis zu 159 Byte
Nutzdaten tragen. Größere Frames werden ohne Quittung verworfen.
Transparentes Digipeating bleibt die Voreinstellung nach dem Neustart.

## Hosttests und Firmware

316 von 316 Hosttests bestanden regulär und unter ASan/UBSan bei
deaktivierter Lecksuche. Die neuen Fälle prüfen unabhängige
Sequenznummern und RR/RNR/REJ, Duplikaterkennung, die Reihenfolge bei
Rückstau, einen zweibyteigen PID, leere Nutzdaten, die Funkgrößengrenze
und die Wiederaufnahme nach einem vorübergehend vollen Sendepaketpool.

Im ersten Rückstautest wurden alle vier Zeilen am Ziel gelesen. Die
XPacket-Seite meldete danach einen Linkfehler. Der erste I-Frame nach
zwei Busy-Abfragen erbte deren ausgeschöpftes Wiederholungsbudget und
verlor bei ausbleibender Quittung seine eigenen Wiederholungsversuche.
Der Link-Layer setzt das Budget jetzt beim tatsächlichen ersten
Sendeabschluss eines I-Frames zurück. Dies ist als eigener Hosttest
abgedeckt.

| Firmware-Build | Linker-Flash | Statischer DRAM bzw. RAM | RAM-Delta |
| --- | ---: | ---: | ---: |
| Heltec V3 BLE | 654.516 B | 294.960 B | +56 B |
| Heltec V3 WLAN | 881.364 B | 344.760 B | +56 B |
| ThinkNode M1 Companion | 508.840 B | 226.400 B | 0 B |
| ThinkNode M1 Repeater | 304.824 B | 92.188 B | 0 B |
| ThinkNode M1 Room Server | 298.788 B | 91.804 B | 0 B |
| RAK4631 Forwarder | 298.108 B | 106.076 B | 0 B |

Die Deltas beziehen sich auf `81c7c2f`. Die Linker-Flash-Belegung der
sechs Builds entspricht Sprint 15. Der zusätzlich
ausgewiesene IROM wächst um 288 B im BLE-Build und um 368 B im WLAN-Build.

## Funkprüfung mit XPacket

USB 4 war XPacket unter DOSBox mit WA8DED und dem Rufzeichen
`ZP10A-1`. USB 5 war der Digipeater `ZP16R-7`. USB 8 war der
Firmware-Endpunkt `ZP10B-2` mit der Companion-CLI. Das abschließend
geprüfte BLE-Image hatte den SHA-256
`05164239bfd69255628b03374ce944a7e727bd9349e69b795f33b58e56885320`.

Der Funkversuch verwendete 869,525 MHz bei 62,5 kHz, SF8, CR 4/8 und
−9 dBm eingestellter Leistung. Das konfigurierte Sendeband war
869,4 bis 869,65 MHz mit 90 Promille Airtime.
[Bundesnetzagentur Vfg. 91/2025, Tabelle 3, Band 54](https://www.bundesnetzagentur.de/DE/Fachthemen/Telekommunikation/Frequenzen/Allgemeinzuteilungen/_DL/vfg91_2025.pdf?__blob=publicationFile&v=3#page=17)

| Test | Beobachtung |
| --- | --- |
| Bidirektionale Daten | XPacket sendete eine Zeile, die die Ziel-CLI bytegenau las. In Gegenrichtung kam die Antwort bytegenau im WA8DED-Datenrecord von XPacket an. Ein separater Vorlauf mit derselben Weiterleitung prüfte auch `00 C0 DB FF` auf dem Rückweg. |
| Rückstau | USB 8 ließ seinen Empfangspuffer ungelesen. Anschließend hielt der Digipeater je einen weiteren Frame im Sende- und im Empfangspuffer. Die XPacket-Seite zeigte `va=4 busy=1`. Eine weitere Zeile blieb mit `pending=1` ausstehend. |
| Wiederaufnahme | Nach Freigabe am Ziel kamen die vier Testzeilen in Eingabereihenfolge genau einmal an. Der Sender meldete `vs=5 va=5 pending=0 busy=0`. |
| Disconnect | XPacket meldete `DISCONNECTED`. Beide Link-Segmente und der Ziel-Endpunkt wechselten nach Down. |
| MeshCore parallel | Je ein RAW-Frame von USB 4 und USB 8 erreichte bei aktiver AX.25-Verbindung die Gegenstation und den Digipeater bytegenau über BLE. |
| Transparenter Modus | USB 8 empfing einen UI-Frame und einen DISC als Original und als Wiederholung. Die KISS-Bytes unterschieden sich jeweils nur im VIA-H-Bit. |

Das lokale Prüfprotokoll und die Mitschnitte liegen unter
`build-tests/sprint-16/hardware-xpacket.log`,
`build-tests/sprint-16/digi-ingress-kiss.hex` und
`build-tests/sprint-16/xpacket-uart.hex`.

Die Vor-Test-App-Images wurden auf allen drei Heltec V3 wiederhergestellt.
Das Flashwerkzeug bestätigte alle drei Prüfsummen. Der reguläre
Funkversuch endete mit abgeschaltetem Digipeating. Das gespeicherte
Test-Funkprofil mit −9 dBm und 90 Promille Airtime blieb auf den
Geräten erhalten.
