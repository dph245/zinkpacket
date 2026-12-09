# ZInkPacket Sprint 19 – Vier intelligente AX.25-Verbindungen

Basis ist `21ba5d8`. Ein Companion kann bis zu vier intelligente
Link-Paare zusätzlich zu seinen vier lokalen AX.25-Endpunktlinks
verwalten. Ein Paar wird über beide Rufzeichen samt SSID und den
vollständigen gerichteten VIA-Pfad zugeordnet. Ein wiederholter SABM
bleibt im vorhandenen Paar. Eine fünfte Anforderung oder ein
konkurrierender Pfad zwischen bereits verbundenen Endpunkten erhält
einen gerouteten DM, sofern der begrenzte Antwortplatz frei ist.

Die Paare teilen sich CAD, Funkwarteschlange und Airtime. Jedes
Segment kann einen verfolgten Frame und eine zusätzliche Antwort
einreihen. Weitere Antworten nutzen den vorhandenen T2-Weg.
Ein separater, nachrangiger Platz nimmt maximal eine Ablehnung auf.
Beim Einreihen bleiben mindestens vier freie Pakete für anderen
Verkehr im gemeinsamen Pool. [ADR 0023](adr/0023-ax25-segmented-digipeating.md)

`get ax25.digi.links` zeigt Kapazität, aktive Paare und belegte
Datenpuffer. `get ax25.digi.link 1` bis `4` zeigen die beiden
Linkzustände, SSIDs, Puffer und nachgelagerten Sendeversuche eines
Slots. Transparentes Digipeating bleibt die Voreinstellung.

## Speicher und Hosttests

Ein Paar nutzt je einen RX- und TX-Puffer pro Segment. Das ergibt
vier Datenpuffer je Paar und maximal 16 für die vier Paare.
Davon sind je Puffer 237 Byte für Nutzdaten reserviert.
Das BLE-ELF weist für das Relaisobjekt 5.560 B aus.
Der entsprechende Einzelkontext in Sprint 17 belegte 1.388 B.
Die TX-Verfolgung im Dispatcher wuchs zusätzlich um 240 B.

| Firmware | Linker-Flash | Statischer DRAM bzw. RAM | RAM-Delta |
| --- | ---: | ---: | ---: |
| Heltec V3 BLE | 654.660 B | 299.384 B | +4.408 B |
| Heltec V3 WLAN | 881.508 B | 349.184 B | +4.408 B |
| ThinkNode M1 Companion | 508.824 B | 226.400 B | 0 B |
| ThinkNode M1 Repeater | 304.840 B | 92.188 B | 0 B |
| ThinkNode M1 Room Server | 298.788 B | 91.740 B | −64 B |
| RAK4631 Forwarder | 298.124 B | 106.012 B | −64 B |

Die Deltas beziehen sich auf Sprint 17, dessen Firmwarecode Basis
der Sprint-18-Messung war. Die zusätzlich ausgewiesene IROM-Belegung
auf Heltec stieg um 1.536 B für BLE bzw. 1.552 B für WLAN.

322 von 322 Hosttests bestanden regulär und unter ASan/UBSan bei
deaktivierter Lecksuche. Die neuen Tests prüfen die vier Slots, den
gerouteten DM, wiederholte SABM, konkurrierende Pfade, unabhängige
Datenpuffer und die Restkapazität im gemeinsamen Paketpool. Der
Sprint-18-Messaufsatz wurde für die neue Zustandsabfrage kompiliert.

Der erste Funkversuch nach Kaltstart deckte einen Fehler in der
Paketreserve auf. Der Relais-UART zeigte drei empfangene SABM. Der Sender
erhielt keine UA und beendete den Aufbau nach drei Versuchen. Die Paketzählung
meldete vor der ersten Allokation irrtümlich null freie Einträge.
Die Abfrage liefert jetzt auch beim verzögert initialisierten Pool
die volle freie Kapazität. Ein separat gestarteter Hosttest
reproduzierte den Befund und besteht mit der Korrektur.

Ein weiterer Vorlauf mit vier Paaren zeigte, dass die neu eingeführte
T1-Frist für eine wartende RR-Antwort bei geteilter Airtime zu kurz
war. Der Mitschnitt zeigte die Datenzustellung auf Paar 2 und die RR
des Ursprungs, aber keine ausgesendete RR des Relais zur Gegenstation.
Reguläre Antworten bleiben jetzt bis zur Aussendung in ihrem
begrenzten Slot. Beim Abbau eines Paars wird dessen Antwortslot
freigegeben. Die Ablehnung eines zusätzlichen Aufbaus behält ihre
Frist.

## Drei-Heltec-Test

USB 4 war der Firmware-Endpunkt `ZP19A-1` über die Companion-CLI,
USB 5 der Digipeater `ZP19R-7`. USB 8 stellte die Gegenstationen
`ZP19B-1` bis `ZP19B-5` über einen unabhängigen seriellen
KISS-Client bereit. Jede SSID hatte eigenen Sequenz- und
Flusskontrollzustand. Alle Funkübertragungen liefen über die realen
Heltec V3 mit dem regulären BLE-Build. Das signierte App-Image
hatte den SHA-256
`54dee453850a318b85ccfe5a6c25fd65a3016cce11819674392da6c041d4cb94`.

Testprofil waren 869,525 MHz bei 62,5 kHz, SF8, CR 4/8 und −9 dBm
eingestellter Leistung. Das gemeinsame Sendeband wurde für die
Prüfung auf 869,4 bis 869,65 MHz mit 90 Promille Airtime eingestellt.
[Bundesnetzagentur Vfg. 91/2025, Tabelle 3, Band 54](https://www.bundesnetzagentur.de/DE/Fachthemen/Telekommunikation/Frequenzen/Allgemeinzuteilungen/_DL/vfg91_2025.pdf?__blob=publicationFile&v=3#page=17)

| Prüfung | Beobachtung |
| --- | --- |
| Vier Aufbauten über `ZP19R-7` | Für `ZP19B-1` bis `ZP19B-4` waren alle acht Segmente gleichzeitig `up`. |
| Fünfte Verbindung | `ZP19B-5` erhielt geroutetes DM/F. Der KISS-Mitschnitt zeigte keinen weitergeleiteten SABM. Alle vier Paare blieben aktiv. |
| Wiederholter SABM | Paar 2 beantwortete den erneut eingespeisten SABM mit UA. Es gab keinen erneuten nachgelagerten Aufbau. |
| Rückstau auf Paar 1 | Die Gegenstation antwortete mit RNR. Im Relais blieben zwei Datenpuffer von Paar 1 belegt. |
| Paare 2–4 bei Rückstau | Auf jedem Paar kamen in beide Richtungen fünf eindeutige Binärbytes bytegenau an, einschließlich `00`, `FF`, `C0` und `DB`. |
| MeshCore bei vier aktiven Paaren und Rückstau | Zwei MeshCore-RAW-Pakete kamen je in ihrer Richtung am jeweils anderen Endgerät und am Relais bytegenau an. |
| Wiederaufnahme von Paar 1 | Nach RR kamen `held-1` und `held-2` je einmal in der richtigen Reihenfolge an. Alle Datenpuffer waren anschließend leer. |
| Unabhängiger Abbau | Abbau in der Reihenfolge 3, 1, 4, 2. Nach dem ersten Disconnect blieben die übrigen drei Paare `up`. Am Ende waren alle Slots und Puffer frei. |

Die BLE-Abfrage `get ax25.digi.links` ergab in 845 Stichproben
eine beobachtete Spitze von 3 der 16 bereitgestellten Puffer.
320 Stichproben zeigten 0, 56 zeigten 1, 204 zeigten 2 und 265 zeigten
3 belegte Puffer. Die lokalen Mitschnitte liegen unter
`build-tests/sprint-19/` in `hardware-bank.log`,
`buffer-occupancy.tsv` und `target-kiss.hex`.

Nach dem Lauf wurden die vorherigen TX-Band-Einstellungen aller
drei Geräte wieder eingelesen und bestätigt. Die ursprünglich
gesicherten App-Images wurden zurückgespielt. Das Flashwerkzeug
bestätigte die Schreibprüfsummen auf allen drei Heltec.
