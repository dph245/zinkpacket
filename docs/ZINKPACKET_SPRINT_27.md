# ZInkPacket Sprint 27 – AX.25-Link-Kapazität

Basis ist `2f1252b`. Ein Companion mit AX.25-Link-Funktion kann
gleichzeitig acht lokale Links und acht intelligente Relaispaare
halten. Die Relaispaare belegen je zwei Segmente. Der separate
AX.25-TX-Pool stellt jedem der insgesamt 24 Segmente einen
garantierten Eintrag bereit. Weitere 24 Einträge können bis zum
jeweils eingestellten MAXFRAME ausgeliehen werden.

Der Dispatcher verwaltet 8 lokale TX-Slots, 16 verfolgte Relais-TX,
16 Relaisantworten und einen Ablehnungsslot. Die Slot-Tabelle
identifiziert Funkaufträge und TX-Ergebnisse. Der gemeinsame
32er-Funkpaket-Pool, die Relais-Zulassungsreserve von vier Paketen,
CAD und Airtime-Abrechnung gelten weiter. Ein neunter lokaler
Verbindungsversuch oder ein neuntes Relaispaar erhält DM, sofern der
Funkauftrag angenommen wird.

WA8DED verwendet Kanäle 1–8 für Links und Kanal 0 für den Monitor.
`Y` meldet 8. Das erweiterte `G` auf Kanal 255 codiert ausstehende
Meldungen der acht Links als Bytes 2 bis 9. Kanal 9 liefert als
direkt adressierter Hostkanal `INVALID CHANNEL`. Auch die
Kommandozeilenabfrage `get ax25.digi.link [1-8]` deckt die ganze
Relaisbank ab.

## RAM und Builds

Vergleich der Sprint-27-ELFs mit Sprint 26 bei identischen
Companion-Profilen. Die DRAM-Linkerregion umfasst bei beiden
Heltec-Profilen 380.672 B.

| Profil | Statischer RAM Sprint 26 | Statischer RAM Sprint 27 | Differenz | Freier Linker-RAM |
| --- | ---: | ---: | ---: | ---: |
| Heltec V3 BLE | 302.576 B | 312.992 B | +10.416 B | 67.680 B |
| Heltec V3 WLAN | 350.872 B | 360.984 B | +10.112 B | 19.688 B |
| ThinkNode M1 | 226.400 B | 226.400 B | 0 B | 35.744 B |

Die Xtensa-Symbole ergeben 4.064 B zusätzlich für den nun
8.128 B großen AX.25-TX-Pool, 1.760 B für vier weitere lokale
Link-Kontexte, 3.968 B für vier weitere Relaispaare und 320 B für
20 weitere Dispatcher-Slots. Im BLE-Profil kommen 304 B für die
vier zusätzlichen WA8DED-Kanalstatus hinzu. Der Funkpaket-Pool
belegt in beiden Builds weiterhin 8.448 B. Beide Heltec-Builds
behalten 120 Kontakte und 256 Offline-Nachrichten.
Linker-Flash steigt je Heltec-Profil um 48 B. Stack- und
Heap-Spitzen wurden in diesem Sprint nicht gemessen.

## Hosttests

350 von 350 Fällen bestanden regulär und mit ASan, UBSan und
LeakSanitizer. Die Kapazitätsfälle belegen 48 TX-Einträge auf
24 Segmenten, prüfen die Rückgabe des letzten Bitmap-Eintrags und
die Annahme eines reservierten Eintrags trotz voller Zusatzquote.
Weitere Fälle prüfen den neunten lokalen Peer und das neunte
Relaispaar, die obersten Dispatcher-Slots, die Funkreserve für
MeshCore und WA8DED-Status und Nutzdaten auf Kanal 8.

## Funkprüfung auf drei Heltec V3

Alle drei Geräte verwendeten für den Funkversuch das signierte
Heltec-V3-BLE-Image mit SHA-256
`6e5e1f4e1e03825d69761405ce875acb2d698ee490341fff7f14d13b7b11223f`.
USB 4 war WA8DED-Endpunkt und intelligenter Digipeater. USB 5 und
USB 8 bildeten die KISS-Gegenstellen mit getrennten Rufzeichen.
Das Funkprofil verwendete 869,525 MHz, 125 kHz Bandbreite, SF5,
CR 4/8, −9 dBm eingestellte Leistung und das TX-Limit von
90 Promille im Band 869,4 bis 869,65 MHz.

- **Kapazität.** Acht lokale und acht intelligente Verbindungen
  standen gleichzeitig. Beide neunten Verbindungsversuche erhielten
  DM. WA8DED `Y` und `G` auf Kanal 255 meldeten alle acht
  Kanäle. Der direkte Zugriff auf Kanal 9 lieferte `INVALID CHANNEL`.
- **Puffer.** Vier lokale Links belegten je sieben TX-Einträge.
  Vier weitere lokale Links und alle 16 Relaissegmente belegten je
  einen. Bei 48 von 48 belegten Einträgen wurde ein weiterer
  Host-Frame abgewiesen. Relaispaar 8 nahm einen weiteren Frame in
  die Eingangs-Mailbox auf und meldete RNR. Ein kumulatives RR
  auf lokalem Link 1 gab einen Zusatzplatz frei. Der wartende
  Frame wurde aus der Mailbox mit unverändertem Inhalt gesendet.
- **MeshCore.** Bei 48 von 48 belegten AX.25-TX-Einträgen lief je
  ein MeshCore-RAW-Frame über BLE Companion in beide Funkrichtungen
  bytegenau durch. Die Poolbelegung blieb dabei 48.
- **Recovery.** Link 8 erhielt auf seinen T1-Poll ein RR/F mit
  N(R)=0 und wiederholte den offenen I-Frame bytegenau. Nach RR
  mit N(R)=1 war sein Fenster frei. Link 7 hielt seinen Frame
  ohne Wiederholung, und Relaispaar 8 behielt seine Belegung.

Der Lauf mit allen oben genannten Ergebnissen endete beim
anschließenden DISC-Abbau mit einem Prüf-Timeout. Ein Folgelauf
bestätigte erneut Vollbelegung und MeshCore-Verkehr. Dort blieb die
erwartete Relaisweiterleitung in der Folgeprüfung aus. Im gezielten
Abbaulauf erschien bereits der erste per KISS eingereihte
Relais-I-Frame nicht im Gegenstellenmitschnitt. Die Funkprüfung ließ
den vollständigen DISC-Abbau bei Vollbelegung offen. Der Hosttest
prüft gemeinsam 48 belegte Einträge und deren Freigabe per DISC,
SABM-Reset und TX-Fehler. Die Praxisnachweise für Kapazität, Rückstau
und getrennte Recovery stammen aus dem ersten Lauf.

Die lokalen Mitschnitte liegen unter `build-tests/sprint-27/`.
`hardware-overlap-disc.log` und `wire-overlap-disc.hex` enthalten
den ersten Lauf, `hardware-overlap-ready.log` und
`wire-overlap-ready.hex` den Folgelauf. `hardware.log` und
`wire-full.hex` enthalten den gezielten Versuch zum Abbau.

## WLAN am Gerät

USB 8 bootete zusätzlich mit dem Sprint-27-WLAN-Image
`2abe7e415087c99ac58afc510ac7165dbfab5f402b72c4bf4fe9a60f0051ab8f`.
Die UART-CLI meldete 48 TX-Einträge und acht Relaisplätze.
Companion TCP 5000 beantwortete die Geräteabfrage, während KISS
TCP 8001 gleichzeitig eine Verbindung annahm. Die Prüfung nutzte
das vorhandene WLAN und setzte keinen LoRa-Funkauftrag ab.

Die drei gesicherten App-Slots wurden wiederhergestellt und ihre
Schreibprüfsummen verifiziert. USB 8 antwortete anschließend auf
UART und Companion-TCP bei gleichzeitig geöffnetem KISS-TCP.
