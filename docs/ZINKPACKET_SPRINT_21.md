# ZInkPacket Sprint 21 – WA8DED-Monitor

## Hostmode

`M UISC` stellt den Monitor ein. `U` wählt UI-Frames, `I` nummerierte
I-Frames und `S` Steuerframes einschließlich RR, RNR, REJ, SABM, UA und
DISC. Mit `C` bleibt der Monitor auch bei einer lokalen Verbindung
aktiv. `M` fragt die Auswahl ab. `M N` schaltet den Monitor aus.
Nach dem Wechsel von KISS zu WA8DED ist der Monitor zunächst aus.
[TheFirmware 2.6, Befehl M](https://ralfzimmermann.de/tf26_2.html)

Die TNC-Voreinstellung von XPacket 1.81b8 enthält `M UISC`. XPacket
interpretiert im klassischen Poll die WA8DED-Codes 4, 5 und 6. `G` und `G0` auf
Kanal 0 liefern genau einen Berichtsteil pro Anfrage. Auf einen
nullterminierten Header mit Code 5 folgt beim nächsten Datenpoll die
binäre Nutzlast mit Code 6. Das Längenbyte enthält die Nutzdatenlänge
minus eins. Ein Frame ohne Nutzdaten liefert nur den Header mit Code 4.
`L` auf Kanal 0 zählt die noch ausstehenden Monitorframes.
[WA8DED Host Mode User’s Guide, Kapitel 4, 6 und 7](https://www.ir3ip.net/iw3fqg/doc/wa8ded.htm)
· [XPacket-TNC-Voreinstellung](https://github.com/DeltaLima/Xpacket/blob/77d78cd8587302956aaa46f9a5ae7fe1031ad16a/XPACKSET.PAS#L951)
· [XPacket-Parser für Code 4 bis 6](https://github.com/DeltaLima/Xpacket/blob/77d78cd8587302956aaa46f9a5ae7fe1031ad16a/XPIO.PAS#L1067)

Die Kopfzeile enthält Absender, Ziel und VIA-Pfad. Ein Stern am letzten
bereits wiederholten Hop markiert den Fortschritt im Pfad. `I25` steht
für `N(S)=2` und `N(R)=5`, `RR5` für `N(R)=5`. `P` und `F`
unterscheiden gesetztes Poll und Final anhand der AX.25-C-Bits.
`P/F` steht für ein gesetztes Bit bei uneindeutiger C-Bit-Kombination.
Die Kopfzeile zeigt die PID, wenn vorhanden, und die lokale Richtung
`rx` oder `tx`. Die Nutzdaten kommen bytegenau über Code 6.
Die Zuordnung des Kontrollfelds folgt dem vorhandenen AX.25-Decoder.
Bei ohne Linkkontext mehrdeutigen Modulo-128-I-Frames gilt dessen
Modulo-8-Interpretation.

## Puffer und Funkpfad

Der Dispatcher meldet gültigen AX.25-Empfang vor der Zuweisung an KISS,
Relais oder Link-Endpunkt. Auf der Sendeseite meldet TX_DONE den
tatsächlich gesendeten Frame mit dem jeweiligen VIA-H-Bit. Der FIFO
enthält vier Framekopien im WA8DED-Adapter. Bei vollem FIFO werden neue
Monitorbeobachtungen verworfen. Ein mit Code 5 angekündigter Datenteil
behält seinen Platz bis zum Abruf, auch bei einer Änderung per `M`.
Die UART-Verarbeitung prüft den Platz für die komplette Antwort.
Der Monitor beansprucht keine Pakete aus dem Funkpool und erzeugt
keine Sendung oder AX.25-Flusskontrolle.

## Hosttests und Builds

`UNIT-WA8DED-013` bis `-015` prüfen Header, Pfad, Richtung, P/F,
Sequenzen, binäre Datenteile, Filter, Kanaltrennung, FIFO-Überlauf und
UART-Rückstau. Die Dispatcher-Tests ergänzen die Prüfung von RX mit
gültiger FCS, geänderten VIA-Bits, TX_DONE und fehlgeschlagener
Übertragung bei gleichzeitig fortlaufender MeshCore-Verarbeitung.
Alle 337 Hosttests bestanden regulär und unter ASan/UBSan mit
LeakSanitizer.

| Companion-Build | Linker-Flash | Statischer RAM | Änderung zu `c98c79b` |
| --- | ---: | ---: | --- |
| Heltec V3 BLE | 654.916 B | 300.824 B DRAM | Flash +176 B, DRAM +1.352 B, IROM +1.392 B |
| Heltec V3 WLAN | 881.588 B | 349.272 B DRAM | Flash und DRAM gleich, IROM +16 B |
| ThinkNode M1 | 508.824 B | 226.400 B | Flash und RAM gleich |

## Funkprüfung mit XPacket und drei Heltec V3

XPacket 1.81b8 mit SHA-256
`8968f2aa0bae484eb883d0110512c4c369a3b38b93a7f390ca34b2fcd076dd1f`
lief in DOSBox mit einem unveränderten seriellen Bytestrom zum
WA8DED-UART auf USB 4 bei 115200 Baud und 8N1.
USB 5 war das Relais `ZP20R-7` mit eigener WA8DED-Abfrage.
USB 8 war die Gegenstation `ZP10B-2` und erzeugte vor dem Connect
den UI-Testframe über KISS. Alle Geräte verwendeten den BLE-Companion
mit SHA-256 `fa7a87b86c0d4a38fe6ecaa523bd259c499081f0edc68dbca2b6cc935c852b58`.
Das Testprofil verwendete 869,525 MHz, 62,5 kHz Bandbreite, SF8,
CR 4/8 und −9 dBm eingestellte Leistung. Das TX-Band lag bei
869,4 bis 869,65 MHz mit 90 Promille Airtime.

| Relaismodus | WA8DED-Anfrage-Antwort-Paare | Code 4 | Code 5 | Code 6 |
| --- | ---: | ---: | ---: | ---: |
| Transparent | 711 | 13 | 6 | 6 |
| Intelligent | 804 | 14 | 6 | 6 |

`M UISC` ging in beiden Läufen als `00 01 05 4d 20 55 49 53 43`
über den UART. Die Antwort war jeweils `00 00`. XPacket zeigte den
UI-Frame einmal mit unmarkiertem VIA und einmal mit
`ZP20R-7*`. Die Monitoransicht zeigte auch `SABM P`, `UA F`,
`RR1`, `DISC P` und beide I-Frame-Nutzlasten. Die verbundenen
Nutzdaten auf Kanal 1 kamen in beide Richtungen bytegenau an.
Auf USB 5 erfasste der Monitor die empfangenen und gesendeten I-Frames.
Beim transparenten Lauf blieb die Zahl intelligenter Paare bei null.
Beim intelligenten Lauf meldete USB 5 während des Transfers
`up=up down=up`.

### XPacket-Meldung „Invalid Command“

Die Auswertung korreliert alle 1.515 binären Anfragen und Antworten
vom ersten Hostmode-Kommando bis zur erfolgreichen Antwort auf
`JHOST0`. In beiden Läufen kommen genau zwei Antworten mit dem
Text `INVALID COMMAND` vor. Die Uhrzeiten beziehen sich auf die
Anfrage und sind in MEZ angegeben.

| Relaismodus | Uhrzeit MEZ | Kanal | Kommando |
| --- | --- | ---: | --- |
| Transparent | 10:05:15.262268 | 0 | `U 0` beim Start |
| Transparent | 10:05:59.999658 | 0 | `U 1 Sri, Terminal im DOS.` beim Beenden |
| Intelligent | 10:06:26.455121 | 0 | `U 0` beim Start |
| Intelligent | 10:07:16.622307 | 0 | `U 1 Sri, Terminal im DOS.` beim Beenden |

Der Startbefehl steht im Mitschnitt als `00 01 02 55 20 30`.
Der Beendigungsbefehl beginnt mit `00 01 18 55 20 31 20`, gefolgt vom
Verbindungstext. Beide erhalten `00 02` und den nullterminierten
Fehlertext. XPacket verwendet hierfür die voreingestellten Init- und
Deinit-Befehle für den Unattended-Modus. `Wa8dedHost::handlePacket()`
weist das bislang nicht implementierte `U` weiterhin mit Code 2 zurück.
[XPacket-Init und -Deinit](https://github.com/DeltaLima/Xpacket/blob/77d78cd8587302956aaa46f9a5ae7fe1031ad16a/XPACKSET.PAS#L959)
· [TheFirmware 2.6, Befehl U](https://ralfzimmermann.de/tf26_2.html)

Der erweiterte Poll auf Kanal 255 und ein `I` auf Kanal 5 erhielten
jeweils `INVALID CHANNEL`. Die Bestätigung für `M UISC` war in beiden
Läufen `00 00`. Die 151 beziehungsweise 184 `G`-Abfragen auf Kanal 0
erhielten keine Code-2-Antwort.

[Sprint 22](ZINKPACKET_SPRINT_22.md) ordnet die Kanal-5-Sondierung ein
und zeigt, warum der DOSBox-Transport im Sprint-21-Mitschnitt das
führende `ff` auf Kanal 255 verdoppelte.

### Rückstau

Bei pausierter Kanal-0-Abfrage beobachtete der unabhängige KISS-Empfänger
sechs UI-Frames über Funk. `L` meldete vier wartende Monitorframes.
Bei weiterhin vollem FIFO empfingen beide BLE-Companions das
MeshCore-RAW-Paket bytegenau. Die nachfolgenden Monitorpolls lieferten
die ersten vier binären Nutzlasten in Empfangsreihenfolge und
meldeten dann einen leeren Puffer.

Nach den Versuchen wurden die ursprünglichen TX-Band-Einstellungen
zurückgelesen. Die drei gesicherten App-Slots wurden zurückgespielt und
per Schreibprüfsumme verifiziert.

Die lokalen Mitschnitte unter `build-tests/sprint-21/` enthalten
`transparent.hex`, `intelligent.hex` und die getrennten Relais-Polls.
`decoded.txt` ordnet die Code-6-Antworten ihren Code-5-Headern zu.
Unter `client/` liegen die XPacket-Bildschirmfotos
`transparent-connected.png` und `intelligent-connected.png`.
