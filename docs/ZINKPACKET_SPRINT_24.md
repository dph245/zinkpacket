# ZInkPacket Sprint 24 – AX.25 MAXFRAME

## Verhalten

WA8DED `O` liest und setzt das Sendefenster von 1 bis 7 I-Frames.
`O2` und `O 2` sind gleichwertig. Kanal 0 enthält die Vorgabe. Ein
Verbindungskanal übernimmt sie nach dem Trennen und kann vor oder
während des Links einen eigenen Wert setzen. Beim Booten gilt 1.
`L` zählt angenommene, noch ungesendete und gesendete, noch nicht
quittierte Frames getrennt.
[TheFirmware 2.6, Befehl O](https://ralfzimmermann.de/tf26_2.html)

Jedes Segment hält PID und Nutzdaten bis zur kumulativen Quittung.
N(R) umfasst nur erfolgreich gesendete Frames und gilt modulo 8.
RNR bestätigt den gültigen Präfix und hält weitere I-Frames an. RR
nach RNR, REJ und ein bereites Final auf einen T1-Poll setzen beim
ersten offenen N(S) fort. T1 misst ab TX_DONE für den ältesten
offenen Frame. Eine kumulative Quittung mit Fortschritt setzt die
Frist für verbleibende gesendete Frames neu. T3 bleibt bei
ausstehenden Daten oder offener Abfrage ausgesetzt.
[AX.25 2.2, §§4.2.3–4.2.4, 4.3.2, 4.4.5 und 6.7.2.3](https://files.tapr.org/tech_docs/AX25/AX25.2.2.pdf)

`set ax25.digi.maxframe N` stellt das Limit für jedes intelligente
Segment ein, wenn kein Relaispaar aktiv ist. Sende- und Empfangsfolgen,
Quittungen, RNR und Recovery laufen pro Segment. Ein volles
Ausgangsfenster lässt höchstens einen weiteren Frame in der
Eingangs-Mailbox stehen. Das Relais meldet dafür RNR mit dem nächsten
erwarteten N(R). Gegenverkehr kann
das andere Fenster weiter nutzen. Der Dispatcher verfolgt weiterhin
einen Funkauftrag pro Segment.

## Hosttests und Builds

347 von 347 Hosttests bestanden regulär und mit ASan, UBSan und
LeakSanitizer. Neue Fälle prüfen die kumulative Quittung über den
Überlauf, die Grenzen zwischen ungesendet und gesendet, Teilquittungen
während der Wiederholung, unveränderte Nutzdaten, RNR und REJ, den
ältesten T1 bei wartendem oder laufendem Folge-TX, Dispatcher-Rückstau,
das geordnete DISC nach einer Fensterverkleinerung und unabhängigen
Relais-Gegenverkehr. Der WA8DED-Test prüft zusätzlich Kanal 0,
kanalbezogene Werte und die Rückkehr zur Vorgabe nach Remote-DISC.

Vergleich mit den Sprint-23-ELF-Builds derselben Profile, Basis
`b16e5ba`.

| Companion-Profil | Linker-Flash | Statischer RAM | Delta Flash / statischer RAM / IROM |
| --- | ---: | ---: | ---: |
| Heltec V3 BLE | 655.028 B | 312.576 B DRAM | +112 / +11.568 / +1.184 B |
| Heltec V3 WLAN | 881.700 B | 360.872 B DRAM | +112 / +11.568 / +1.088 B |
| ThinkNode M1 | 508.824 B | 226.400 B | 0 / 0 / 0 B |

Die statische Reserve entspricht 964 zusätzlichen Bytes pro Segment
bei vier lokalen Endpunkt- und acht Relais-Segmenten. Sie steht auch
mit Fenstergröße 1 bereit. Die Sendedaten bleiben im statischen Ring.
Das WLAN-Profil hat laut Linker noch 19.800 B in der DRAM-Region.
Peak-Stack und Heap zur Laufzeit wurden nicht gemessen. WLAN und M1
wurden gebaut. Die Funkprüfung lief mit dem Heltec-BLE-Profil.

## Funkprüfung auf drei Heltec V3

Der getestete BLE-Companion-Build hat die SHA-256
`591a7be24989dc0d15b69ac6e6069ab947aaaf59fcbf28854462b8fb0e7b6a73`.
USB 4 war der WA8DED-Endpunkt, USB 8 die skriptgesteuerte
KISS-Gegenstation und USB 5 der passive Funkbeobachter. Für die
Relaisprüfung wurde USB 5 als intelligenter Digipeater zwischen den
beiden KISS-Stationen betrieben. Beide Versuche verwendeten 869,525 MHz,
125 kHz Bandbreite, CR 4/8, −9 dBm eingestellte Leistung und
90 Promille TX-Limit im Band 869,4 bis 869,65 MHz. Der direkte Link
lief mit SF7, das Relais mit SF5. Im SF7-Vorlauf erreichte der
älteste offene Relais-Frame die T1-Frist, bevor die Testfolge mit
einer separaten Eingangsquittung pro Frame das Siebenerfenster
füllen konnte.

Beim direkten Link prüfte der KISS-Peer pro Fenstergröße zunächst
acht I-Frames mit je zwei Nutzbytes, den Überlauf von 7 auf 0 und die
Ablehnung einer zusätzlichen Hostzeile bei vollem Fenster. Er
quittierte jeweils erst am Ende des Fensterblocks. Im Verlustlauf
verwarf die Gegenstellenlogik den ersten Funkframe für ihre
AX.25-Empfangsfolge. Bei Fenster 1 fehlte daher eine Quittung bis
zum RR/P. Bei Fenster 2 und 7 beantwortete der Peer die folgende
Sequenzlücke mit REJ. Alle noch offenen I-Frames wurden mit ihren
ursprünglichen Sequenznummern und Nutzdaten wiederholt. Danach
bestätigte RNR alle bis auf den letzten Frame. Ein RNR/F hielt die
Gegenstelle im Busy-Zustand. Erst RR gab den letzten Frame zur
Wiederholung frei. Der Verlust wurde oberhalb des Modems injiziert.

### Airtime im verlustfreien Direktlauf

| MAXFRAME | I-Frames | RR | Geschätzte TX-Airtime beider Stationen |
| ---: | ---: | ---: | ---: |
| 1 | 8 | 8 | 1.568 ms |
| 2 | 8 | 4 | 1.192 ms |
| 7 | 8 | 2 | 1.004 ms |

USB 5 erfasste die Frames über Funk. Die Airtime ist mit der
Firmware-Formel `LoRaRadio::getEstAirtimeFor()` aus den beobachteten
Längen einschließlich zweier AX.25-FCS-Bytes berechnet. Bei diesem
Profil ergeben sich 102 ms pro I-Frame und 94 ms pro RR. Der
Vergleich umfasst nur Daten und Quittungen bei identischer
Nutzlast. Verbindungsaufbau, Abbau, CAD, TX-Pausen und Wiederholungen
sind nicht eingerechnet.

### Intelligentes Relais

Für MAXFRAME 1, 2 und 7 hielt USB 8 seine Quittungen zurück, bis
auf dem Ausgangssegment genau ein, zwei oder sieben I-Frames
offen waren. Jeweils ein weiterer Frame blieb in der Eingangs-Mailbox
und führte zu RNR an USB 4. USB 8 sandte während des Rückstaus einen
I-Frame in Gegenrichtung. USB 4 empfing und quittierte ihn mit einer
unabhängigen Sequenz, während das Ausgangsfenster voll blieb.
Das anschließende kumulative RR von USB 8 gab den wartenden Frame frei.
Nach dessen Bestätigung meldete der Digipeater null belegte Puffer.
DISC und UA räumten das Relaispaar nach jedem Lauf vollständig ab.

Die lokalen Nachweise liegen unter `build-tests/sprint-24/`.
`wire.hex` enthält die AX.25-Frames und die bidirektionalen
WA8DED-Transaktionen. `hardware.log` enthält die Funktestresultate.
Vor dem Zurückspielen der drei App-Partitionen wurden die
ursprünglichen TX-Bänder zurückgelesen. Esptool bestätigte die
Schreibprüfsumme jeder wiederhergestellten Partition.
