# ZInkPacket Sprint 28 – AX.25-Abnahme unter Vollbelegung

Firmwarebasis ist `53acd97`. Die Prüfungen verwenden acht lokale
Links, acht intelligente Relaispaare und den vorhandenen Pool mit
48 AX.25-TX-Einträgen. Der Fix für den Prüfablauf liegt im Testhost:
Jede Freigabe wartet auf den passenden Funkframe und den zugehörigen
Linkzustand. Ein unbestätigter Auftrag wird begrenzt erneut versucht.

## Ursache des DISC-Prüf-Timeouts

Im Sprint-27-Mitschnitt `wire-overlap-disc.hex` hatte USB 8
den vom Relais gesendeten DISC/P für Paar 1 empfangen. Das Skript
reihte daraufhin UA/F auf USB 8 und den neuen DISC/P für Paar 2
auf USB 5 innerhalb von rund 0,2 ms ein. Die TX-Zeilen markieren
die UART-Übergabe an KISS. Das Skript wartete anschließend bis
zu 30 Sekunden auf die markierte UA/F für Paar 2.

| Ereignis | Zeit ab UART-Übergabe von DISC/P für Paar 2 |
| --- | ---: |
| UA/F für Paar 1 auf dem anderen KISS-Sender eingereiht | −0,185 ms |
| Erwartete UA/F für Paar 2 an der Gegenstelle | kein Treffer im 30-s-Fenster |
| Erster späterer RR/P des Relais auf einem Segment von Paar 2 | +2,317 s |
| Erster späterer RR/P des Relais auf dem anderen Segment | +4,308 s |

Die Auswertung des archivierten RX-Fensters mit demselben
Adress-, VIA- und Kontrollfeldfilter wie im damaligen Prüfskript
ergibt den Timeout reproduzierbar. Der zweite DISC/P blieb in
der Funkbeobachtung unbestätigt.
Die anschließenden Polls zeigen, dass Paar 2 weiterhin auf beiden
Segmenten im Datenzustand war. Das Skript wartete auf die Antwort
zu einem unbestätigten Sendeauftrag und stellte den Auftrag nicht
erneut zu. Die Ursache des Prüf-Timeouts liegt damit vor der
Freigabe der TX-Einträge. Ein verarbeiteter DISC/P führt den
betroffenen Link in `Releasing` und gibt beim Zustandswechsel die
restlichen TX-Einträge frei.
[`Ax25Link.cpp`](../zephcore/app/Ax25Link.cpp)

Der Mitschnitt enthält keine Messung der
Sendezeitpunkte beider Modems. Ob die eng aufeinanderfolgenden
Aufträge tatsächlich auf der Luft kollidierten, bleibt offen.

Im BLE-Abnahmelauf wurde diese Reihenfolge absichtlich nachgestellt.
Die beiden UART-Schreibzeitpunkte lagen rund 0,076 ms auseinander.
USB 8 protokollierte auch diesmal keinen unabhängigen Empfang des
unmarkierten DISC/P für Paar 2. Die markierte UA/F erschien bei
USB 5 nach 2,071 s, und der Relaisstatus zeigte anschließend
`up=down down=disconnecting` für Paar 2. Das reproduziert die
überlappende Auftragsübergabe und die Lücke in der Beobachtung,
während sich der ursprüngliche 30-s-Timeout in diesem Versuch
nicht wiederholte. Der Testhost schloss danach jedes Paar anhand
der beiden bestätigten DISC/UA-Wechsel und der Zustandsabfrage ab.
Für eine Firmwarekorrektur ergab sich aus diesen Prüfungen kein
nachgewiesener Fehler.

## Funkabnahme

Drei Heltec V3 führten den Test mit 869,525 MHz, 125 kHz,
SF5, CR 4/8, −9 dBm eingestellter Leistung und 90 Promille
TX-Limit im Band 869,4 bis 869,65 MHz aus. Zwei Heltec bildeten
über KISS die getrennt adressierten Gegenstellen. Das jeweils
gemessene Gerät betrieb die acht Endpunkte und die acht
intelligenten Relaispaare gleichzeitig. Die Gegenstellen hielten
ausstehende TX-Daten mit RNR/F im Fenster. Während der
Vollbelegung lief zusätzlich bidirektionaler MeshCore-RAW-Verkehr.

- **BLE auf USB 4.** Vier lokale Fenster hielten je sieben
  I-Frames, vier weitere lokale Links und die 16 Relaissegmente
  je einen. Ausgangspunkt für den Abbau waren 16 aktive
  Verbindungen und 48 von 48 belegten Einträgen. Danach meldeten
  alle lokalen Links `down`, die Relaisbank `active=0 buffers=0`
  und der TX-Pool `used=0 shared=0`. Kanal 8 und Relaispaar 1
  ließen sich erneut aufbauen. Ein neuer I-Frame lief durch das
  Relais. Der erneute Abbau hinterließ wieder null belegte Einträge.
- **WLAN auf USB 8.** Acht lokale Fenster hielten je einen Frame.
  Vier Relais-Ausgangsfenster hielten je sieben, die übrigen
  zwölf Relaissegmente je einen. Damit waren wieder 16 Verbindungen
  aktiv und alle 48 Einträge belegt. Companion-TCP und KISS-TCP
  waren gleichzeitig verbunden, KISS-Ausgaben wurden laufend
  gelesen. Nach DISC/UA meldeten Linkbanken und TX-Pool null
  Belegung. Kanal 8 und Relaispaar 1 bauten erneut auf, und das
  Relais leitete einen neuen I-Frame weiter. Nach dem erneuten
  Abbau waren alle Einträge frei.

## Heap-Messmethode

Zwei isolierte Heltec-V3-Diagnose-Builds verwenden die bisherigen
BLE- und WLAN-Profilfragmente mit zusätzlichem
`CONFIG_ZEPHCORE_MEM_STATS=y`. Für die exakte Mindestreserve
zeichnete der Zephyr-Allokator im lokalen Testbaum nach
erfolgreicher Allokation, ausgerichteter Allokation und
In-place-Realloc-Vergrößerung das Minimum von `free_bytes` auf.
`get mem` gab es als `low` aus. So enthält die Messung auch kurze
Allokationsspitzen zwischen zwei CLI-Abfragen. Die Instrumentierung
liegt im Build-Arbeitsbereich und wurde nach Erzeugung der Images
aus dem Quellbaum zurückgenommen.

`alloc` ist der aktuelle Stand am Abfragepunkt. `peak` ist die
größte belegte Nutzlastmenge seit dem Start. `low` ist die kleinste
Summe freier Nutzlastbytes seit dem Start. Splitten und
Zusammenführen von Blöcken verändern die Metadaten, weshalb
`low` direkt gemessen wird. Die Zuordnung zu Systemheap und
Dateicache-Heap erfolgte anhand der `k_heap`-Symbole im ELF.
Abfragepunkte waren Transport im Leerlauf, Vollbelegung vor und
nach bidirektionalem MeshCore-Verkehr sowie nach dem Abbau.
Die Spitzenwerte wurden zwischen diesen Phasen weitergeführt.
Die letzte Heap-Stichprobe lag nach dem ersten Abbau und vor dem
erneuten Aufbau.

Die Diagnose-Images belegen 313.920 B statischen Linker-DRAM
(BLE) und 361.624 B (WLAN). Die konfigurierten Systemheap-Größen
sind 45.056 und 73.728 B. Die gemessene Reserve ist die Summe
freier Heap-Nutzlast, unabhängig von der Linker-Reserve.

| Profil und Abfragepunkt | Systemheap belegt | Systemheap frei | Spitzenbelegung seit Start | Kleinste freie Reserve seit Start |
| --- | ---: | ---: | ---: | ---: |
| BLE, 48/48 nach MeshCore-Verkehr | 28.172 B | 16.636 B | 29.932 B | 14.892 B |
| WLAN, 48/48 nach MeshCore-Verkehr | 32.436 B | 40.956 B | 35.860 B | 37.528 B |
| WLAN, nach DISC bei 0/48 | 32.436 B | 40.956 B | 35.948 B | 37.440 B |

Die BLE-Spitzen und -Minima waren bei der Abfrage nach dem
Abbau identisch. Der WLAN-Systemheap belegte beim Abbau
vorübergehend 88 B mehr als an der bisherigen Spitze.
Für den Dateicache-Heap wurden in beiden Profilen 68 B
Spitzenbelegung und 2.148 B kleinste freie Reserve gemessen.

## Nachweise

Die folgenden SHA-256-Werte bezeichnen die signierten
Diagnose-Images, die in die App-Slots geladen wurden.

| Profil | SHA-256 |
| --- | --- |
| BLE | `cd20f1d1869cdba176b9b73eb1bdbe2f8841c72fe86f6181d0a3786a25519d09` |
| WLAN | `651f6dc338e386ef8a45297e9868e360125cd05a0f3d086e94640fdba399a06a` |

Die Logs, Mitschnitte und das Diagnose-Diff liegen lokal unter
`build-tests/sprint-28/`. `disc-comparison.log` enthält den
Vergleich beider UA/DISC-Folgen. `ble-device.log` und
`wlan-device.log` enthalten die Freigabe- und Neuaufbauprüfungen.
`heap-ble.log` und `heap-wlan.log` enthalten die CLI-Rohwerte.
`heap-watermark.patch` dokumentiert die Änderungen am isolierten
West-Buildbaum für diese Messung. `accept.py` ist der Testhost.
350 von 350 Hosttests bestanden regulär und mit ASan, UBSan und
LeakSanitizer.

Die drei zuvor gesicherten App-Slots wurden mit bestätigter
Schreibprüfsumme wiederhergestellt. USB 8 antwortete anschließend
über UART sowie Companion-TCP bei gleichzeitig geöffnetem KISS-TCP.
