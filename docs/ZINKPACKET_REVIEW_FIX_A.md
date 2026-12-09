# ZInkPacket Review-Fix A – Datenverlust bei Reset und Abbau

Geprüfter Firmware-Ausgangsstand ist `f21c9c4`. Die Reproduktion lief
auf dessen Nachfolger `bd5b2cc`, dessen einzige Änderung `AGENTS.md`
betraf.

## P1 – SABM und bestätigte Relaisdaten

Der Regressionstest stellt beide Relais-Segmente auf `Up`. Ein I-Frame
wartet im ausgehenden Fenster auf Bestätigung, ein zweiter liegt im
Eingangspuffer. Die RNR-Antwort mit `N(R)=2` bestätigt beide Annahmen.
Der alte Pfad beantwortete einen neuen SABM mit UA. `Ax25Link::beginAnswer()`
leerte den Eingangspuffer des zurückgesetzten Segments. Der Partnerlink
blieb im alten Sequenzraum verbunden.

Bei einem SABM mit ausstehenden Daten meldet das Relais die Ablehnung
per DM mit gespiegeltem P/F. Das andere Segment wird per DISC abgebaut.
Damit ist der Abbruch sichtbar, auch wenn ein bereits lokal quittierter
Frame bei einem nicht fortsetzbaren Reset verloren geht. Eine Wiederholung
im neuen Link könnte Daten doppelt zustellen, wenn der alte Empfänger
seinen I-Frame bereits erhalten hatte und nur dessen Quittung fehlte.
Ein neuer Aufbau kann nach dem beidseitigen Abbau wieder bei Sequenz 0
beginnen.

Ist das Paar nach einer Datenübertragung leer, setzt das Relais beide
Segmente zurück. Nach dem Sendeabschluss der UA baut es die gegenüberliegende
Seite neu auf. Bis zu deren UA bleibt der Datenempfang gesperrt.
Ein gescheiterter Wiederaufbau versucht auch am alten Gegenlink einen
DISC. Ein wiederholter Aufbau-SABM der initiierenden Station vor jeder
Nutzdatenübertragung erhält weiterhin UA ohne neuen Aufbau des Partners.
[AX.25 2.2, § 6.5](https://files.tapr.org/tech_docs/AX25/AX25.2.2.pdf#page=53)

## P2 – Erster und zweiter WA8DED-Disconnect

Der Regressionstest reiht Hostdaten ein und sendet unmittelbar `D`.
Auf dem Ausgangsstand stornierte `disconnect()` das I-Frame und reihte
sofort DISC ein. Der erste `D` lässt jetzt das angenommene I-Frame laufen
und blockiert weitere Hostdaten. `TX_DONE` und eine RNR ohne passenden
`N(R)` reichen zum Abschluss nicht aus. Sobald der Peer das I-Frame
quittiert, wird DISC eingereiht. Ein zweiter `D` während des Wartens
erzwingt DISC. Ein I-Frame, das beim Abschluss die letzte Quittung
mitträgt, wird nicht mehr in den zu schließenden Empfangspuffer übernommen.
[TheFirmware 2.6, Befehl `D`](https://ralfzimmermann.de/tf26_2.html)

## Regressionen und Builds

Die beiden neuen Reproduktionen `UNIT-AX25-SEGMENT-010` und
`UNIT-WA8DED-011` scheiterten vor der Korrektur. Zusammen mit
`UNIT-AX25-SEGMENT-011` und `-012` prüfen sie den SABM aus beiden
Richtungen, beide Sequenzräume, die Abgrenzung zum benachbarten Paar,
vorübergehend volle TX-Warteschlangen und beide `D`-Varianten.
Alle 327 Hosttests bestanden regulär und unter ASan/UBSan bei
deaktivierter Lecksuche.

Heltec V3 BLE und WLAN sowie ThinkNode M1 Companion wurden erfolgreich
gebaut. Der statische Heltec-DRAM stieg um 64 Byte pro Profil auf
299.448 bzw. 349.248 Byte. Der separat ausgewiesene IROM stieg um
608 bzw. 496 Byte. Beim M1 blieb die Firmware unverändert.

## Gezielte Abnahme auf drei Heltec V3

Das BLE-App-Image hatte den SHA-256
`6018b79860b414754ce1de6cb7378d3b30bb0819447bf85df3f3fd27ebd60a1a`.
Das Funkprofil war 869,525 MHz bei 62,5 kHz, SF8, CR 4/8 und −9 dBm.
Das Testband von 869,4 bis 869,65 MHz war auf 90 Promille begrenzt.
USB 5 war das Relais. Die Geräte an USB 4 und 8 dienten als Endpunkte.

Im Relaisversuch steuerten zwei unabhängige KISS-Endpunkte den Funkverkehr.
Die Gegenstation hielt das ausgehende Fenster per RNR an. Der Ursprung
empfing RR/F mit `N(R)=1` (`0x31`) und RNR/F mit `N(R)=2` (`0x55`).
Am Relais waren zwei Puffer belegt. Ein SABM/P erhielt DM/F (`0x1f`).
Die Gegenstation erhielt DISC/P (`0x53`) und antwortete mit UA/F (`0x73`).
Danach waren das Paar und seine Puffer frei. Ein frischer Aufbau lieferte
als erstes und einziges Datenpaket `fresh` mit `N(S)=0`. Der anschließende
DISC schloss beide Segmente.

Im WA8DED-Versuch nahm der UART auf USB 4 die Daten an und bestätigte
den ersten `D`. USB 8 empfing `deliver-before-disc` bytegenau und hielt
die Quittung zunächst zurück. Der Link blieb `Up`. Erst auf RR mit
`N(R)=1` (`0x21`) folgte DISC. Im zweiten Lauf erschien DISC nach zwei
`D` auch ohne RR. Beide Läufe endeten mit der UART-Linkmeldung
`DISCONNECTED`.

Der lokale Ablauf und Funkmitschnitt liegen in
`build-tests/review-fix-a/hardware.log` und `wire.hex`.
Die vorherigen TX-Band-Einstellungen wurden wiederhergestellt und
zurückgelesen. Die ursprünglichen App-Images wurden auf allen drei
Geräten zurückgespielt und per Schreibprüfsumme verifiziert.
