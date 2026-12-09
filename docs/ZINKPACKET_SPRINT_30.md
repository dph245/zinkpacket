# ZInkPacket Sprint 30 – Adaptive AX.25-Link-Parameter

Firmwarebasis ist `6d40aef`. Jeder lokale Link und jedes intelligente
Relaissegment erfasst quittierte I-Frames, wiederholte I-Frames und die
geglättete Round-Trip Time (RTT). Ein kumulatives ACK zählt alle neu
quittierten Frames. Die RTT-Stichprobe misst vom erfolgreichen TX-Abschluss
des jüngsten neu quittierten I-Frames bis zum Empfang der Quittierung.
Darin steckt auch die Wartezeit des Peers auf seine Antwort. Samples
während Recovery und mehrdeutiger Flusskontrolle bleiben außen vor.

## Einstellung und Verhalten

`set ax25.adaptive` und `set ax25.digi.adaptive` nehmen `off`, `t1`,
`maxframe` oder `both` an, solange die zugehörigen Links unten sind.
Beide Einstellungen sind flüchtig und starten mit `off`. Die Diagnose
läuft auch bei deaktivierter Adaptivität. `get ax25.data [Kanal]`
zeigt den lokalen Link. `get ax25.digi.stats [Paar]` zeigt beide
Segmente als `up_*` und `down_*`. `rtt_ms=0` bedeutet, dass es in der
aktuellen Verbindung noch keine eindeutige RTT-Stichprobe gab.

- **T1** startet bei 10 s. Die Schätzung verwendet geglättete RTT plus
  vier geglättete Abweichungen und bleibt zwischen 3 s und 30 s. Ein
  Daten-Timeout verdoppelt das zuletzt verwendete Intervall bis zur
  Obergrenze. Eine neue eindeutige Quittierung kann T1 wieder verkürzen.
  SABM, DISC, eigenständige T3-Abfragen und die lokale TX-Zulassung
  verwenden ihre bisherigen Fristen. N2 bleibt gleich.
- **MAXFRAME** startet automatisch bei 1. Acht eindeutig bestätigte
  I-Frames ohne Rückstufungsereignis öffnen das Fenster auf 2. Ein
  Daten-Timeout, REJ, Replay oder RNR ohne Quittierungsfortschritt
  setzt es auf 1 zurück. Bereits angenommene I-Frames bleiben im
  Fenster und werden regulär quittiert oder wiederholt.
- **Manuelle Werte** 1–7 bleiben über WA8DED `O` und
  `ax25.digi.maxframe` verfügbar. Ein explizites `O` auf einem
  Datenkanal hat bis zum Abbau Vorrang. `O` auf Kanal 0 sowie
  `ax25.digi.maxframe` konfigurieren den manuellen Standard für
  den Betrieb mit `off` oder `t1`. `O` fragt den konfigurierten
  Wert ab. Die CLI-Statistik zeigt das effektive Fenster.

## Funkabnahme

Die drei Heltec V3 verwendeten das BLE-Prüfimage. Im Direktversuch
war USB 4 der WA8DED-Endpunkt, USB 8 der per KISS gesteuerte Peer
und USB 5 der Funkbeobachter. Im zweiten Aufbau war USB 5 das
intelligente Relais zwischen den per KISS gesteuerten Gegenstellen
an USB 4 und USB 8. Alle Funkläufe nutzten 869,525 MHz, 125 kHz,
SF5, CR 4/8, −9 dBm eingestellte Leistung und 90 Promille TX-Limit
im Band 869,4 bis 869,65 MHz.

### Direktverbindung und Airtime

Der Vergleich zählt jeweils acht Binärframes mit vier Nutzbytes
nach acht Trainingsframes. Der Peer quittierte einzeln bei
MAXFRAME 1 und kumulativ bei MAXFRAME 2. Die Sendezeit ist aus
den am dritten Gerät empfangenen AX.25-Frames inklusive
FCS mit `LoRaRadio::getEstAirtimeFor()` berechnet. Die
Laufzeit vom Host schließt Wartezeiten ein.

| Modus | T1 | MAXFRAME | I / RR | Geschätzte Airtime | Laufzeit |
| --- | ---: | ---: | ---: | ---: | ---: |
| `off` | 10 s | 1 | 8 / 8 | 480 ms | 3,058 s |
| `both`, nach acht Quittierungen | 3 s | 2 | 8 / 4 | 368 ms | 3,098 s |

Die Airtime sank in diesem Messfenster um 23,3 Prozent. Die
geglättete RTT nach dem Training betrug in beiden Durchläufen 62 ms.
In einem Vorlauf fehlte beim Peer der erste Frame eines Zweierfensters.
Der Vorlauf endete beim Warten auf diesen Empfang und lieferte keine
vollständige Airtime-Stichprobe. Die Abnahme gab den zweiten Frame
nach Empfang des ersten in Auftrag, weiterhin vor der gemeinsamen
Quittierung beider Frames.

Für den Störfall ließ der KISS-Peer die erste Quittierung gezielt aus.
Der Beobachtungsabstand bis RR/P betrug 3,036 s. RR/F ohne Fortschritt
löste eine bytegleiche Wiederholung aus, danach folgte RR mit
Fortschritt. Das Fenster fiel von 2 auf 1, T1 stieg von 3 auf 6 s.
Die RTT blieb in der Recovery bei 63 ms. Der Austausch umfasste
zwei I-Frames, ein RR und zwei RR/P-F mit zusammen 152 ms
geschätzter Airtime. Das anschließend gesetzte WA8DED-`O7` setzte
das effektive Fenster auf 7. Nach DISC meldete `O` wieder 1.

### Unabhängige Relaissegmente

Nach acht Quittierungen in Richtung USB 8 lagen dort die RTT
bei 72 ms, T1 bei 3 s und MAXFRAME bei 2. Das Segment zu USB 4
meldete weiterhin keine RTT, 10 s T1 und MAXFRAME 1. Nach acht
Quittierungen in Gegenrichtung lagen beide Fenster bei 2 und
beide T1 bei 3 s. Die RTT des Segments zu USB 4 betrug 62 ms.

Der Peer an USB 8 ließ dann ein ACK aus. Nach 3,075 s
Beobachtungsabstand wurde auf diesem Segment RR/P empfangen.
Nach Final und Wiederholung meldete das Segment T1 6 s,
MAXFRAME 1 und eine Wiederholung. Die Gegenseite meldete
weiterhin T1 3 s, MAXFRAME 2 und null Wiederholungen.
Nach DISC waren alle Relaispaare und TX-Einträge frei.

Die Funkprüfung verwendet kontrollierten Quittungsverlust
zwischen realen Funkübertragungen. KISS-Empfangszeitstempel
enthalten auch die Zeit bis zur UART-Auswertung.

## RAM und Builds

Die ursprünglichen TX-Zeitstempel belegen 192 B im 48 Einträge
umfassenden AX.25-TX-Pool. Hinzu kommen insgesamt 384 B für Zustand,
Zähler und Alignment der 24 Segmente. Der Funkpaket-Pool behält seine
Größe. Die neue Messung und Anpassung verwenden keinen Heap. Die
Tabelle vergleicht dieselben Buildprofile mit Sprint 29.

| Companion-Profil | Statischer Linker-RAM | Änderung | Region `FLASH` | Änderung |
| --- | ---: | ---: | ---: | ---: |
| Heltec V3 BLE | 313.600 B | +576 B | 655.492 B | +352 B |
| Heltec V3 WLAN | 361.592 B | +576 B | 882.164 B | +352 B |
| ThinkNode M1 | 226.400 B | 0 B | 508.824 B | 0 B |

Die Heltec-Code-Region `irom0_0_seg` stieg um 1.280 B für BLE
und 1.328 B für WLAN. Der M1-Kontrollbuild verwendet das Profil
ohne AX.25-Link-Unterstützung.

`python3 tests/run.py run` und `python3 tests/run.py run --sanitize`
bestanden mit je 355 von 355 Tests, einschließlich ASan, UBSan und
LeakSanitizer. Die neuen Tests prüfen Zähler, kumulative ACKs,
32-Bit-Zeitüberlauf, ausgeschlossene RTT-Proben bei Replay,
geordnete Rückstufung, manuelles MAXFRAME, T1-Obergrenze und
unabhängige Relaissegmente.

## Nachweise

SHA-256 des signierten BLE-Prüfimages
`54c4ac3f89850a526f2e302753f518dc41556e671b941d5cc4b8d062d0aee64e`.
Unter `build-tests/sprint-30/` liegen der Testhost `adaptive.py`,
`repeat.log` mit der Abnahme und `repeat-wire.hex` mit den
KISS- und WA8DED-Mitschnitten. `air.log` und `air-wire.hex`
enthalten den Vorlauf.

Die drei zuvor gesicherten App-Slots wurden mit bestätigter
Schreibprüfsumme wiederhergestellt. USB 8 antwortete anschließend
über UART und Companion-TCP bei gleichzeitig geöffnetem KISS-TCP.
