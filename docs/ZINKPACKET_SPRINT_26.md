# ZInkPacket Sprint 26 – AX.25-TX-Pufferverwaltung

Basis ist `0ddf95a`. Die vier lokalen Links und acht intelligenten
Relaissegmente verwenden gemeinsam einen statischen Pool mit 24
TX-Einträgen. Der Dispatcher verwaltet die kodierten Funkaufträge
über denselben Funkpaket-Pool wie bisher.

## Kontingente und Freigabe

Jedes der zwölf Segmente hat Anspruch auf einen Eintrag. Dieser
Anspruch bleibt auch für einen freien Link-Platz reserviert, damit
bestehende Links einen neuen Link nicht blockieren. Zwölf weitere
Einträge stehen gemeinsam zur Verfügung. Ein Segment kann bei
MAXFRAME 7 höchstens sechs davon belegen. Die Vergabe erfolgt bei
Annahme des Frames. Solange die Zusatzplätze belegt sind, greift
der reservierte erste Eintrag weiterhin. MAXFRAME 1–7 bleibt pro
Segment wirksam.

WA8DED meldet bei erschöpftem Fenster oder Kontingent
`TNC BUSY - LINE IGNORED`. Ein solcher Frame bleibt in der
Verantwortung des Hosts. Das intelligente Relais hält bei
erschöpftem Kontingent den bereits angenommenen Frame in der
Eingangs-Mailbox und meldet RNR. Sein vorhandener Weiterleitungswecker
versucht die Übergabe erneut. Das funktioniert auch, wenn ein anderer
Link einen Platz freigibt. `get ax25.txpool` zeigt Gesamt- und
Zusatzbelegung. WA8DED `@B` bezieht sich wie zuvor auf den
Funkpaket-Pool.

Angenommene TX-Frames bleiben bei vorübergehendem Rückstau, RNR,
REJ und T1-Recovery erhalten. Die kumulative Quittung gibt nur den
bestätigten Präfix frei. Ein geordneter Disconnect wartet auf die
Quittung aller angenommenen Frames. Bei erzwungenem DISC, einem DISC
der Gegenstation oder endgültigem Linkfehler werden restliche Einträge freigegeben.
Eine Zustellgarantie über einen endgültig getrennten Link hinaus
besteht damit nicht. Sendet die Gegenstation bei offenem Fenster
einen SABM-Reset, signalisiert der Endpunkt DM und meldet dem Host
`LINK FAILURE`, bevor eine neue Verbindung möglich ist. Bereits
quittierte Empfangsdaten bleiben in der Endpunkt-Mailbox abrufbar.
[AX.25 2.2, §6.5 zum Verbindungszustand nach DM](https://files.tapr.org/tech_docs/AX25/AX25.2.2.pdf#page=53)

## RAM und Builds

Vergleich der vorhandenen Sprint-24-ELFs mit dem Sprint-26-Build
derselben Profile. Die Xtensa-Symbole ergeben 4.064 B für den Pool.
Lokale Linkbank und Relaisbank belegen jetzt 1.764 und 3.980 B,
zuvor 6.452 und 13.356 B. Zusammen mit dem TX-Pool ergibt das
10.000 B weniger statischen DRAM.

| Companion-Profil | Statischer RAM Sprint 24 | Statischer RAM Sprint 26 | Differenz | Freier Linker-RAM |
| --- | ---: | ---: | ---: | ---: |
| Heltec V3 BLE | 312.576 B | 302.576 B | −10.000 B | 78.096 B |
| Heltec V3 WLAN | 360.872 B | 350.872 B | −10.000 B | 29.800 B |
| ThinkNode M1 | 226.400 B | 226.400 B | 0 B | 35.744 B |

Beim Heltec steigt der vom Linker ausgewiesene Flash-Verbrauch um
64 B je Profil. IROM steigt um 432 B im BLE- und 384 B im WLAN-Build.
Der M1 bleibt bei 508.824 B Flash und baut ohne AX.25-Link-Funktion.
Die Werte betreffen statische Belegung. Stack- und Heap-Spitzen
wurden in diesem Sprint nicht gemessen.

## Hosttests

350 von 350 Tests bestanden regulär und mit ASan, UBSan und
LeakSanitizer. Die neuen Fälle belegen alle 24 Einträge, prüfen
die garantierte Aufnahme auf allen zwölf Segmenten und die Freigabe
nach kumulativem RR, SABM-Reset, DISC und TX-Fehler. Sie prüfen
außerdem, dass das Relais bei vollen Zusatzplätzen RNR meldet
und den wartenden Frame nach der Quittung eines unabhängigen Links
weiterleitet. Der WA8DED-Test prüft die Fehlermeldung beim Reset
sowie die weiter abrufbaren Empfangsdaten.

## Funkprüfung auf drei Heltec V3

Alle drei Geräte verwendeten den BLE-Companion-Build mit SHA-256
`459f0b5845b49d20db9aaed44c0e154112bbea39d4816b529935c1b8aba79630`.
Das Testprofil verwendete 869,525 MHz, 125 kHz Bandbreite, SF5,
CR 4/8, −9 dBm eingestellte Leistung und 90 Promille TX-Limit im
Band 869,4 bis 869,65 MHz. Der Heltec an USB 4 betrieb gleichzeitig
WA8DED-Endpunkte und den intelligenten Digipeater. USB 5 und USB 8
arbeiteten über KISS als skriptgesteuerte AX.25-Gegenstellen.

Im Parallelversuch nahmen drei WA8DED-Kanäle 7, 7 und 1 Frame an.
Bei zwölf belegten Zusatzplätzen wies der dritte Kanal eine weitere
Hostzeile mit Busy ab. Die Relaisseiten erhielten je ihren garantierten
Platz. Der zweite Vorwärtsframe blieb in der Eingangs-Mailbox, was
RNR auslöste. Der Gegenverkehr lief weiter. Nach RR/P beantwortete
der kontrollierte Peer den Poll mit RR/F und N(R)=0. Der Sender
wiederholte den ältesten Frame bytegenau. Das anschließende RR mit
N(R)=1 gab einen Zusatzplatz frei. Das Relais stellte den wartenden
Frame ohne erneute Einspeisung in sein Sendefenster. SABM-Reset und
DISC gaben anschließend sämtliche belegten Einträge frei.

Der Vollbelegungslauf stellte vier lokale Links und vier intelligente
Paare her. Zwei lokale Kanäle hielten je sieben, die übrigen zehn
Segmente je einen Frame. `get ax25.txpool` meldete 24 von 24 Einträgen
und 12 von 12 Zusatzplätzen. Eine weitere Hostzeile wurde abgewiesen.
Die Gegenstellen beantworteten T1-Polls mit RNR/F, damit die
Belegung während der Prüfung bestehen blieb. Ein erster Aufbauversuch
mit überlappenden Verbindungsaufbauten endete am Prüf-Timeout. Im
gezählten Lauf wurde jeder Paaraufbau einzeln bestätigt.
Vier direkte und vier geteilte DISC-Austausche führten zurück auf
null belegte TX-Einträge und null aktive Relaispaare.

Die Funk- und Hostmitschnitte liegen lokal in `build-tests/sprint-26/`
unter `wire.hex` und `wire-full.hex`. Die zugehörigen Prüfprotokolle
sind `hardware.log` und `hardware-full.log`.

Die ursprünglichen TX-Bänder wurden nach den Läufen zurückgelesen.
Für alle drei zurückgespielten App-Slots bestätigte esptool die
Schreibprüfsumme. USB 8 antwortete nach der WLAN-Adressvergabe
wieder über UART und Companion-TCP, während KISS-TCP gleichzeitig
eine Verbindung annahm.
