# ZInkPacket Review-Fix C

[Sprint 23](ZINKPACKET_SPRINT_23.md) führt für den hier beschriebenen
Idle-Abbau die T3-Erreichbarkeitsprüfung je Segment ein.

## WA8DED-Empfang nach DISC

Auf `d1d1ad2` leert `Ax25Link::finish()` beim Übergang zu DISC auch
das Empfangsfach. In der Reproduktion wartet das erste WA8DED-`D` auf
die Quittung des gesendeten I-Frames. In dieser Zeit nimmt der Endpunkt
einen I-Frame der Gegenstation an und quittiert ihn mit RR/F,
`N(R)=1`. Sobald die Gegenstation den ausstehenden I-Frame quittiert,
startet DISC und der quittierte Empfang verschwindet vor dem Host-Poll.

Der Link-Reset setzt Sequenzen, Timer und Flusskontrolle zurück. Das
Empfangsfach des Endpunkts bleibt bis zum Abruf über `G` erhalten,
auch nach einem erzwungenen oder von der Gegenstation eingeleiteten
Abbau. Ein neuer Link-Aufbau im selben Kanal oder eine Konfiguration
der lokalen Adresse verwirft den bisherigen Inhalt.
Relais-Empfangsfächer folgen weiterhin dem Zustand ihres Link-Paars.

## Idle-Abbau und Daten-Recovery

In der zweiten Reproduktion warten ein I-Frame und der erste
Recovery-Poll vor der Funkübertragung jeweils fünf Sekunden. Auf
`d1d1ad2` fällt die 30-Sekunden-Mindestfrist des Idle-Timers dadurch in
dieselbe Verarbeitung wie das Einreihen des zweiten Polls. Der
Idle-Abbau bricht den Poll ab. Mit `idle off` läuft die Recovery weiter.

Der Idle-Timer kann ein Paar erst schließen, wenn beide Segmente
ohne gepufferte Daten, anstehende Sendungen und ausstehende Polls
sind. RNR bei ausstehenden Daten bleibt Teil der Link-Recovery.
Nach erfolgreicher Recovery gilt die Frist ab dem letzten Fortschritt.
Nach terminalem T1/N2- oder TX-Fehler greift der reguläre
Release-Pfad für beide Segmente.

## Hosttests und Builds

`UNIT-WA8DED-012` prüft die exakte binäre `G0`-Antwort nach
geordnetem, erzwungenem und Remote-DISC. Der Abruf im getrennten
Zustand erzeugt keinen weiteren Funkframe. `UNIT-AX25-SEGMENT-018`
prüft dieselbe verzögerte Recovery mit acht Sekunden Idle-Frist
und mit `idle off`, einschließlich eines noch unbeantworteten Polls
nach einer Quittung ohne Final. `UNIT-AX25-SEGMENT-017` prüft RNR
über die alte Frist hinaus und die Freigabe nach N2, wenn der Peer
anschließend verstummt. `UNIT-AX25-SEGMENT-014` prüft die Freigabe
eines ruhigen Paars mit gesetztem Peer-Busy und leerem Puffer.

Die beiden neuen Regressionen schlugen auf `d1d1ad2` fehl.
Alle 334 Hosttests bestanden regulär und unter ASan/UBSan. Die
Sanitizer-Suite lief in der Sandbox mit deaktivierter Lecksuche und
außerhalb der Sandbox auch mit LeakSanitizer vollständig durch.

| Companion-Build | Linker-Flash | Statischer RAM | Änderung zu `d1d1ad2` |
| --- | ---: | ---: | --- |
| Heltec V3 BLE | 654.740 B | 299.472 B DRAM | Flash und DRAM gleich, IROM +48 B |
| Heltec V3 WLAN | 881.588 B | 349.272 B DRAM | Flash und DRAM gleich, IROM +48 B |
| ThinkNode M1 | 508.824 B | 226.400 B | Flash und RAM gleich, AX.25-Link in diesem Profil deaktiviert |

## Funkprüfung auf drei Heltec V3

USB 4 war zunächst der WA8DED-Endpunkt. USB 8 steuerte die
Gegenstation über KISS. Für die Relaisversuche arbeiteten USB 4 und 8
als KISS-Endpunkte und USB 5 als intelligentes Relais. Alle drei
Geräte nutzten den Heltec-V3-BLE-Build mit SHA-256
`5949f5edfa0ba0526a7d674d87eaef85e05fcfea6e2b62d5d0f5dc97877ee5f5`.
Das Testprofil verwendete 869,525 MHz, 62,5 kHz Bandbreite, SF8,
CR 4/8 und −9 dBm eingestellte Leistung. Das TX-Band lag bei
869,4 bis 869,65 MHz mit 90 Promille Airtime.

Bei geordnetem `D`, erzwungenem zweiten `D` und Remote-DISC
empfing die KISS-Gegenstation jeweils RR/F mit `N(R)=1`. Nach
DISC/UA und der WA8DED-Meldung `DISCONNECTED` lieferte `G0` die
Nutzdaten inklusive `00 c0 db ff` bytegenau. Der folgende `G`-Poll
meldete einen leeren Kanal.

Mit `idle 8` blieb das Paar über vier Recovery-Polls bestehen.
Der vierte Poll wurde am UART der Gegenstation 36,196 Sekunden nach
dem ersten I-Frame gelesen. Auf RR/F folgte die bytegenaue
Wiederholung des I-Frames. Nach RR mit `N(R)=1` schloss der
Idle-Timer beide Segmente. Das Relais meldete `active=0` und
`buffers=0`.

Der Kontrolllauf mit `idle off` zeigte dieselben vier Polls und die
bytegenaue Wiederholung nach RR/F. Nach der Quittung blieben beide
Segmente zehn weitere Sekunden verbunden. Ein vom KISS-Endpunkt
gesendetes DISC schloss das Paar.

Im Lauf mit einer stummen Gegenstation und `idle 8` sendete das
Relais beide N2-Polls. Nach dem letzten Antwort-Timeout erhielten
beide Endpunkte DISC und der Slot wurde freigegeben.

Die ursprünglichen TX-Band-Einstellungen wurden mit dem Test-Build
zurückgelesen. Anschließend wurden die drei gesicherten App-Slots
zurückgespielt und per Schreibprüfsumme verifiziert. USB 4 und 5
antworteten danach über BLE Companion mit dem ursprünglichen
Funkprofil. USB 8 meldete den Zephyr-Start am UART, blieb bei der
BLE-Suche unter seiner Testadresse jedoch unsichtbar.

Die Mitschnitte liegen lokal unter `build-tests/review-fix-c/` in
`hardware.log` und `wire.hex`.
