# ZInkPacket Sprint 22 – WA8DED-Kompatibilität

## Befunde aus dem UART-Mitschnitt

Auf `1ca2f4c` quittierte der TNC die von XPacket gesendeten Kommandos
`U 0` beim Start und `U 1 Sri, Terminal im DOS.` beim Beenden mit
`INVALID COMMAND`. Der `U`-Handler fehlte. Das periodische `@B`
lieferte bisher einen aus dem AX.25-Sendefenster abgeleiteten Wert
von 0 oder 255. [Sprint-21-Mitschnitt](ZINKPACKET_SPRINT_21.md#xpacket-meldung-invalid-command)

XPacket sondiert XHOST mit `G` auf Kanal 255. In Sprint 21 erreichte
der Poll den UART als `ff ff 01 00 47`. Der DOSBox-Nullmodem-Transport
verdoppelte das führende `ff`. Mit der numerischen DOSBox-Einstellung
`transparent:1` erreichte der Poll den UART als `ff 01 00 47`.
XPacket aktiviert den erweiterten Poll, wenn die Sondierung ohne
Fehlerantwort endet.
[XPacket 1.81b8, XHOST-Sondierung](https://github.com/DeltaLima/Xpacket/blob/77d78cd8587302956aaa46f9a5ae7fe1031ad16a/XPLOAD.PAS#L183)
· [DOSBox-Nullmodem-Konfiguration](https://www.dosbox.com/wiki/Configuration%3ASerialPort)

Das `I` auf Kanal 5 kam aus `TNC_High_Channel_Init`. Diese
Routine sendet `I` mit einem erzeugten Rufzeichen beginnend beim ersten
Kanal oberhalb der XPacket-Einstellung. Sie endet bei der ersten
Antwort mit Text. Im Sprint-21-Profil waren zwei Kanäle eingestellt.
Deshalb akzeptierte die Firmware zuerst die Sondierungen auf 3 und 4
und antwortete auf 5 mit `INVALID CHANNEL`. Im Sprint-22-Testprofil
belegt XPacket alle vier verfügbaren Kanäle. Die Sondierung beginnt
direkt bei 5 und endet dort mit der erwarteten Fehlerantwort.
[XPacket 1.81b8, TNC_High_Channel_Init](https://github.com/DeltaLima/Xpacket/blob/77d78cd8587302956aaa46f9a5ae7fe1031ad16a/XPLOAD.PAS#L307)

## Umsetzung

### U und Connect-Text

`U` fragt den gespeicherten Text ab. `U 1 [Text]` und `U 2 [Text]`
aktivieren ihn und ersetzen ihn, wenn Text angegeben ist. `U 0`
deaktiviert die Ausgabe und hält den Text vor. Der Adapter akzeptiert
bis zu 120 Byte und behält Einstellung und Text beim Wechsel mit
`JHOST0` und `JHOST1`. Ein Wechsel des UART-Protokolls oder ein
Neustart setzt den Adapterzustand zurück.

TheFirmware 2.7 beschreibt CTEXT als Begrüßung für anrufende Stationen.
`//Q` ist dort eine zusätzliche Terminalfunktion von Modus 2.
Im ZInkPacket-Hostadapter verwenden beide aktiven Modi die
Connect-Text-Funktion. Bei einem neuen eingehenden Link wartet der
Adapter auf die erfolgreiche Aussendung der UA und reiht den gespeicherten
Text anschließend bytegenau in das vorhandene I-Frame-Fenster ein.
[TheFirmware 2.7, Connect-Text und ESC U](https://studylibde.com/doc/2128216/s-tnc2-@dl-%230-tf2.7--allgemeine-beschreibung-t-h-e)

### Kanal 255 und freie Puffer

`G` auf Kanal 255 antwortet mit Code 1 und einer nullterminierten
Liste aus binären Kanalnummern plus eins. Die Liste enthält wartende
Linkmeldungen, Empfangsdaten und Monitorberichte, einschließlich eines
angekündigten Monitor-Datenteils. Der folgende `G`-Poll auf dem
jeweiligen Kanal holt die Daten ab. Bei leerer Liste lautet die Antwort
`ff 00`. Kanal 255 belegt keinen Linkkontext.
[SCS PTC-II, Extended Hostmode, Abschnitt 10.5](https://www.radiomanual.info/schemi/ACC_packet/SCS_PTC-2_Ver4_user_2009.pdf#page=200)

`@B` gibt auf allen gültigen Kanälen dieselbe dezimale Anzahl freier
32-Byte-Einheiten zurück. Der Wert entsteht aus der Zahl freier Slots
mal der statischen Größe eines Paketobjekts, geteilt durch 32. Das
entspricht der historischen Einheit von TheFirmware 2.7. Auf dem
Heltec V3 ergeben 32 freie Slots den Wert 264. XPacket liest den Wert
als Zahl und verwendet ihn für seine Sendeschwellen.
[TheFirmware 2.7, Puffer und ESC @B](https://studylibde.com/doc/2128216/s-tnc2-@dl-%230-tf2.7--allgemeine-beschreibung-t-h-e)
· [XPacket, FreiePuffer](https://github.com/DeltaLima/Xpacket/blob/77d78cd8587302956aaa46f9a5ae7fe1031ad16a/XPIO.PAS#L2995)

## Hosttests und Builds

`UNIT-WA8DED-016` prüft XHOST-Leerantwort, Kanalnummern, Status, Daten,
ausstehenden Monitor-Datenteil und die Ablehnung von Kanal 5 und
fehlerhaften Abfragen. `UNIT-WA8DED-017` prüft CTEXT, `U 0`, beide
aktiven Modi, `JHOST0`, den Zeitpunkt nach UA und die Behandlung
eines erneuten SABM im bestehenden Link. Die bestehenden Hosttests
prüfen den abfragbaren Pufferwert auch bei belegtem I-Frame-Fenster.
Alle 339 Hosttests bestanden regulär und mit ASan, UBSan und LeakSanitizer.

| Companion-Build | Linker-Flash | Statischer RAM | Änderung zu `1ca2f4c` |
| --- | ---: | ---: | --- |
| Heltec V3 BLE | 654.916 B | 300.968 B DRAM | Flash gleich, DRAM +144 B, IROM +368 B |
| Heltec V3 WLAN | 881.588 B | 349.272 B DRAM | Flash, DRAM und IROM gleich |
| ThinkNode M1 | 508.824 B | 226.400 B | Flash und RAM gleich |

## Funkprüfung

XPacket 1.81b8 lief mit vier konfigurierten Kanälen in DOSBox 0.74-3
und verwendete den WA8DED-UART auf USB 4 bei 115200 Baud und 8N1.
USB 5 war das intelligente Relais und USB 8 die Gegenstation.
Alle drei Heltec V3 verwendeten das BLE-Companion-Image mit SHA-256
`cb71819b26f65b276608c99130de8ceac44ad7fdd3d2822cb55c748ecd9b3aad`.
Das Funkprofil lag bei 869,525 MHz, 62,5 kHz Bandbreite, SF8, CR 4/8
und −9 dBm eingestellter Leistung. Das TX-Band lag bei 869,4 bis
869,65 MHz mit 90 Promille Airtime.

Der vollständige Mitschnitt vom Start bis zur Antwort auf `JHOST0`
enthält 804 Anfrage-Antwort-Paare. Über das Relais liefen der
Verbindungsaufbau, der Datentransfer in beide Richtungen, die
Monitorabfrage und der reguläre Abbau.

| Prüfung | Beobachtung |
| --- | --- |
| `U 0` beim Start | `00 01 02 55 20 30` erhielt `00 00`. |
| XHOST in Betrieb | 136 Polls, davon 129 leer, sechs mit Monitor und einer mit Monitor und Kanal 1. |
| `I` auf Kanal 5 | `05 02 INVALID CHANNEL` beendete die Grenzsondierung. Dies war die einzige Code-2-Antwort im Mitschnitt. |
| `@B` | 135 Antworten mit 247, 255 oder 264 bei zwei, einem oder keinem belegten Paketplatz. |
| XPacket-Beendigung | `U 1 Sri, Terminal im DOS.` und `JHOST0` erhielten jeweils `00 00`. |

Nach `JHOST0` baute die Gegenstation einen neuen direkten Link auf
und las `Sri, Terminal im DOS.` bytegenau als verbundenen Empfang.
Beim nächsten eingehenden Connect nach `U 0` blieb der Empfang
im viersekündigen Beobachtungsfenster leer. Die Abfrage `U` lieferte
weiterhin denselben gespeicherten Text.

Die ursprünglichen TX-Band-Einstellungen wurden zurückgelesen.
Die drei zuvor gesicherten App-Slots wurden zurückgespielt und
per Schreibprüfsumme verifiziert.

Die Mitschnitte `intelligent.hex` und `decoded.txt` sowie das
Funkprotokoll `hardware.log` liegen lokal unter
`build-tests/sprint-22/`.
