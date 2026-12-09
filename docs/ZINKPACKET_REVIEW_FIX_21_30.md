# ZInkPacket – Review-Fix der Sprints 21–30

Basis ist `84ad6a8`. Die Korrekturen betreffen die zwei im
[Review-Bericht](ZINKPACKET_REVIEW_SPRINTS_21_30.md) bestätigten
P2-Befunde.

## TX-Zulassung bei Airtime-Sperre

Der Dispatcher stellt die aktive Airtime-Sperre für die regionalen
Sendeabstände und das Duty-Cycle-Budget bereit. Kann ein Link während
dieser Sperre einen bereits angenommenen I-Frame wegen einer vollen
Funkwarteschlange nicht einreihen, behält er ihn und versucht die
Aufnahme im bestehenden T2-Takt erneut. Der lokale Zulassungszeitraum
beginnt bei einer durch Airtime blockierten Prüfung erneut. Außerhalb
der Sperre gilt weiterhin die begrenzte lokale Zulassungsfrist.

Ein T1-Poll, der wegen der Airtime-Sperre keinen lokalen Sendeplatz
bekommt, wartet ebenfalls auf Zulassung. Ein abgelehnter lokaler
Versuch verbraucht kein N2. T1 für den Poll startet beim bestätigten
Funkabschluss. Ein gültiges spätes Final kann einen wartenden
Folgepoll überholen und die reguläre Wiederholung auslösen.

## Zusatzplätze im AX.25-TX-Pool

Ein blockiertes Relaissegment mit wartendem Frame meldet Bedarf
über ein Bit an. Nach erfolgreicher Belegung eines Zusatzplatzes
wandert die Vergabeposition zum nächsten Segment. Beim nächsten
freien Zusatzplatz kommt das nächste wartende Segment zum Zug.
Hostschreibvorgänge können dieses Segment nicht überholen. Eine
abgewiesene Host-Nachricht bleibt beim Host und erzeugt keinen
Warteanspruch. Die 24 garantierten Erstplätze werden unabhängig
vom Bedarf an den 24 Zusatzplätzen vergeben. Abbau und Wegfall
der Weiterleitungsmöglichkeit löschen die Bedarfsmeldung.

## Funkabnahme

Der Aufbau verwendete drei Heltec V3. USB 4 lief als WA8DED-Endpunkt
und intelligentes Relais. USB 5 und USB 8 stellten die per KISS
gesteuerten Gegenstellen und beobachteten Funkframes. Verwendet wurden
869,525 MHz, 125 kHz, SF5, CR 4/8 und −9 dBm eingestellte Leistung.
Das TX-Band lag bei 869,4 bis 869,65 MHz.

### Airtime-Rückstau

Der WA8DED-Host erhielt OK für zwei I-Frames bei MAXFRAME 2.
Im gemeinsam genutzten Funkpaket-Pool belegten 31 MeshCore-Pakete
zusammen mit dem ersten I-Frame alle Plätze. Nach dessen Funkabschluss
füllte ein weiteres MeshCore-Paket den wieder freien Platz. Ein
zusätzlicher Schreibversuch lieferte `ERR_TABLE_FULL`. USB 8
quittierte den ersten I-Frame.

Unter dem auf 2 Promille begrenzten Profil war der zweite I-Frame
nach 11,5 s weiterhin angenommen und wartete auf lokale Zulassung.
Der Link blieb verbunden. Die Firmware meldete keine Wiederholung.
Danach wurde der Deckel wieder auf 90 Promille gestellt. Die bereits
laufende Sendepause blieb wirksam. 39,220 s nach dem ersten
beobachteten I-Frame empfing USB 8 den zweiten bytegleich und
quittierte ihn. Der AX.25-TX-Pool meldete danach keine belegten Plätze.

### Faire Vergabe

Vier lokale Fenster mit jeweils sieben angenommenen I-Frames
belegten alle 24 Zusatzplätze. Beide intelligenten Relaispaare
erhielten für die Weiterleitung je einen garantierten Erstplatz.
Als beide Eingangs-Mailboxen auf einen Zusatzplatz warteten,
quittierte USB 8 jeweils einen I-Frame einer lokalen Verbindung
mit RNR und weitergezähltem N(R). Dadurch wurde pro Runde genau
ein Zusatzplatz verfügbar, während die übrigen I-Frames belegt
blieben.

Die Plätze gingen nacheinander an Paar 1, 2, 1 und 2. Nach jeder
Zuteilung konnte das gewählte Paar einen weiteren Funkframe in
seiner Eingangs-Mailbox annehmen. Das andere Paar behielt zu diesem
Zeitpunkt seinen bereits wartenden Frame. Nach geordnetem Abbau
meldete die Firmware null Relaispaare und null TX-Einträge.

## Hosttests und Builds

`REVIEW-AX25-21-30-002` prüft die Zustellung bytegleicher Daten
nach einer langen Sperre mit und ohne voll belegten Funkpaket-Pool.
Weitere Varianten prüfen den wartenden Recovery-Poll und ein
spätes Final. `REVIEW-AX25-21-30-003` hält zwei Relaissegmente
fortlaufend wartend und gibt viermal je einen Zusatzplatz frei.
Die Gewinner wechseln in Slot-Reihenfolge. Der Test umfasst auch
konkurrierende Hostschreibvorgänge und die Garantie der Erstplätze.
Die Befundtests 001 und 004 prüfen weiterhin die Callback-Zuordnung
und die feste 30-Sekunden-Drain-Frist.

Die Companion-Builds für Heltec V3 BLE, Heltec V3 WLAN und
ThinkNode M1 bestanden. Gegenüber Sprint 30 belegen BLE und
WLAN je 96 B mehr statischen Linker-DRAM und kommen auf
313.696 B beziehungsweise 361.696 B. Der M1-Kontrollbuild
ohne AX.25-Link belegt weiterhin 226.400 B RAM. Die gemappte
Code-Region `irom0_0_seg` stieg um 560 B bei BLE und 576 B bei
WLAN. Die Linker-Region `FLASH` blieb bei 655.492 B bei BLE und
882.164 B bei WLAN.

Alle vier Regressionstests bestanden einzeln. Die gesamte Host-Suite
bestand regulär und mit ASan, UBSan und LeakSanitizer mit je 359 von
359 Tests.

## Nachweise

Der Testhost `bench.py` und die UART-Mitschnitte liegen unter
`build-tests/review-fix-21-30/`. `fair.log` und `fair-wire.hex`
enthalten die Vergabeprüfung. `paced-final.log` und
`paced-final-wire.hex` enthalten die Rückstauprüfung mit dem
endgültigen USB-4-Image. `paced-repeat.log` und
`paced-repeat-wire.hex` enthalten den erfolgreichen Rückstauversuch
mit dem ersten Prüfimage.
Ein früher Vorlauf endete wegen eines falschen Statusfeldnamens im
Testhost.

Das signierte BLE-Image des endgültig geprüften USB-4-Builds hat
die SHA-256-Prüfsumme
`bdbdcc6d6c205f63a1da94e617b6bac253c3b74cc2dbe1f90a80eef31f010ef8`.
Die KISS-Gegenstellen USB 5 und USB 8 verwendeten beim Versuch das
erste Prüfimage mit der Prüfsumme
`624cd00ec31ca2493d72af39780058b91aeddcee6e0ca5d8aff5c626846bcba1`.

Die drei zuvor gesicherten App-Slots wurden mit bestätigter
Schreibprüfsumme wiederhergestellt. USB 8 antwortete anschließend
über UART und Companion-TCP bei gleichzeitig geöffnetem KISS-TCP.
