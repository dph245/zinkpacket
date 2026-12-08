# ZInkPacket Sprint 11 – Regionale TX-Grenzen

Basis ist der Sprint-10-Commit `2a70efc`. Der gemeinsame Dispatcher prüft
eine optionale TX-Bandgrenze für MeshCore und AX.25. AX.25 verwendet
die vorhandene ZInkCore-Frequenzkonfiguration und die vom Funkchip
unterstützten Presets. Die Bandprüfung berücksichtigt die beim Senden
verwendete Modembandbreite einschließlich temporärer Presets.

Die lokale CLI speichert die Einstellung in `prefs.json` und wendet sie
sofort an. Auf Forwardern gilt sie pro Funkmodul.

| CLI | Funktion |
| --- | --- |
| `get radio.txband` | Bandgrenzen und Duty-Limit anzeigen |
| `set radio.txband <untergrenze_hz> <obergrenze_hz> <duty_promille>` | Bandgrenzen und Duty-Limit setzen |
| `set radio.txband off` | Optionale Bandgrenzen deaktivieren. Werkseinstellung |

Die Airtime-Regel verwendet das gemeinsame Sendebudget und die
geschätzte Modem-Airtime. Bei gesetzter Grenze folgt auf jede Sendung
eine aus der Airtime berechnete Funkpause. Auch Managementpakete müssen
das Budget einhalten. Das Firmware-Limit ist eine budget- und
abstandsbasierte Schätzung. Die tatsächlich abgestrahlte Airtime über
ein gleitendes Messfenster wurde nicht erfasst.

## Verifikation

- 290 von 290 Hosttests regulär und mit ASan/UBSan bestanden.
  LeakSanitizer war deaktiviert.
- Die Hosttests prüfen die Bandkante mit 203 kHz, den erneuten Check nach
  einem Bandbreitenwechsel, gemeinsames Pacing, das Laden eines
  2,4-GHz-Intervalls und getrennte Einstellungen für Forwarder-Funkmodule.
- Firmware gebaut für Heltec V3 Companion BLE und WLAN, ThinkNode M1
  Companion, Repeater und Room Server sowie RAK4631 Forwarder mit RAK13300.
- Die ursprüngliche Änderung bis `47371ca` wurde auf dem Host und per Firmware-Build geprüft.

| Companion-Build | Linker-Flash | Delta | Statischer DRAM bzw. RAM | Delta |
| --- | ---: | ---: | ---: | ---: |
| Heltec V3 BLE | 653.972 B | +160 B | 291.256 B | +16 B |
| Heltec V3 WLAN | 880.836 B | +96 B | 341.264 B | +16 B |
| ThinkNode M1 | 507.656 B | +864 B | 226.272 B | 0 B |

Bei den Heltec-Builds wächst zusätzlich das separat ausgewiesene
`irom0_0_seg` um 832 B (BLE) bzw. 800 B (WLAN). Die Deltas beziehen
sich auf die gleich konfigurierten Sprint-10-Builds.

## Nacharbeit aus dem Review der Sprints 1–10

Die tatsächliche Modembandbreite und die gemeinsame Prüfung bei aktiver
Funkrichtlinie waren bereits mit `47371ca` korrigiert.

| Befund | Korrektur und Nachweis |
| --- | --- |
| Ein fälliges Adminpaket kann AX.25 bei leerem Budget freigeben. | Bei ausgeschalteter Funkrichtlinie wählt der Dispatcher gezielt ein fälliges MeshCore-Adminpaket. Der Hosttest prüft, dass der ältere AX.25-Frame erst nach dem Auffüllen des Guthabens sendet. |
| Eine während der Funkpause eingereihte UA kann zu einem einseitig verbundenen Link führen. | Eingehender SABM öffnet den Link erst nach erfolgreichem UA-Sendeabschluss. Nach dem Antwortfenster von 10 s wird ein ausstehendes UA verworfen. Ein neuer SABM eröffnet ein neues Antwortfenster. Hosttests prüfen Funkpause und Zeitüberlauf. |
| Ein voller Paketpool kann DISC verschlucken. | Die Freigabe wartet auf UA und versucht die Einreihung bei vorübergehend vollem Pool erneut. Nach Ablauf des Antwortfensters wird die lokale Verbindung auch bei dauerhaft vollem Pool freigegeben. Beide Pfade sind im Hosttest abgedeckt. |
| WA8DED kann ungelesene Daten einer vorigen Verbindung unter einem neuen Peer liefern. | Der Link leert den Empfangspuffer beim Sessionwechsel. |
| Eine getrennte Station antwortet auf RR mit Poll-Bit nicht. | Direkt adressierte Poll-Kommandos erhalten DM mit Final-Bit. |
| WA8DED meldet bei eigener Empfangsblockade den falschen Zustand. | `L` meldet die lokalen Busy-Zustände gemäß WA8DED, darunter Code 7 bei alleiniger lokaler Blockade. |

Die betroffenen Zustände sind in [AX.25 2.2, §§ 4.3.3 und 6.3](https://files.tapr.org/tech_docs/AX25/AX25.2.2.pdf)
und im [WA8DED Host Mode User’s Guide, Kapitel 7](https://www.ir3ip.net/iw3fqg/doc/wa8ded.htm#CH7)
beschrieben. Das lokale Antwortfenster gilt für ZInkPacket. Ein fremder
TNC kann eine andere T1-Einstellung verwenden.

### Verifikation der Review-Korrekturen

- 297 von 297 Hosttests regulär und mit ASan/UBSan bestanden.
  LeakSanitizer war deaktiviert.
- Lokale Builds für Heltec V3 Companion BLE und WLAN, ThinkNode M1
  Companion, Repeater und Room Server sowie RAK4631 Forwarder mit RAK13300.
- Das signierte Heltec-BLE-Testimage hatte den SHA-256
  `755a13b7e88e211a71010200ff25e46768e7bf757c7a6847a058f83626401e7f`.
  Die beiden Testgeräte waren an USB-Port 4 und 8 angeschlossen. Die
  Teststrecke nutzte 869,525 MHz, 62,5 kHz, SF8, CR 4/8 und −9 dBm
  eingestellte Leistung. Das konfigurierte Band war im Test
  869,4 bis 869,65 MHz. [Bundesnetzagentur Vfg. 91/2025, Tabelle 3](https://www.bundesnetzagentur.de/DE/Fachthemen/Telekommunikation/Frequenzen/Allgemeinzuteilungen/_DL/vfg91_2025.pdf?__blob=publicationFile&v=3#page=17)
- XPacket 1.81b8 unter DOSBox 0.74-3 initialisierte COM1 und pollte
  den WA8DED-Kanal. Beide Heltecs bestätigten Connect und Disconnect.
  Die Nutzdaten einschließlich CR, parallele MeshCore-RAW-Pakete über
  BLE und ein UART-KISS-Frame nach der Rückkehr zu KISS kamen bytegenau an.
- Der unabhängige KISS-Client erhielt DM mit F=1 auf RR mit P=1.
  Nach einem ungelesenen I-Frame meldete das Heltec auf das nächste I-Frame
  RNR und über WA8DED Status 7. Nach DISC und Aufbau mit einer anderen
  AX.25-Adresse lieferte der Host nur deren neue Nutzdaten.
- Eine MeshCore-Sendung bei einem auf 1 % gesetzten Airtime-Limit hielt
  den antwortenden Heltec über den Verbindungsversuch hinweg zurück.
  Der anrufende Heltec ging nach drei SABM und 32,3 s in den Timeout.
  Der Empfänger verwarf die UA-Antworten, gab den Kanal frei und
  meldete keinen AX.25-Sendeabschluss. Budgeterschöpfung und voller
  Paketpool wurden separat mit gezielten Hosttests geprüft.
- Auf beiden Heltec wurde der vor dem Test gesicherte App-Bereich
  wiederhergestellt. Das Flashwerkzeug bestätigte beide Schreibprüfsummen.

| Companion-Build | Linker-Flash | Delta | Statischer DRAM bzw. RAM | Delta |
| --- | ---: | ---: | ---: | ---: |
| Heltec V3 BLE | 654.036 B | +64 B | 291.272 B | +16 B |
| Heltec V3 WLAN | 880.868 B | +32 B | 341.280 B | +16 B |
| ThinkNode M1 | 507.804 B | +148 B | 226.336 B | +64 B |

Die Deltas beziehen sich auf `47371ca`. Bei den Heltec-Builds wächst
zusätzlich `irom0_0_seg` um 464 B in beiden Profilen.

## Nachreview von `f38ff8b`

Die drei Reproduktionen wurden in den Hosttests übernommen. Alle drei
schlugen auf `f38ff8b` fehl und bestehen mit den Korrekturen.

| Regressionstest | Geprüftes Verhalten |
| --- | --- |
| `UNIT-DISPATCH-AX25-008` | A beendet den Verbindungsversuch bei 30.400 ms. B meldet erst bei 30.450 ms ein gesendetes UA. A bleibt getrennt und sendet DM mit F=0. B gibt den Link nach Empfang dieses DM ebenfalls frei. |
| `UNIT-DISPATCH-AX25-009` | A verarbeitet ein gültiges UA bei 30.390 ms. Bei B läuft die Antwortfrist bei 30.400 ms ab. Der Dispatcher liefert TX_DONE bei 30.401 ms. Der ausstehende TX-Abschluss bleibt erhalten, beide Links sind danach verbunden. |
| `UNIT-WA8DED-007` | Auf die I-Frames mit N(S)=0, 2 und 1 folgen ein REJ und ein RNR, solange der Host den ersten Frame nicht abgeholt hat. `L` liefert Status 13. Der bestehende Fall ohne offenes REJ liefert weiter Status 7. |

Die Antwortfrist begrenzt das Einreihen und den Sendestart. Nach einem
vom Dispatcher akzeptierten Sendestart entscheidet der Funkabschluss
über den lokalen Zustand. Bei abweichenden Fristen stellt der Austausch
des DM den gemeinsamen getrennten Zustand wieder her, sobald das DM
empfangen wurde. Das Nachreview verwendet dafür den bestehenden
AX.25-Link-Layer und den gemeinsamen Dispatcher.
[AX.25 2.2, §§ 6.3.5–6.3.6 und Figure C4.5](https://files.tapr.org/tech_docs/AX25/AX25.2.2.pdf) ·
[WA8DED Host Mode User’s Guide, Kapitel 7](https://www.ir3ip.net/iw3fqg/doc/wa8ded.htm#CH7)

300 von 300 Hosttests bestanden regulär und unter ASan/UBSan bei
deaktivierter Lecksuche. Die Firmware-Builds deckten Heltec V3 Companion
BLE und WLAN, ThinkNode M1 Companion, Repeater und Room Server sowie
RAK4631 Forwarder mit RAK13300 ab. In den Companion-Builds blieben die
statische RAM-Belegung und die ausgewiesene FLASH-Region gleich.
Bei Heltec wuchs der separat ausgewiesene IROM um 176 B (BLE) bzw. 144 B
(WLAN). Die Korrekturen wurden im Rahmen des Nachreviews auf dem Host
geprüft.
