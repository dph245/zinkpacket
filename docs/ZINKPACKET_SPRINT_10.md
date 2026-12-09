# ZInkPacket Sprint 10 – WA8DED-Hostmode

Im Heltec-V3-BLE-Profil kann der USB-UART transparentes KISS oder
WA8DED bedienen. Der Port arbeitet mit 115200 Baud, 8N1 und ohne
Flusskontrolle. MeshCore-Companion bleibt über BLE-NUS erreichbar.
WA8DED verwendet einen Verbindungskanal (1), den vorhandenen
Modulo-8-Link-Layer mit MAXFRAME 1 und denselben LoRa-Dispatcher.

## Einrichten

Das [Heltec-BLE-Profil](ZINKPACKET_SPRINT_7.md#heltec-v3-bauen)
bauen. Nach dem Start ist der UART im KISS-Modus. In der lokalen
MeshCore-Companion-CLI schaltet `set ax25.uart wa8ded` auf WA8DED.
Der Wechsel setzt eine geschlossene AX.25-Verbindung und einen leeren
AX.25-Sendepfad voraus. Er leert den UART-Parser und die lokale
AX.25-Adresse. `get ax25.uart` zeigt die Auswahl an.

XPacket für einen Kanal und COM1 einrichten. Als PACLEN höchstens
166 Byte wählen. Die TNC-Initialisierung in XPacket setzt das Rufzeichen
mit `I`. Den USB-UART in DOSBox auf COM1 abbilden. Der Host startet
den Binärmodus mit `JHOST1`. Für die Rückkehr zur Terminalinitialisierung
dient `JHOST0`. Nach dem Verbindungsabbau und Beenden des Hosts stellt
`set ax25.uart kiss` transparentes KISS wieder her.

## Hostmode-Umfang

| Anfrage | Antwort oder Wirkung |
|---|---|
| `I [CALL[-SSID]]` | Lokale AX.25-Adresse abfragen oder setzen |
| `C CALL[-SSID]`, `D` | Direkte Verbindung auf Kanal 1 aufbauen oder abbauen |
| `C`, `L` | Aktuellen Peer und Zustand beziehungsweise die WA8DED-Statusfelder abfragen |
| `G`, `G0`, `G1` | Ereignisse, Nutzdaten oder Linkmeldungen abholen |
| Info-Frame des Hosts, Typ 0 | Nutzdaten für eine aktive Verbindung einreihen |
| `@B`, `Y`, `V` | Sendebereitschaft, Kanalzahl und Kennung abfragen |
| `O [1–7]` | MAXFRAME-Obergrenze annehmen oder das wirksame Fenster von einem I-Frame abfragen. Seit [Sprint 20](ZINKPACKET_SPRINT_20.md). |
| `M [IUSC\|N]` | Monitor einstellen oder abfragen. Die Monitorabfrage erfolgt über `G` auf Kanal 0. Seit [Sprint 21](ZINKPACKET_SPRINT_21.md). |

Der TNC liefert Linkmeldungen mit Antwortcode 3 und binäre Nutzdaten
mit Antwortcode 7 auf Polling. Kanal 0 verarbeitet globale Abfragen.
Der erweiterte Poll auf Kanal 255 meldet einen ungültigen Kanal, damit
XPacket den klassischen Poll nutzt. Im WA8DED-Modus gehört AX.25 dem
Firmware-Link-Layer, einschließlich der Zeit vor dem Setzen eines
Rufzeichens. Transparente KISS-Sendeaufträge über BLE werden in dieser
Zeit abgewiesen.

[WA8DED Host Mode User’s Guide](https://www.ir3ip.net/iw3fqg/doc/wa8ded.htm) ·
[XPacket 1.81b8, Quellrevision 77d78cd](https://github.com/DeltaLima/Xpacket/tree/77d78cd8587302956aaa46f9a5ae7fe1031ad16a)

## Abnahme auf zwei Heltec V3 am 8. Dezember 2026

Auf USB-Port 4 und 8 lief das signierte BLE-Applikationsimage mit
SHA-256 `bc29202e315eb01ae5299226d2694a966dad58d964cab2e57bce0796797b678b`.
Die Funkstrecke lief auf 869,525 MHz bei 62,5 kHz Bandbreite, SF8, CR 4/8
und −9 dBm eingestellter Leistung. Die ursprüngliche Sendeleistung wurde
auf beiden Geräten wiederhergestellt und zurückgelesen.
[Bundesnetzagentur Vfg. 91/2025, Tabelle 3](https://www.bundesnetzagentur.de/DE/Fachthemen/Telekommunikation/Frequenzen/Allgemeinzuteilungen/_DL/vfg91_2025.pdf?__blob=publicationFile&v=3#page=17)

XPacket 1.81b8 lief unter DOSBox 0.74-3. Das archivierte Grundpaket 1.81a
lieferte die Installationsdateien, das Update 1.81b8 unter anderem
`XPACKET.EXE` mit SHA-256
`8968f2aa0bae484eb883d0110512c4c369a3b38b93a7f390ca34b2fcd076dd1f`.
DOSBox-COM1 war über Nullmodem auf Loopback und einen bytegetreuen
Adapter mit USB-Port 4 verbunden. Der erste Versuch mit DOSBox
`directserial` scheiterte beim Öffnen des Pseudoterminals. Der
Loopback-Adapter übersetzte keine WA8DED-Kommandos. Am zweiten Heltec
lief eine unabhängige Python-Gegenstelle über den physischen UART.
[XPacket-Archiv](https://dl.schorelweb.nl/HAM/PacketRadio/Xpacket/)

| Prüfung | Beobachtung |
|---|---|
| Initialisierung und Polling | XPacket sendete über COM1 `JHOST1`, sein Rufzeichen und die klassischen Status- und Poll-Anfragen. |
| Connect und Disconnect | XPacket löste den Aufbau und Abbau aus. Beide Heltecs meldeten `CONNECTED` und `DISCONNECTED`. |
| Nutzdaten | XPacket sendete `xp to peer`, die Gegenstelle `peer to xp`. Beide Texte kamen einschließlich CR bytegenau an. Ein separater direkter UART-Test mit zwei Python-Clients übertrug auch Nullbytes, ESC, XON, XOFF, `C0`, `DB` und `FF` in beide Richtungen. |
| MeshCore parallel | Je ein MeshCore-RAW-Paket pro Richtung kam während des XPacket-Pollings bytegenau über BLE an. |
| Rückkehr zu KISS | WA8DED bestätigte `JHOST0` im direkten UART-Test. Nach dem Wechsel in KISS kam im XPacket-Test ein AX.25-UI-Frame bytegenau auf dem UART des zweiten Heltec an. |

USB-Port 4 behält das Sprint-10-BLE-Release. Auf USB-Port 8 wurde das
bisherige WLAN-Applikationsimage wiederhergestellt.

## Builds und Host-Tests

| Companion-Build | Linker-Flash | Flash-Delta | Statischer DRAM bzw. RAM | RAM-Delta |
|---|---:|---:|---:|---:|
| Heltec V3 BLE | 653.812 B | +624 B | 291.240 B | +352 B |
| Heltec V3 WLAN | 880.740 B | 0 B | 341.248 B | 0 B |
| ThinkNode M1 | 506.792 B | 0 B | 226.272 B | 0 B |

Die Deltas beziehen sich auf Sprint 9. 288 Host-Tests bestanden regulär
und unter ASan/UBSan bei deaktivierter Lecksuche.
