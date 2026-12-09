# ZInkPacket – Review-Nachprüfung der Sprints 21–30

Zielstand `5e05a3cc37d936cd138e5f85d779e6b1f37b4269`. Die vier
Befundtests verwenden die unveränderte Link-, Relais-, Pool- und
Dispatcher-Implementierung. Die integrierten Fälle verwenden eine
monotone Testuhr und einen simulierten Funkadapter. Die Aussagen
beziehen sich auf diese Ereignisfolgen und die geprüften Schnittstellen.

Die hier beschriebenen Testresultate stammen vom Review-Stand.
Die Abnahme nach der Korrektur steht im
[Review-Fix-Bericht](ZINKPACKET_REVIEW_FIX_21_30.md).

| Prüfpunkt | Ergebnis |
| --- | --- |
| Verspäteter TX-Abschluss nach Cancel, Reset und Slot-Wiederverwendung | Fehler im geprüften Dispatcher-Pfad nicht reproduziert. |
| Lange Airtime-Sperre mit weiterem angenommenem I-Frame | P2 bestätigt, wenn zusätzlich der Funkpaket-Pool durchgehend voll ist. Eine reine Airtime-Sperre verzögert den TX erwartungsgemäß. |
| Konkurrierende Relaissegmente im AX.25-TX-Pool | P2 bestätigt für gemeinsame Zusatzplätze. Je ein Erstplatz pro Segment blieb verfügbar. |
| 30-s-Drain bei länger gesperrtem Folgesegment | Verlust lokal quittierter Daten reproduziert. Der Ablauf entspricht der dokumentierten Freigabepolitik. |

## 1. Verspäteter TX-Abschluss

Der Test bricht einen laufenden I-Frame ab und stellt DISC in denselben
Dispatcher-Slot. Der alte Funkauftrag bleibt bis zu seinem Ergebnis
belegt. Sowohl nach einem alten TX_DONE als auch nach dem alten
Funk-Timeout steht der neue DISC beim eigenen Funkstart weiterhin auf
`Disconnecting`. T1 und Sendeversuche des DISC ändern sich erst mit
seinem eigenen TX_DONE. Nach UA lässt
sich im selben Slot neu verbinden und wieder ab N(S)=0 senden.

Ein per Funk empfangener SABM vor der Radioübergabe entfernt den
eingereihten I-Frame. Auf Funk erscheint DM, danach lässt sich erneut
verbinden. Das zusätzliche synthetische Reset-Interleaving ruft die
Linkgrenze auf, während der alte I-Frame noch in der Radioverwaltung
liegt. Auch dort bleibt die neue DM-Antwort bis zum eigenen Abschluss
offen. Im regulären Dispatcher-Ablauf wird RX bei laufendem TX erst
nach dessen Abschluss oder Timeout verarbeitet.

Die Zuordnung erfolgt zum konkreten `Packet*`. Bei Cancel entfernt
der Dispatcher dessen Callback-Registrierung. Der spätere Abschluss
des alten Pakets findet damit den neuen Slotinhalt nicht. Geprüft wurde
die Dispatcher-Zuordnung unter dem Radiovertrag der Test-Funkgrenze.
Ein eventuell erst nach dem nächsten Radioauftrag gemeldeter
treiberinterner IRQ gehört nicht zu diesem Nachweis.
[Dispatcher Cancel und Abschluss](../zephcore/src/Dispatcher.cpp#L862)
· [Hosttest 001](../tests/unit/dispatcher_tests.cpp#L1017)

## 2. Airtime-Sperre und Datenaufnahmefrist

Beide I-Frames werden mit MAXFRAME 2 über `sendData()` angenommen.
Die Gegenstelle quittiert N(S)=0. Eine konfigurierte Testbegrenzung
von 1 Promille setzt nach 100 ms modellierter Airtime eine
Sendepause von 100.899 ms. Mit freiem Funkpaket-Pool nimmt der
Dispatcher den Folgeframe an. Nach 10 s bleiben der Link und der
TX-Eintrag erhalten. Nach Ablauf der Pause sendet er N(S)=1
bytegleich und die Gegenstelle quittiert ihn.

**P2 bestätigt.** Im zweiten Lauf hält konkurrierender MeshCore-Verkehr
alle 32 Funkpakete belegt. Der erste erfolglose Versuch, N(S)=1 an den
Dispatcher zu übergeben, startet die lokale Aufnahmefrist. Der Link
und der angenommene Frame sind bei 9 s noch vorhanden. Bei 10 s
wechselt der Link zu `Down/TxFailed` und gibt den letzten AX.25-TX-Eintrag
frei. Es wurde kein Funkversuch für N(S)=1 gestartet. Sobald die
Pacing-Sperre endet, kann der Dispatcher wieder MeshCore senden.
Der angenommene Folgeframe ist zu diesem Zeitpunkt bereits verworfen.

Die Sperre allein verweigert die Dispatcher-Aufnahme nicht. Sie
hält hier die Funkwarteschlange voll und verhindert damit die lokale
Aufnahme bis zum Fristablauf. Die betroffene Frist gehört zu
`continueData()`. Die T1-Antwortfrist für N(S)=1 hatte mangels
TX_DONE noch nicht begonnen. WA8DED meldet bei erfolgreicher
Aufnahme zunächst OK und übersetzt `TxFailed` in einen Linkfehler.
[AX.25-Aufnahme und Frist](../zephcore/app/Ax25Link.cpp#L213)
· [Dispatcher-Pacing](../zephcore/src/Dispatcher.cpp#L229)
· [WA8DED-Aufnahme](../zephcore/app/Wa8dedHost.cpp#L367)
· [Hosttest 002](../tests/unit/dispatcher_tests.cpp#L1096)

## 3. Gemeinsame Zusatzplätze im AX.25-TX-Pool

**P2 bestätigt.** Vier lokale Fenster beanspruchen alle 24
Zusatzplätze. Zwei Relaissegmente erhalten trotzdem je ihren ersten
TX-Eintrag und halten je einen weiteren I-Frame in der Eingangs-Mailbox.
Bei vier aufeinanderfolgenden Timer-Durchläufen gibt eine andere
Verbindung unmittelbar vor der Relaisprüfung genau einen Zusatzplatz
frei. Jedes Mal übernimmt das zuerst geprüfte Paar den Platz. Das
zweite Paar behält seine Mailbox über alle vier Runden. Das Ergebnis
bleibt gleich, wenn das zweite Paar zuerst zu warten beginnt.

Die Relaisbank prüft ihre Paare in fester Slot-Reihenfolge. Der Pool
vergibt den Zusatzplatz beim jeweiligen Zugriff und speichert
keine Wartefolge. Mit zwei gleichzeitig freien Zusatzplätzen kommen
im Kontrolllauf beide Paare voran. Damit ist wiederholte
Benachteiligung für gemeinsam nutzbare Plätze belegt. Der Test
zeigt keinen dauerhaften Stillstand bei freier Reserve.
[Relaisbank-Timer](../zephcore/app/Ax25Digi.cpp#L345)
· [Pool-Vergabe](../zephcore/app/Ax25TxPool.h#L25)
· [Hosttest 003](../tests/unit/ax25_digi_tests.cpp#L954)

## 4. 30-s-Drain und Airtime-Sperre

Das Relais bestätigt den ersten Frame mit RR/F N(R)=1. Der zweite
Frame belegt die Eingangs-Mailbox und wird mit RNR/F N(R)=2 bestätigt.
Danach kommt DISC. Der Peer am Folgesegment löst seinen RNR-Zustand
mit RR N(R)=1. Der zweite Frame wechselt aus der Mailbox in den
TX-Pool und steht im Dispatcher zur Übertragung bereit.

Bei 1 Promille bleibt der Funkpfad für 100.899 ms gesperrt. Der
Frame liegt 1 ms vor Ablauf der Drain-Frist noch an. Genau 30 s
nach Empfang von DISC gibt das Relais den Eintrag frei und reiht
DISC für das Folgesegment ein. Nach Freigabe des Funkpfads
geht DISC statt des zweiten I-Frames auf Funk. Nach UA sind das
Paar und seine TX-Einträge frei.

Bei 50 Promille beträgt die jeweilige Pause 1.919 ms. Der Kontrolllauf
überträgt und quittiert den zweiten I-Frame innerhalb der Drain-Frist
und sendet anschließend DISC. Beide Fälle respektieren das Pacing.
Der Verlust im langen Lauf folgt aus dem in ADR 0023 festgelegten
Abbruch nach 30 s. Die lokale Quittierung bestätigt die Annahme durch
das Relais. Die Frist gewährt keine Zustellgarantie bei
einer längeren Sperre.
[Drain und Freigabe](../zephcore/app/Ax25Digi.cpp#L148)
· [ADR 0023](adr/0023-ax25-segmented-digipeating.md#sprint-29-amendment)
· [Hosttest 004](../tests/unit/dispatcher_tests.cpp#L1227)

## Ausführung

```sh
for id in 001 002 003 004; do
    python3 tests/run.py run --case "REVIEW-AX25-21-30-$id" || exit
done
python3 tests/run.py run
python3 tests/run.py run --sanitize
```

Die Host-Suite bestand mit 359 von 359 Tests regulär und mit ASan,
UBSan und LeakSanitizer. Die vier Befundtests prüfen die beobachteten
Resultate, einschließlich der auf dem Zielstand reproduzierten
Fehlerfolgen. Der Produktionscode blieb auf dem Zielstand.
