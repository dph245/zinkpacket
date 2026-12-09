# ZInkPacket Review-Fix B – Verfügbarkeit unter Last

## UA-Frist unter gemeinsamer Sendepause

Auf Ausgangsstand `012c2c2` hatten eine UA auf SABM am Relais und
eine am lokalen AX.25-Endpunkt jeweils zehn Sekunden Frist.
Im Regressionstest befindet sich das Relais nach einer MeshCore-Sendung
in der gemeinsamen Sendepause. Vier SABM treffen ein. Alle vier
Antworten passen in den Paketpool. Der Dispatcher verwirft trotzdem
Antworten, deren Frist beim nächsten zulässigen Sendezeitpunkt bereits
abgelaufen ist. Der Test erreicht dadurch weniger als vier verbundene Paare.

Für eine SABM-Antwort gilt jetzt die volle Wiederholfrist
von `(N2 + 1) × T1 = 30 Sekunden` ab dem ersten SABM. Ein identischer
wiederholter SABM behält Frist und Warteschlangenposition. Eine Änderung
von Poll/Final kann eine noch wartende Antwort mit der verbleibenden
Frist ersetzen. Die normale Zuordnung zur TX-Fertigmeldung bleibt bestehen.
Der Dispatcher wendet Bandgrenze, Airtime und CAD unverändert an und
startet eine UA nur, wenn die geschätzte Sendedauer in die verbleibende
Frist passt. DISC-Antworten bleiben bei zehn Sekunden. Die 30 Sekunden sind eine
Obergrenze. Ein Funkprofil, das in dieser Zeit zu wenige Sendungen
zulässt, kann weiterhin zum Abbruch führen.
[AX.25 2.2, § 6.3.1](https://files.tapr.org/tech_docs/AX25/AX25.2.2.pdf#page=46)

## Verwaiste Paare

Im Ausgangsstand hatte ein fertig aufgebautes Paar ohne Daten und ohne
DISC keinen eigenen Fälligkeitstermin. Der zweite Regressionstest zeigt,
dass der Slot dauerhaft belegt bleibt. Der neue Timer läuft, sobald
beide Segmente verbunden sind. Ein neu angenommener I-Frame oder eine
fortschreitende Quittung auf einem der Segmente setzt ihn zurück.
Bei ausstehenden Daten zählt auch das Ende einer RNR-Blockade, damit
ein wieder sendebereites Paar die gemeinsame Warteschlange abwarten kann.
Wiederholungen, RR-Abfragen und RNR ohne Fortschritt halten den Slot
allein nicht besetzt. Bei ausstehenden Daten gilt zusätzlich eine
Mindestfrist von 30 Sekunden ab dem letzten Fortschritt, damit eine
kurze Einstellung die reguläre Link-Recovery nicht vorzeitig beendet.
Review-Fix C ersetzt diese Mindestfrist durch die Prüfung der laufenden
Daten-Recovery. [Review-Fix C](ZINKPACKET_REVIEW_FIX_C.md)

`get ax25.digi.idle` zeigt die Einstellung an.
`set ax25.digi.idle SECONDS` stellt sie bis zum Neustart ein,
`set ax25.digi.idle off` deaktiviert sie. Die Voreinstellung beträgt
600 Sekunden. Die Frist gilt unabhängig pro Paar. Bei Ablauf werden
alte S-Frame-Antworten aus der Warteschlange entfernt und beide
Segmente per DISC geschlossen. Ein stummer Peer gibt den Slot nach
den regulären DISC-Versuchen und dem abschließenden Timeout frei.

## Regressionen und Builds

`UNIT-AX25-SEGMENT-013` und `-014` reproduzieren beide Fehler auf dem
Ausgangsstand. Die korrigierten Tests prüfen den Dispatcher mit vier
SABM, die ursprüngliche Antwortfrist bei Wiederholung und Zeitüberlauf,
sowie das Aufräumen, das Abschalten der Frist, den Fortschritt im
Gegenverkehr und vorübergehenden wie dauerhaften Rückstau. Der
Dispatcher-Test prüft die Sendepausen und die gemeinsame Airtime für
das MeshCore-Paket und die acht AX.25-Frames. Alle 332 Hosttests
bestanden regulär und unter ASan/UBSan bei deaktivierter Lecksuche.

Heltec V3 BLE und WLAN sowie ThinkNode M1 Companion wurden erfolgreich
gebaut. Gegenüber Review-Fix A stieg der statische DRAM bei beiden
Heltec-Profilen um 24 Byte. Der Linker-Flash stieg um jeweils 80 Byte,
der zusätzlich ausgewiesene IROM um 528 Byte für BLE und 544 Byte für
WLAN. Beim M1 blieben Flash- und RAM-Größen gleich.

## Gezielte Abnahme auf drei Heltec V3

USB 5 war das Relais, USB 4 und 8 stellten je zwei KISS-Endpunkte mit
verschiedenen SSIDs. Alle drei nutzten den BLE-Build mit SHA-256
`32283ea7220023c98c4d0014defd431bc691e75446cf8b92f88fad9e755c865b`.
Das Funkprofil blieb bei 869,525 MHz, 62,5 kHz Bandbreite, SF8, CR 4/8,
−9 dBm sowie 869,4 bis 869,65 MHz mit 90 Promille Airtime.

Im ersten Funklauf verlängerte ein RR nach RNR zunächst nur die
Sendebereitschaft auf AX.25-Ebene. Die Inaktivitätsfrist lief trotzdem
ab, während das wieder sendebereite I-Frame hinter den DISC anderer
Paare wartete. Die neue Frist ab dem Ende der Blockade ist als
Regression mit ausstehender Aussendung und späterer Quittung abgedeckt.

Im finalen Lauf empfingen beide Endgeräte zuerst dasselbe MeshCore-
Paket bytegenau. Während der daraus folgenden Sendepause gingen vier
SABM von vier SSIDs ein. Das Relais meldete alle vier annehmenden
Segmente gleichzeitig im Zustand `accepting`. Die UAs kamen an den
jeweiligen UARTs 12,238 s, 15,374 s, 15,437 s und 18,569 s nach
Einreihung des jeweiligen SABM an. Danach waren alle acht Segmente
verbunden.

Mit einer eingestellten Inaktivitätszeit von acht Sekunden hielt ein
KISS-Endpunkt ein Paar gezielt per RNR an. Zwischen dem Einreihen von
RNR und RR lagen rund 13,6 Sekunden. Währenddessen begann der Abbau
anderer Paare. Nach RR, einem weiteren RR-Poll und der Antwort darauf
kam das wartende I-Frame rund 28,6 Sekunden nach Einreihung des ersten
RR genau einmal an. Erst nach dieser Übertragung und ihrer Quittung
ging auch dieses Paar regulär in den Inaktivitätsabbau.

Alle vier Paare erhielten DISC auf beiden Segmenten. Eine
Gegenstation ließ die DISC absichtlich unbeantwortet. Nach genau
drei beobachteten Versuchen und dem letzten Timeout meldete das
Relais `active=0 capacity=4 buffers=0`. Bei deaktivierter
Inaktivitätsfrist nahm ein freier Slot einen neuen Aufbau an und
verarbeitete den regulären Disconnect.

Im separaten Durchlauf arbeitete USB 5 als lokaler AX.25-Endpunkt.
Nach einem weiteren MeshCore-Paket warteten wieder alle vier SABM
gleichzeitig auf Antwort. An den jeweiligen UARTs wurden die UAs
nach 12,213 s, 14,684 s, 14,113 s und 16,659 s gelesen. Alle vier
lokalen Slots waren danach `up` und ließen sich per DISC schließen.

Lokale Nachweise liegen unter `build-tests/review-fix-b/` in
`hardware.log`, `wire.hex`, `hardware-local.log` und `wire-local.hex`.
Die ursprünglichen TX-Band-Einstellungen wurden nach beiden Läufen
wiederhergestellt und zurückgelesen. Auf allen drei Heltec wurden die
gesicherten App-Images zurückgespielt und per Schreibprüfsumme verifiziert.
