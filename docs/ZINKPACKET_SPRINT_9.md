# ZInkPacket Sprint 9 – AX.25-Datenübertragung

Der direkte Modulo-8-Link aus [Sprint 8](ZINKPACKET_SPRINT_8.md) überträgt
I-Frames mit PID `F0`. MAXFRAME ist 1. V(S) zählt gesendete, V(A)
bestätigte und V(R) empfangene Sequenzen jeweils modulo 8. Ein gültiges
N(R) quittiert den offenen Frame. Ein erneut empfangenes N(S) des
zuletzt übernommenen Frames löst eine Antwort aus. Die Nutzdaten werden
dabei nur einmal zur CLI übernommen.

RR meldet Empfangsbereitschaft, RNR hält den Sender bei einer belegten
Empfangsablage an und REJ fordert den fehlenden Frame an. Nach dem
vollständigen Lesen eines angestauten Frames meldet sich der Empfänger
mit RR wieder bereit. Die Ablage fasst einen Frame mit bis zu
237 Nutzdatenbytes. Gelesen wird in Abschnitten von bis zu 60 Byte.
Beim Wechsel des AX.25-Modus wird die Ablage geleert.

T1 läuft nach bestätigtem Sendeabschluss des I-Frames oder der
Statusabfrage 10 Sekunden. Nach T1 fragt der Sender mit P=1 nach dem
Empfangsstand. Meldet die Antwort mit F=1 einen fehlenden Frame und
Empfangsbereitschaft, sendet die Firmware dieselben Nutzdaten mit
demselben N(S) erneut. N2 begrenzt unbeantwortete Statusabfragen und
Wiederholungen nach REJ auf zwei Versuche. Ein mit RNR antwortender
Empfänger bleibt abfragbar, bis er wieder bereit ist. T2 lässt einen neu übernommenen I-Frame ohne P-Bit
nach einer Sekunde quittieren. Antworten mit F-Bit werden unmittelbar
in die gemeinsame Sendewarteschlange eingereiht. CAD und Airtime-Regeln
gelten auch für diese Antworten.
[AX.25 2.2, Abschnitte 6.4 und 6.7](https://files.tapr.org/tech_docs/AX25/AX25.2.2.pdf#page=50)

## Bedienen

Die AX.25-Verbindung wie in Sprint 8 aufbauen. Über die lokale Companion-CLI
auf dem Sender beispielsweise `ax25 sendhex 0041c0dbff` eingeben.
`get ax25.data` zeigt Sequenznummern, den offenen Sendeauftrag und die
Zähler. Auf dem Empfänger liefert `ax25 read` in diesem Beispiel
`more=0 data=0041c0dbff`. Bei `more=1` folgen weitere Abschnitte desselben
Frames. `empty` zeigt eine leere Ablage an.

Der KISS-Modus bleibt transparent und ist beim Start aktiv. Die native
Verarbeitung und KISS teilen sich die AX.25-Zuständigkeit gemäß Sprint 8.

## Abnahme auf zwei Heltec V3 am 8. Dezember 2026

Auf USB-Port 4 und 8 lief das signierte BLE-Release mit SHA-256
`d9bfc005816f1cd2db2b2710840f916337f48d762772eeb44135d93870f3a326`.
Die Nutzdaten-CLI wurde über Python und Bleak geprüft, UART-KISS
zusätzlich über PySerial. Die Funkstrecke lief auf 869,525 MHz bei
62,5 kHz Bandbreite, SF8, CR 4/8 und −9 dBm eingestellter Leistung.
[Bundesnetzagentur Vfg. 91/2025, Tabelle 3](https://www.bundesnetzagentur.de/DE/Fachthemen/Telekommunikation/Frequenzen/Allgemeinzuteilungen/_DL/vfg91_2025.pdf?__blob=publicationFile&v=3#page=17)

| Prüfung | Beobachtung |
|---|---|
| I-Frames und MeshCore | Je ein I-Frame pro Richtung kam bytegenau an, darunter Nullbyte, `C0`, `DB` und `FF`. Bei aktiver Verbindung kam auch je ein MeshCore-RAW-Paket pro Richtung bytegenau an. |
| RNR und RR | Bei ungelesener Empfangsablage blieb N(R) beim zweiten Frame unverändert. Nach dem Auslesen meldete RR wieder Empfangsbereitschaft. Der zweite Frame wurde wiederholt und empfangen. |
| Verlust und Wiederholung | USB-Port 8 stand während des ersten I-Frames auf 869,600 MHz und SF7. Der Sender meldete den Sendeabschluss. Die Empfangsablage blieb leer. Nach Rückkehr zur ursprünglichen Empfangskonfiguration folgten T1-Statusabfrage und eine I-Wiederholung. Der Empfänger stellte diese bytegenau und einmalig zu. |
| Doppelte Nutzdaten | Die transparente KISS-Gegenstelle sendete dasselbe I-Frame mit P=1 zweimal. Beide Antworten waren RR mit F=1 und N(R)=1. Die CLI lieferte die 74 Nutzdatenbytes einmal in zwei Abschnitten. Der Duplikatzähler stieg um eins. |
| Transparenter KISS-Modus | Nach Umschalten beider Geräte kam ein I-Frame bytegenau über BLE und UART an. Die Firmware sendete dabei keine Antwort. |

Die Firmware meldete bei der Abnahme keinen erzwungenen Sendestart.
Funkprofil, CAD-Offset und Sendeleistung wurden nach dem Verlustversuch
wiederhergestellt und zurückgelesen. USB-Port 4 behält das BLE-Release.
Auf USB-Port 8 wurde das bisherige WLAN-Applikationsimage wiederhergestellt.

## Builds und Host-Tests

| Companion-Build | Linker-Flash | Flash-Delta | Statischer DRAM bzw. RAM | RAM-Delta |
|---|---:|---:|---:|---:|
| Heltec V3 BLE | 653.188 B | +256 B | 290.888 B | +520 B |
| Heltec V3 WLAN | 880.740 B | +240 B | 341.248 B | +512 B |
| ThinkNode M1 | 506.792 B | 0 B | 226.272 B | 0 B |

Die Deltas beziehen sich auf Sprint 8. 284 Host-Tests bestanden regulär und unter ASan/UBSan bei deaktivierter
Lecksuche. Die neuen Fälle decken MAXFRAME 1, den Sequenzsprung 7→0 in
beiden Richtungen, ungültige Quittungen, REJ, RNR, T1, T2 und N2 ab.
