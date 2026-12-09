# ZInkPacket Sprint 29 – Intelligente AX.25-Relaisketten

## Prüfaufbau

Am 9. Dezember 2026 standen drei Heltec V3 zur Verfügung. USB 4
war Relais R1 (`ZP29R-4`), USB 5 war Relais R2 (`ZP29R-5`),
USB 8 war der WA8DED-Endpunkt B (`ZP29B-2`). Ein unabhängiger
AX.25-Testhost simulierte Endpunkt A (`ZP29A-1`) über die
KISS-UART von USB 5. USB 5 sendete die von A erzeugten Frames
mit H=`00`. R1 empfing sie über Funk und sandte mit H=`10`
weiter an R2. Antworten des ersten Segments suchte A auf der
umgekehrten VIA-Liste mit H=`11`. Dadurch liefen die drei
logischen Segmente über Funk. USB 5 erfüllte zwei Rollen und
alle drei Geräte lagen in gegenseitiger Funkreichweite.

Die Route von A nach B war `ZP29R-4 ZP29R-5`, der Rückweg
verwendete die umgekehrte Reihenfolge. Getestet wurde mit
869,525 MHz, 125 kHz, SF5, CR 4/8, −9 dBm eingestellter Leistung
und 90 Promille TX-Limit im Band 869,4 bis 869,65 MHz. Die
intelligenten Segmente und B verwendeten MAXFRAME 2. Die
T3-Abfragen waren für den Versuch abgeschaltet.

## Reproduktion und Korrektur

Auf Basis von `a25844a` bestätigte R1 zwei I-Frames von A
mit RR/F und N(R)=1 beziehungsweise 2. B hielt den ersten
Frame ungelesen und meldete auf den zweiten RNR mit N(R)=1.
R2 hatte den zweiten Frame weiterhin im Sendefenster. A
schickte nach seiner lokalen Quittierung DISC/P. R1 und R2
reichten den Abbau bis B durch. Über WA8DED `G0` war danach
nur der erste Frame abrufbar.

`Ax25Digi::advance()` rief nach dem lokalen Release unmittelbar
`close()` auf dem gegenüberliegenden Segment auf.
`Ax25Link::finish()` gab dabei die ausstehenden TX-Einträge frei.
Ein Frame, der noch im bereits quittierten Eingangsfach lag,
wäre beim lokalen Zustandswechsel ebenfalls verloren gegangen.

Das Relais antwortet auf DISC weiterhin lokal mit UA. Das
Eingangsfach des anfragenden Segments und das Sendefenster auf
der Gegenseite bleiben für die bereits angenommene Richtung
verfügbar. Das Folgesegment verwendet seine reguläre
Flusskontrolle und Recovery und sendet DISC nach der letzten
Quittierung. Die Weiterleitung endet auch dann, wenn das
Folgesegment scheitert oder 30 Sekunden ab dem ersten DISC
ablaufen. So kann selbst ein dauerhaft mit RNR antwortender
Nachbar das Paar und seine TX-Einträge nicht unbegrenzt halten.
Die lokale RR-Quittierung bestätigt die Annahme durch den
benachbarten Hop. Sie garantiert keine Ende-zu-Ende-Zustellung
bei dauerhaft blockiertem oder ausgefallenem Folgesegment.

## Funkabnahme

| Prüfung | Beobachtung |
| --- | --- |
| Zwei intelligente Relais | Drei lokale SABM/P–UA/F-Wechsel. Der Mitschnitt zeigt H=`00`, `10`, `11` auf der Hinroute und die passenden Markierungen auf der umgekehrten VIA-Liste. |
| RNR und Reihenfolge | A erhielt lokale Quittierungen, während das RX-Fach von B voll war. B lieferte anschließend alle drei Binärframes genau einmal und bytegleich in Sendereihenfolge. |
| Segmentbezogene T1-Recovery | A ließ die erste Quittierung in Rückrichtung aus. R1 pollte A mit RR/P. Auf RR/F ohne Fortschritt wiederholte R1 nur den ausstehenden I-Frame bytegleich. Auf dem mittleren Segment wurde derselbe Payload einmal beobachtet. |
| Früher DISC bei RNR | A erhielt UA/F. B las beide bestätigten Binärframes in Reihenfolge, bevor das letzte Segment abgebaut wurde. Beide Relais meldeten danach `active=0 buffers=0` und `used=0 shared=0`. |
| Intelligentes und transparentes Relais | In beiden Anordnungen kamen je zwei Binärframes pro Richtung bytegleich und in Reihenfolge an. Auf dem transparenten Hop blieben die Kontrollbits einschließlich P/F erhalten. DISC führte jeweils zu null aktiven Paaren und null belegten Relais-TX-Einträgen. |

## Builds und Hosttests

`python3 tests/run.py run` und `python3 tests/run.py run --sanitize`
bestanden mit je 351 von 351 Tests, der zweite Lauf mit ASan,
UBSan und LeakSanitizer. Die Regression prüft beide Richtungen,
jeweils mit einem Frame im RX-Fach und einem belegten TX-Eintrag.
Sie prüft die geordnete Zustellung nach RR sowie den Ablauf der
Freigabefrist bei fortgesetztem RNR.

Die Companion-Builds für Heltec V3 BLE, Heltec V3 WLAN und
ThinkNode M1 bestanden. Gegenüber Sprint 27 blieb die Belegung
der Linker-Region `FLASH` bei 655.140 B für BLE und 881.812 B
für WLAN. Die Code-Region `irom0_0_seg` stieg um 320 B für
BLE und 304 B für WLAN. Der statische Linker-DRAM stieg
jeweils um 32 B auf 313.024 B für BLE und 361.016 B für WLAN.
Beim M1 lagen Flash und RAM weiterhin bei 508.824 B und 226.400 B.

Die Funkprüfungen verwendeten die signierten Heltec-BLE-Images.

| Image | SHA-256 |
| --- | --- |
| Basis | `6e5e1f4e1e03825d69761405ce875acb2d698ee490341fff7f14d13b7b11223f` |
| Sprint 29 | `4fa407c3286255fec1494c271b7333b23c4a654befa233d5239feac48081a8a3` |

Die lokalen Testartefakte liegen unter `build-tests/sprint-29/`.
`chain.py` enthält den Testhost. `baseline-wire.hex` und
`fixed-wire.hex` enthalten die KISS-Frames sowie die WA8DED-Abfragen
und Antworten. KISS-TX-Zeitstempel erfassen die UART-Übergabe.

Die drei zuvor gesicherten App-Slots wurden mit bestätigter
Schreibprüfsumme wiederhergestellt. USB 8 antwortete anschließend
über UART und Companion-TCP bei gleichzeitig geöffnetem KISS-TCP.
