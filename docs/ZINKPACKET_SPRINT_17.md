# ZInkPacket Sprint 17 – Lokale Wiederholungen und Link-Abbau

Basis ist `f39b862`. Beide Link-Segmente haben eigene T1-, N2- und
Sequenzzustände. Beim Verlust eines I-Frames fragt der Sender auf
diesem Segment den Empfangsstand ab und wiederholt den Frame mit
derselben Sequenznummer. Beim Verlust eines RR bestätigt der nächste
gültige Poll/Final-Austausch den bereits empfangenen Frame. Der
Digipeater gibt eine wiederholte Nutzlast nur einmal an den
gegenüberliegenden Link weiter.

Bei einem endgültigen Datenfehler verwirft der Digipeater die Puffer
beider Segmente. Er versucht DISC auf beiden Segmenten mit dem
vorhandenen Abschluss per UA oder DM und den vorhandenen T1/N2-Grenzen.
Ist der gemeinsame Sendepool vorübergehend voll, ist auch die
Wartezeit für die Einreihung begrenzt. Danach kann ein neuer SABM ein
frisches Paar öffnen. [ADR 0023](adr/0023-ax25-segmented-digipeating.md)

## Hosttests und Firmware

318 von 318 Hosttests bestanden regulär und unter ASan/UBSan bei
deaktivierter Lecksuche. Die neuen Fälle prüfen für beide Richtungen
den lokalen Wiederanlauf nach einem verlorenen I-Frame, die
Wiedergewinnung einer Quittung per Poll/Final und den Ausschluss einer
doppelten Pufferübernahme. Der zweite Test erschöpft N2 jeweils auf
einem Segment, blockiert kurz die Sendepaketannahme und prüft beide
DISC, leere Puffer und den Neuaufbau.

Die regulären Firmware-Builds für Heltec V3 BLE und WLAN, ThinkNode
M1 Companion, Repeater und Room Server sowie RAK4631 Forwarder
waren erfolgreich. Der statische DRAM der Heltec-Profile stieg
gegenüber Sprint 16 um je 16 B, der separat ausgewiesene IROM um
je 176 B. Die anderen vier Builds belegten unverändert viel RAM
und Linker-Flash.

## Drei-Heltec-Test mit XPacket

USB 4 war XPacket unter DOSBox mit WA8DED und dem Rufzeichen
`ZP10A-1`. USB 5 war der Digipeater `ZP17R-7`. USB 8 war der
Firmware-Endpunkt `ZP10B-2` mit der Companion-CLI.

Das vorhandene Funkprofil blieb auf allen Geräten bei 869,525 MHz,
62,5 kHz, SF8, CR 4/8 und −9 dBm eingestellter Leistung. Das
konfigurierte Sendeband blieb 869,4 bis 869,65 MHz mit 90 Promille
Airtime.
[Bundesnetzagentur Vfg. 91/2025, Tabelle 3, Band 54](https://www.bundesnetzagentur.de/DE/Fachthemen/Telekommunikation/Frequenzen/Allgemeinzuteilungen/_DL/vfg91_2025.pdf?__blob=publicationFile&v=3#page=17)

Der Prüf-Build verwirft ausgewählte, FCS-gültige AX.25-Empfänge nach
dem Decoder. Er zählt I-Frames, Polls, DISC und die vom Dispatcher
verwendete Airtime bei jedem erfolgreichen Sendeabschluss. Die Werte
sind Firmware-Schätzwerte für tatsächlich abgeschlossene Sendungen.
Der Filter gleicht beide Übertragungsrichtungen und das VIA-H-Bit
mit der Rolle des empfangenden Geräts ab. So verbraucht eine auf
dem gemeinsamen Kanal mitgehörte Kopie vom anderen Segment
den Fehlerzähler nicht. Der Prüfcode läuft nur im separat
gebauten Testimage.

| Image | SHA-256 |
| --- | --- |
| Heltec BLE Produktion | `0232efa80598c0642c04af181add5ac3a93cbed7acace64f4f7cc13af8446a10` |
| Heltec BLE Funkversuch | `41f7871e3e37a8c8e0b0258e0f83318b8ef37b3b54f821606223d958ab276fcd` |

Alle vier Einzelverluste wurden nachgewiesen. Das betroffene Segment
wiederholte beim Verlust eines I-Frames genau diesen Frame. Beim
Verlust eines RR bestätigte Poll/Final den bereits empfangenen Frame.
Das jeweils andere Segment sendete genau einen I-Frame und keinen
Poll. Die Ziel-CLI las jede Nutzlast genau einmal.

Beim dauerhaften Verlust aller nachgelagerten I-Frames lagen beim
Digipeater ein ausstehender und ein wartender Frame. Nach N2 sendete
der Digipeater je einen DISC pro Segment. XPacket und Gegenstation
meldeten den Abbau und alle vier Pufferplätze waren frei. Der nächste
SABM öffnete ein neues Paar mit zurückgesetzten Sequenznummern und
genau einer neuen zugestellten Nutzlast.

Beim vollständigen Empfangsausfall auf USB 8 blieben auch Poll und
DISC unbeantwortet. Der Digipeater sendete nachgelagert drei DISC,
schloss beide lokalen Link-Kontexte innerhalb der vorhandenen
Grenzen und gab ihre Puffer frei. XPacket bestätigte den Abbau.
Auf dem stummen Gerät war während des Ausfalls keine
Abbaubestätigung möglich. Nach Freigabe des Empfangs bauten die
Stationen einen neuen Link auf. Die erste neue Nutzlast kam
bytegenau an, und die alte Nutzlast blieb verworfen.

Beim aktiven neuen Link erreichte je ein MeshCore-RAW-Frame die
Gegenstation und den Digipeater bytegenau über BLE. Der anschließende
reguläre Disconnect schloss beide Segmente. Im transparenten Modus
kamen UI und DISC als Original und als weitergeleitete Kopie an.
Ihre KISS-Bytes unterschieden sich jeweils nur im VIA-H-Bit.

## Wiederholungen und TX-Airtime

Die Gerätewerte geben in dieser Reihenfolge gesendete I-Frames,
davon I-Wiederholungen, gesendete Polls, gesendete DISC und die
geschätzte TX-Airtime aller Sendungen im jeweiligen Messfenster an.

| Fehlerfall | USB 4 | USB 5 | USB 8 |
| --- | ---: | ---: | ---: |
| Vorgelagert: I-Frame fehlt | 2 / 1 / 1 / 0 / 1362 ms | 1 / 0 / 0 / 0 / 1296 ms | 0 / 0 / 0 / 0 / 410 ms |
| Vorgelagert: RR fehlt | 1 / 0 / 1 / 0 / 918 ms | 1 / 0 / 0 / 0 / 1328 ms | 0 / 0 / 0 / 0 / 410 ms |
| Nachgelagert: I-Frame fehlt | 1 / 0 / 0 / 0 / 508 ms | 2 / 1 / 1 / 0 / 1836 ms | 0 / 0 / 0 / 0 / 820 ms |
| Nachgelagert: RR fehlt | 1 / 0 / 0 / 0 / 508 ms | 1 / 0 / 1 / 0 / 1328 ms | 0 / 0 / 0 / 0 / 820 ms |
| Nachgelagert: alle I-Frames fehlen | 2 / 0 / 0 / 0 / 1394 ms | 3 / 2 / 2 / 2 / 3888 ms | 0 / 0 / 0 / 0 / 1230 ms |
| Nachgelagert: kein Empfang | 1 / 0 / 0 / 0 / 918 ms | 1 / 0 / 2 / 4 / 3378 ms | 0 / 0 / 0 / 0 / 0 ms |

Die geräteweisen Rohzähler mit zusätzlicher Aufschlüsselung nach
Sende- und Rückrichtung stehen in
`build-tests/sprint-17/hardware-xpacket.log`. Das zugehörige
WA8DED-Protokoll liegt in `build-tests/sprint-17/xpacket-uart.hex`.

Die vor dem Versuch gesicherten App-Images wurden auf allen drei
Heltec V3 wiederhergestellt. Das Flashwerkzeug bestätigte alle
Schreibprüfsummen. Das bestehende Test-Funkprofil blieb erhalten.
