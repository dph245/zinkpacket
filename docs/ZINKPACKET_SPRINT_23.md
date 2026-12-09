# ZInkPacket Sprint 23 – AX.25 T3

## Linkprüfung und Recovery

T3 beginnt mit dem bestätigten Verbindungsaufbau. Gültige I- und
S-Frames der Gegenstation aktualisieren den Zeitbezug. Nach Ablauf
fragt ein ruhiges Segment den Zustand der Gegenstation mit RR/P ab.
Bei lokaler Empfangsblockade verwendet es RNR/P. Ausstehende
I-Frames, ein wartender TX-Auftrag oder eine offene Abfrage haben
Vorrang. Der vorhandene T1-Timer beginnt erst nach TX_DONE und
verwendet im Fehlerfall den vorhandenen N2-Pfad.
[AX.25 2.2, §4.4.5.2 und §6.7.1.3](https://files.tapr.org/tech_docs/AX25/AX25.2.2.pdf#page=40)

Ein passendes RR/F oder RNR/F bestätigt die Erreichbarkeit und
startet T3 erneut, sobald die Abfrage abgeschlossen ist. Der
N2-Zähler einer abgeschlossenen Abfrage wird zurückgesetzt.
Ein S-Kommando mit Poll oder eine Antwort ohne Final beendet die
Abfrage nicht. Bei einer verspäteten passenden Final-Antwort kann der
Link einen noch wartenden Wiederholungs-Poll abbrechen. Wenn der
Dispatcher den ersten Poll lokal nicht annimmt, beginnt die nächste
Prüffrist ohne gestartete T1-Recovery.

Bleibt die Final-Antwort aus, sendet ZInkPacket den ersten Poll und
bis zu zwei Wiederholungen mit T1 von jeweils zehn Sekunden ab
TX_DONE. Nach dem letzten Timeout greift der vorhandene
Freigabepfad des Endpunkts. Bei intelligentem Digipeating löst der
endgültige Ausfall eines Segments den regulären DISC-Abbau des Paars
aus. Die beiden Segmente besitzen unabhängige T3-Zeitbezüge.

## Einstellungen

- WA8DED `@T3` fragt das Inaktivitätsintervall der lokalen
  Endpunkt-Links ab. `@T3 n` setzt es in Einheiten von 10 ms für
  alle vier Endpunkt-Links. Die Voreinstellung `18000` entspricht
  180 Sekunden. `0` schaltet die Inaktivitätsabfrage aus. Der
  akzeptierte Bereich reicht bis `65535`.
  [TheFirmware 2.6, Befehl @T3](https://ralfzimmermann.de/tf26_2.html)
  · [SYMEK TNC21S, Einheit von @T3](https://www.dl0bn.de/dc7xj/Anleitungen/TNC-21S%20Handbuch.pdf#page=23)
- `set ax25.digi.idle SECONDS` stellt das T3-Intervall für jedes
  der beiden etablierten Relais-Segmente ein. `get ax25.digi.idle`
  meldet Sekunden oder `off`. Die Voreinstellung beträgt 600
  Sekunden. `set ax25.digi.idle off` schaltet die Relais-Abfragen
  aus. Die T1/N2-Recovery für Nutzdaten arbeitet weiter.

Die Einstellungen gelten zur Laufzeit. Pro Segment entscheidet der
Zeitpunkt der letzten gültigen Aktivität, wann das konfigurierte
Intervall abläuft. Die AX.25-Spezifikation empfiehlt ein T3-Intervall
oberhalb von T1.

## Hosttests und Builds

`UNIT-AX25-LINK-012` prüft die Annahme eines gültigen Final nach
TX_DONE, die Wirkung ungültiger und nicht zugehöriger Frames sowie
die Neuberechnung von T3 nach einer späten Final-Antwort.
`UNIT-AX25-LINK-013` prüft lokale TX-Ablehnung, die zwei
Wiederholungen und die Freigabe nach Timeout.
`UNIT-AX25-SEGMENT-014` und `-016` prüfen getrennte Fristen,
RNR/F, einen einseitigen Ausfall und Slot-Wiederverwendung.
`-017` und `-018` prüfen die Daten-Recovery bei ausgeschaltetem und
kurzem T3. `UNIT-WA8DED-018` prüft Voreinstellung, Einheit,
Bereich, Abschalten und den wirksamen Zeitpunkt des nächsten Weckers.

Alle 342 Hosttests bestanden regulär und mit ASan, UBSan und LeakSanitizer.

| Companion-Build | Linker-Flash | Statischer RAM | Änderung zu Sprint 22 |
| --- | ---: | ---: | --- |
| Heltec V3 BLE | 654.916 B | 301.008 B DRAM | Flash gleich, DRAM +40 B, IROM +64 B |
| Heltec V3 WLAN | 881.588 B | 349.304 B DRAM | Flash gleich, DRAM +32 B, IROM −16 B |
| ThinkNode M1 | 508.824 B | 226.400 B | Flash und RAM gleich |

## Funkprüfung auf drei Heltec V3

Alle drei Geräte verwendeten den BLE-Companion-Build mit SHA-256
`c48f16c56ae5c015ca4a713907ee4f0f0229b6eb6827dd9428805cc2136ec4f6`.
Das Funkprofil verwendete 869,525 MHz, 62,5 kHz Bandbreite, SF8,
CR 4/8 und −9 dBm eingestellte Leistung. Das TX-Band lag bei
869,4 bis 869,65 MHz mit 90 Promille Airtime.

Für den direkten Link arbeitete USB 4 als WA8DED-Endpunkt
`ZP234-1`. `@T3` meldete zunächst `18000`. Danach wurde das
Intervall mit `@T3 1200` auf zwölf Sekunden gesetzt und zurückgelesen.
USB 5 beobachtete die Funkframes über KISS. USB 8 war zuerst ein
regulärer Firmware-Endpunkt mit dem Rufzeichen `ZP238-2` und
anschließend die stumme KISS-Gegenstation.

- **Erreichbarer Peer.** USB 5 las die beiden RR/P 12,487 und
  25,224 Sekunden nach der UA. Die jeweiligen RR/F folgten nach
  0,354 und 0,390 Sekunden. Der Link blieb verbunden.
- **Stummer Peer.** Der KISS-Endpunkt beantwortete SABM mit UA.
  Danach las er drei RR/P. Zwischen dem ersten und den beiden
  folgenden Polls lagen 10,402 und 20,774 Sekunden. Der Endpunkt
  ging nach dem letzten T1 auf `down` mit `result=timeout`. WA8DED
  meldete `LINK FAILURE`.

Im Relaisversuch arbeitete USB 5 als intelligenter Digipeater
`ZP23R-7`. USB 4 und 8 stellten die Gegenstationen über KISS.
`ax25.digi.idle 12` setzte das T3-Intervall für beide Segmente auf
zwölf Sekunden. Im Leerlauf waren auf jedem Segment mindestens
zwei RR/P–RR/F-Wechsel mit markiertem VIA-Hop zu sehen. Der
Paarstatus blieb `up=up down=up`.

Anschließend blieb USB 8 stumm. Es las den ersten RR/P und die
beiden Wiederholungen nach 12,598 und 25,662 Sekunden am UART.
Danach erhielten beide Segmente DISC. USB 4 antwortete mit UA.
USB 8 ließ alle drei DISC-Versuche unbeantwortet. Anschließend
meldete das Relais `active=0` und `buffers=0`.

Die ursprünglichen TX-Band-Einstellungen wurden zurückgelesen.
Die drei gesicherten App-Slots wurden zurückgespielt und per
Schreibprüfsumme verifiziert.

Die angegebenen Funkzeiten beziehen sich auf das Lesen am UART.
Der Mitschnitt `wire.hex`, die dekodierte Folge `decoded.txt` und
das Funkprotokoll `hardware.log` liegen unter
`build-tests/sprint-23/`.
