# ZInkCore – Projektübergabe

Stand 5. Dezember 2026. `0.2.6-zinkcore` ist auf GitHub veröffentlicht
und basiert auf ZephCore 1.18.3. Die sechs lokalen Geräte- und Rollenbuilds
liegen in `firmware/`. Die Änderungen stehen in den
[Release Notes](releasenotes/RELEASE_NOTES_0.2.6-zinkcore.md).
Dauerhafte Regeln stehen in [AGENTS.md](AGENTS.md). Bedienung, Implementierung und die
bisherigen Ressourcenmessungen stehen in [docs/THINKNODE_M1_EINK.md](docs/THINKNODE_M1_EINK.md).

## Gemeinsame Codebasis für ZInkCore und ZInkPacket

Der lokale Integrationsbranch `codex/zinkcore-027-integration` setzt die
42 ZInkPacket-Commits von `df146cc` auf ZInkCore `9d09bce` auf. Dieser
Stand enthält den veröffentlichten Dateibaum von `0.2.7-zinkcore` und
ZephCore 1.19.0. Der Anwender meldet für das veröffentlichte Image
unauffälligen Companion-Betrieb mit fremden Companions, auch über ein bis
zwei Hops.

Standard-Companions behalten die ZInkCore-Kennung in `ver` und BLE Device
Information. Die Paketfunkprofile wählen den AX.25-Funkpfad zur
Compilezeit. Die bestehende T1000-E-BLE-KISS-Konfiguration ist im
Integrationsbranch enthalten. Die veröffentlichten 0.2.6- und 0.2.7-Notizen
entsprechen dort ihren Release-Ständen. Die Paketfunkänderungen stehen
in den [unveröffentlichten Notizen](releasenotes/RELEASE_NOTES_0.2.8-zinkcore.md).

Die Hostsuite bestand regulär und mit ASan, UBSan und LeakSanitizer
jeweils 377/377 Fälle. `UNIT-CHAT-012` prüft die tatsächliche
TX-Reihenfolge von Flood-ACK, Pfadantwort, AX.25 und normalem Flood bei
gemeinsamer Airtime-Begrenzung. Alle 47 Board-Manifeste bestanden.
Pristine-Builds mit Zephyr `add26c03d61f` und SDK 1.0.1:

| Profil | Flash | Statisches RAM bzw. internes DRAM |
| --- | ---: | ---: |
| M1 Companion | 507212 B | 226784 B |
| M1 Repeater | 303488 B | 92252 B |
| M1 Room Server | 297356 B | 91804 B |
| T-Echo Companion | 435908 B | 221856 B |
| T1000-E Companion mit BLE/USB-KISS | 410636 B | 240280 B |
| Heltec V3 Companion mit BLE/UART-KISS | 655668 B | 314160 B |
| Heltec V3 Companion mit TCP-KISS | 882340 B | 362160 B |
| Heltec V3 Hybrid-Repeater | 956804 B | 377928 B |

Gegenüber dem veröffentlichten 0.2.7-Build belegt der M1 Companion
1508 B zusätzliches Flash und 64 B zusätzliches statisches RAM. Das
T1000-E-KISS-Profil liegt 1812 B Flash und 512 B statisches RAM über dem
vorherigen Build bei `df146cc`. Das Hybrid-Profil lässt 2744 B Platz
im Linker-DRAM-Segment.

Kconfig, Compiler-Eingaben und ELF-Symbole wurden für die vier
MeshCore-Profile geprüft. Für die AX.25-Profile wurde die jeweils
aktivierte Implementierung im ELF geprüft. Geräteabnahme, ACK-Fallback
unter gezielt fehlendem ACK sowie gleichzeitiger MeshCore-, AX.25- und
MQTT-Betrieb des Integrationsstands stehen aus.

## Lokaler ZephCore-1.19.0-Teststand vom 11. Dezember 2026

Der Testbranch `codex/zephcore-1.19.0-test` übernimmt den normalen ZInkCore-Stand
`015f9ce` von der bisherigen Basis `c6e4958` auf den Release-Tag `0076c92`.
`upstream/dev` stand beim Abgleich auf `5af043e`. Die Firmware wurde aus
`94bf4be29d827952e8cf7d20716542eb8e37e799` gebaut. `ver` meldet
`ZInkCore 0.2.6 (based on ZephCore 1.19.0)`.

Die Hostsuite bestand regulär und mit ASan, UBSan und LeakSanitizer jeweils
283/283 Fälle. `UNIT-CHAT-011` prüft den Wechsel von direktem ACK auf Flood
bei einer wiederholten Nachricht. `UNIT-CHAT-012` prüft die Priorität von
gefluteten ACKs und Pfadrückgaben in der Weiterleitungsqueue. `UNIT-RHOLD-001`
bis `004` prüfen Routenerkennung, Freigabe und Wiederholungserkennung.
Die Manifestprüfung bestand alle 47 Einträge.

Pristine-Builds mit Zephyr `add26c03d61f469481fefca6256da82a3aff831a`
und SDK 1.0.1. Die Differenzen beziehen sich auf `015f9ce` mit denselben
Board- und Rollenkonfigurationen, gemessen am Linkergebnis.

| Board und Rolle | Flash | Statisches RAM | Flash-Differenz | RAM-Differenz |
| --- | ---: | ---: | ---: | ---: |
| ThinkNode M1 Companion | 505704 B | 226720 B | +1832 B | +448 B |
| ThinkNode M1 Repeater | 301968 B | 92188 B | +904 B | +128 B |
| LilyGO T-Echo Companion | 434400 B | 221792 B | +1768 B | +448 B |
| ThinkNode M1 Room Server | 295856 B | 91740 B | | |

In `firmware/zephcore-1.19.0-test/` liegen drei Test-UF2 für Companion und
Repeater mit SHA-256-Prüfsummen und Lizenztexten. Blocknummern, Adressbereich
und Nutzdaten wurden gegen das zugehörige `zephyr.bin` geprüft.

Für die HF-Abnahme zuerst eine bestätigte Direktnachricht über einen Repeater
als Referenz erfassen. Dann den ersten direkten ACK gezielt ausfallen lassen
und im Paketmitschnitt prüfen, ob der erste Wiederholungsversuch per Flood
quittiert wird und die App die Nachricht einmal anzeigt und bestätigt.
Bei wartendem normalem Flood-Verkehr die Reihenfolge der bereits fälligen
ACKs und Pfadrückgaben prüfen. HF, M1-Nearby, BLE und Display-Wakeup sind
noch auf Geräten zu prüfen.

## Repository und Entwicklungslinie

| Referenz am Stichtag | Stand | Bedeutung |
| --- | --- | --- |
| `origin/zinkcore/dev` | Entwicklungsbranch | Firmwareentwicklung und Projektdokumentation |
| Release-Tag `0.2.6-zinkcore` | `5fdc375` | Veröffentlichter Firmwarestand 0.2.6 |
| Release-Tag `0.2.5-zinkcore` | `cb7bba7` | Veröffentlichter Firmwarestand 0.2.5 |
| Release-Tag `0.2.4-zinkcore` | `54295b5` | Veröffentlichter Firmwarestand 0.2.4 |
| Release-Tag `0.2.3-zinkcore` | `23827db` | Veröffentlichter Firmwarestand 0.2.3 |
| `zinkcore/nearby-last-heard`, lokal und auf GitHub | `75c7524` | Historischer Nearby-Branch mit eigenem SX126x-CAD-Backport |
| ZephCore-Basis des veröffentlichten ZInkCore 0.2.4 | `eb84ba2` | Gemeinsame Basis mit `zinkcore/dev` vor dieser Integration |
| Release-Tag `1.18.3-zephcore` und `upstream/dev` | `c6e4958` | ZephCore-Stand des lokalen Integrationsbranches |

`origin` zeigt auf `git@github.com:dph245/ZInkCore.git`, `upstream` auf
`https://github.com/liquidraver/ZephCore.git`. Die Branchstände und der
Standardbranch wurden auf GitHub abgefragt.

Das Projekt begann mit einer Machbarkeitsanalyse einer von InkCore inspirierten
Oberfläche. Danach wurde der erste native M1-Meilenstein aus einem getrennten
Arbeitsstand mit gesichertem Arbeitsbaum und byteweise geprüften Änderungen auf
die ursprüngliche ZephCore-Historie zurückgesetzt. Der Fork behält diese
Abstammung. Die ursprüngliche ZephCore-Basis war `de9471b`. Mit
`e58ec4e` gelangte die Integration von `eb84ba2` nach `zinkcore/dev`.
Der Zephyr-Pin für 0.2.3 und 0.2.4 ist
`54b1e23b9ce303480ccbcab4b80d6f2f8442dac1` in
[zephcore/west.yml](zephcore/west.yml). Den Netto-Diff des veröffentlichten
Stands 0.2.3 zeigt `git diff eb84ba2..23827db`.

## Companion-CLI für Nachrichtenalarme

- `get msg.alerts` und `set msg.alerts dm|all|default` verwenden dieselbe
  gespeicherte Einstellung wie das M1-Menü. Sie steuert Ton und
  LED-Erinnerung, solange die Companion-App getrennt ist.
- Der Maintainer hat das DM-Paging auf dem T1000-E Companion mit der lokalen
  Pager-Test-UF2 bestätigt. Der Build meldet `0.2.6-zinkcore` und basiert auf
  `1ce3cae` plus dieser CLI-Änderung. Blockfolge, Startadresse `0x27000` und
  Nutzdaten der UF2 wurden gegen `zephyr.bin` geprüft. Der SHA-256 lautet
  `5829854ecebdba8238c3cae19210645210f2519620d20f66ffd050e8a8097eb2`.
- 268 von 268 Hosttests bestanden regulär und mit ASan/UBSan bei deaktivierter
  Leckprüfung. Pristine Builds mit SDK 1.0.1 bestanden für T1000-E,
  ThinkNode M1 und LilyGO T-Echo als Companion sowie T1000-E als Repeater.
  Beim T1000-E Companion stieg der Flashbedarf um 232 B. Der statische
  RAM-Bedarf blieb bei 218.080 B.

## Integration des veröffentlichten ZephCore 1.18.3

Das ZephCore-Release vom 3. Dezember 2026 zeigt auf
`c6e4958c49d5961e6d135f6e846e88f93587c18d`. Für
`codex/zephcore-1.18.3` wurden die Fork-Commits von `5d2a1da` auf
diesen Stand rebasiert. Der gepinnte Zephyr-Commit ist
`add26c03d61f469481fefca6256da82a3aff831a`.

Für den M1 relevant sind der SX126x-RX-Busy-Pfad bei aktivem `rxduty`, die
Sendewarteschlange sowie das Korrigieren einer vorgehenden Uhr ohne
Rücksprung. Repeater unterdrücken beschädigte Kopien bereits weitergeleiteter
Floods. Der SX126x-CAD-Fix war bereits in 0.2.4 und behält seinen
Regressionstest. Die neue Forwarder-Rolle benötigt zwei Funkmodule.
Details stehen in den [ZephCore-Release-Notes](releasenotes/RELEASE_NOTES_1.18.3-zephcore.md).

Der Fork behält `zc.ble_name` und das Scanformat aus ADR 0012. Der von
Upstream freigegebene Remote-CLI-Zugang nutzt dieselbe Einstellung. Der
CFB-Patch trägt die Nummer 0022, da Upstream 0020 für INA219 belegt.

### Validierung der Integration

- Der Quellstand `f6576a2` bestand 255 von 255 Hosttests regulär und mit
  ASan/UBSan bei deaktivierter Leckprüfung. 47 Boardmanifeste waren fehlerfrei.
- Pristine Builds mit SDK 1.0.1 bestanden für ThinkNode M1 Companion und
  Repeater, LilyGO T-Echo, T1000-E und Heltec T114 als Companion, RAK4631 als
  Forwarder mit RAK13300, Room Server und KISS-Modem, Heltec WiFi LoRa 32 V3
  als Observer und Heltec WiFi LoRa 32 V4 als Companion mit Sysbuild.
  Beim M1 Companion, M1 Repeater und T-Echo Companion wurden UF2-Blockfolge,
  Adressen und Nutzdaten gegen `zephyr.bin` geprüft.
- M1-Linkerwerte gegenüber dem 0.2.4-Release-Build `54295b5` (alt → neu):
  Companion 442.788 → 446.960 B Flash und 225.952 → 226.208 B statischer RAM.
  Repeater 295.508 → 300.368 B Flash und 88.348 → 92.060 B statischer RAM.
- Hardwaretests für SX126x-Empfang mit und ohne RX-Duty-Cycle, Nearby,
  E-Paper-Wake und BLE einschließlich der gespeicherten Scan-Namen stehen aus.

## Implementiert

| Commit | Ergebnis |
| --- | --- |
| `dc7cad8` | Native M1-Statusseite mit Akkustand, Funkbereitschaft inklusive RX-Duty-Cycle und Anzahl wartender App-Nachrichten. Einzeldruck und Doppeldruck der Seitentaste navigieren vorwärts und zurück. Die Aktionstaste aktualisiert den Status. |
| `e943a0a`, `4d4d40e` | Nearby entstand aus passiv gehörten Repeater-Adverts und wurde um Last Heard aus empfangenen Floods, Paket-SNR/RSSI, 30-Sekunden-Ablauf, Sortierung und Seitenwechsel erweitert. |
| `325dac4` | ZInkCore-Branding auf Anzeige, BLE-Scanname und Device Information, USB, CLI und Release-Artefakten. `ver` nennt auch die ZephCore-Basis. |
| `d05add0`, `50d15c2` | Korrektur der Umlautdarstellung und kräftiger Terminus-basierter 8×16-Bitmap-Font inklusive Umlauten und ß. Bei jeweils 10 px Rand passen 22 Zeichen pro Zeile. Die SIL Open Font License liegt bei der Fontquelle. |
| `e58ec4e` | Integration von 0.2.1 auf Basis von ZephCore `eb84ba2`. Der SX126x-CAD-Fix aus ZephCore kodiert die voreingestellten vier Symbole korrekt, der Fork behält den Regressionstest aus `88a9667`. Der E-Paper-Controller geht beim Ausschalten des Displays in Deep Sleep und wacht beim nächsten Zeichnen auf. |
| `b7ea437`, `68da3c7` | 0.2.2 führte einen separaten BLE-Scan-Kurznamen ein. `set ble.name <shortname>` speichert ihn getrennt vom Mesh-Knotennamen, ein Neustart aktiviert ihn. `get ble.name` liest die Einstellung, `set ble.name default` stellt die Ableitung aus dem Mesh-Knotennamen wieder her. |
| `2156793`, `088a587`, `23827db` | 0.2.3 ergänzt `KM` in Nearby, eine lokale Direktnachrichtenansicht und `Msg alerts`. Das Versionsfeld meldet `0.2.3-zinkcore`. |
| 0.2.4 auf `zinkcore/dev` | Der M1 öffnet eingehende DMs automatisch. Die Startseite zeigt Firmwareversion und Builddatum. Ein langer Druck auf Page schaltet das Frontlicht mit optionalem Quittungston um. Die Companion-Seite `Light time` speichert die Beleuchtungsdauer. |
| `5700b29`, `1830c8c`, `e467b79`, `24843fc` | 0.2.5 prüft GNSS-Kalenderdaten vor der Zeitsynchronisation, aktualisiert die GPS-Seite bei bestätigtem Fix und zeigt O und V in den Tastenhinweisen. M1-DMs zeigen Empfangszeit und unterstützte Emojis einschließlich 🫎. |
| `5fdc375` | 0.2.6 verwendet auf den M1-Companion-Seiten proportionale Noto Sans SemiCondensed Bold. Kompakte Seiten sind zentriert. DM und Nearby beginnen an festen Positionen und zeigen unterstützte GNU-Unifont-Emojis. |

Der Fork übernimmt die ZephCore-Rollen Companion, Repeater, Room Server,
Observer, KISS-Modem und Forwarder. Das M1-Boardmanifest baut Companion
und Repeater.
Für Storage, BLE, GPS, Funk und die übrigen Boards gelten
[Architektur](docs/ARCHITECTURE.md), [Design](docs/DESIGN.md) und die
[Board-Matrix](docs/supported_boards.md).

### Nearby auf dem ThinkNode M1 Companion

- Geöffnete Seite verarbeitet Floods inklusive Transport-Floods vor der
  Mesh-Deduplizierung. Ein akzeptierter, signaturgeprüfter Repeater-Advert
  ohne Hop kann ebenfalls einen Eintrag liefern. TRACE und Direktpfade haben
  andere Semantik. SNR und RSSI stammen vom jeweiligen Empfang.
- Zwei- und Drei-Byte-Präfixe werden nur bei einem eindeutigen passenden
  Repeater-Kontakt aufgelöst. Auch andere Kontakttypen zählen bei der
  Mehrdeutigkeitsprüfung. Unbekannte Präfixe erscheinen hexadezimal mit den
  tatsächlich vorhandenen Bytes. Ein-Byte-Hops behalten immer das Fragezeichen.
- Bis zu 16 Einträge im RAM, davon bis zu neun pro Seite. Aufgelöste längere
  Präfixe und direkte Adverts werden per vollständigem öffentlichem Schlüssel
  zusammengeführt. Unaufgelöste und Ein-Byte-Hops bleiben präfixbezogen.
  Bei voller Tabelle verdrängt ein neuer Eintrag den ältesten.
- Kurzer Aktionsdruck wechselt zwischen `TIME`, `SNR (dB)`, `RSSI (dB)` und `KM`.
  Nur der gewählte Wert erscheint pro Zeile. Eine Sekunde halten und loslassen
  blättert seitenweise mit Umlauf.
- `KM` zeigt die Luftlinie mit einer Nachkommastelle und sortiert nach
  aufsteigender Entfernung. Grundlage sind die eingestellte oder zuletzt per
  GPS aktualisierte Companion-Position und die Koordinaten aus Repeater-Advert
  oder Kontakt. Einträge ohne berechenbare Entfernung zeigen `-` und folgen
  danach. Das gilt auch für unbekannte, mehrdeutige und Ein-Byte-Hops.
- Empfangsauswertung läuft nur bei geöffneter Seite, auch bei ausgeschaltetem
  Frontlight. Ein Einmal-Timer entfernt Einträge nach 30 Sekunden auch bei
  Funkstille. Beim Wiederöffnen werden abgelaufene Einträge verworfen.
  Status und Nearby bündeln sichtbare Empfangsänderungen standardmäßig über
  fünf Sekunden. Die Frame-Signatur unterdrückt gleiche Panel-Refreshs.

Die Einstiegspunkte für Änderungen sind
[NearbyRepeaters.h](zephcore/app/NearbyRepeaters.h),
[CompanionMesh.cpp](zephcore/app/CompanionMesh.cpp),
[ui_mesh_actions.cpp](zephcore/helpers/ui/ui_mesh_actions.cpp),
[eink_nearby.c](zephcore/helpers/ui-button/eink_nearby.c),
[display.c](zephcore/helpers/ui/display.c) und
[eink_status_tests.cpp](tests/unit/eink_status_tests.cpp).

### Direktnachrichten und Benachrichtigungen

Auf dem M1 Companion öffnet eine eingehende Direktnachricht automatisch ihre
erste Textseite. `Messages` hält die letzten acht empfangenen DMs mit Absender,
Text und UTC-Empfangszeit bis zum Neustart im RAM. Die Anzeige verwendet
den mit `tz.offset` eingestellten Offset und stellt unterstützte Emojis
monochrom dar. Bei dunklem Frontlicht schaltet die Aktionstaste
zuerst das Licht ein. Bei eingeschaltetem Licht öffnet sie die neueste DM aus
der Übersicht, blättert durch den Text oder wechselt zur nächstälteren DM.
Lokal gelesene DMs bleiben in der App-Warteschlange zum Abruf verfügbar.

`Msg alerts` speichert einen gemeinsamen Filter für Buzzer und LED bei
Nachrichteneingang ohne verbundenen Companion-Client. Zur Wahl stehen
`DM only` und `DM + groups` (Standard). Die LED erinnert alle vier Sekunden.
Ein Aktionsdruck auf der letzten Textseite quittiert die Erinnerung an diese DM.
Die vollständige App-Synchronisierung der Warteschlange quittiert auch
Gruppenmeldungen. Die Buzzer- und LED-Haupteinstellungen bestimmen weiterhin,
welche Ausgänge aktiv sind.

## Validierung und Artefakte

| Stand | Historische Nachweise |
| --- | --- |
| Status-Meilenstein | 133 Hosttests und Builds für M1 Companion, M1 Repeater und T-Echo Companion. Status und Seitentasten wurden laut Nutzer und M1-Guide auf einem M1 erprobt. Der M1 Companion belegte 419.080 B Flash und 221.728 B statischen RAM, gegenüber 419.160 B und 221.728 B auf dem gleichen Basisstand mit Splash. |
| Nearby und Branding auf `zinkcore/dev` | Je 138 Hosttests regulär und mit ASan/UBSan. Builds für M1 Companion, M1 Repeater, T-Echo Companion, Wio Tracker L1 Companion und RAK4631 Room Server. Der zusätzliche ESP32-C3-Observer-Build blieb an der lokalen Anforderung `esptool >= 5.0.2` hängen. |
| Last Heard und Umlautkorrektur | Für Last Heard je 144 Hosttests regulär und mit ASan/UBSan. Last Heard belegte auf dem M1 Companion 422.092 B Flash und 223.648 B statischen RAM. Die spätere 10×16-Umlautkorrektur benötigte laut Commit weitere 2.580 B Flash bei gleichem RAM. |
| 8×16-Font | Historischer Quick-Report `20261124T170400Z-33555b20` meldet 145 PASS ohne Fehler für den Arbeitsstand vor dem Commit. Der damalige Abschlussbericht nennt sieben Firmware-Builds: M1, T-Echo und T114 jeweils als Companion und Repeater sowie RAK4631 Companion. Gegenüber dem vorherigen M1-Companion-Build +3.648 B Flash bei gleichem statischem RAM. Das UF2 wurde gegen das Build-Binary geprüft. |
| ZephCore-Integration `88a9667` | Laut Integrationsbericht je 170 von 170 Hosttests regulär und mit ASan/UBSan, 47 Manifestprüfungen und Builds für M1 Companion, M1 Repeater und T-Echo Companion. |

### GitHub-Release 0.2.6

[ZInkCore 0.2.6](https://github.com/dph245/ZInkCore/releases/tag/0.2.6-zinkcore)
wurde am 4. Dezember 2026 veröffentlicht. Der Tag zeigt auf
`5fdc3756fb155e2a896e298fc96625af2a676317`.

- 268 von 268 Hosttests bestanden regulär und mit ASan/UBSan bei deaktivierter
  Leckprüfung. Die Prüfung aller 47 Boardmanifeste meldete keine Fehler.
- Pristine Builds mit Zephyr SDK 1.0.1 und Zephyr-Pin
  `add26c03d61f469481fefca6256da82a3aff831a` bestanden für ThinkNode M1,
  SenseCAP T1000-E und Heltec WiFi LoRa 32 V3, jeweils als Companion und
  Repeater. Beide Heltec-Builds verwenden Sysbuild mit MCUboot. LilyGO T-Echo
  Companion wurde zusätzlich zur Prüfung gebaut.
- M1-Linkerwerte gegenüber 0.2.5. Companion 503.624 B Flash (+54.532 B) und
  226.272 B statischer RAM (±0 B). Repeater 301.064 B Flash (+16 B) und
  92.060 B statischer RAM (±0 B).
- Die UF2- und DFU-Dateien wurden gegen ihre Build-Binaries geprüft. Für
  Heltec wurden die Offsets im Komplettimage und der MCUboot-App-Digest
  überprüft. Dateigrößen und SHA-256-Digests aller 14 GitHub-Anhänge stimmen
  mit den lokalen Dateien überein. Das Release enthält zwölf Firmwaredateien,
  die [Lizenztexte](https://github.com/dph245/ZInkCore/releases/download/0.2.6-zinkcore/ZInkCore-0.2.6-zinkcore-5fdc375.LICENSES.txt)
  und die [Prüfsummenliste](https://github.com/dph245/ZInkCore/releases/download/0.2.6-zinkcore/SHA256SUMS-0.2.6-zinkcore-5fdc375.txt).
- Die veröffentlichten Images wurden nicht auf Geräten getestet.

### Validierung von 0.2.5

- 262 von 262 Hosttests bestanden regulär und mit ASan/UBSan bei deaktivierter
  Leckprüfung. Die Prüfung aller 47 Boardmanifeste meldete keine Fehler.
- Pristine Builds mit Zephyr SDK 1.0.1 und dem Zephyr-Pin
  `add26c03d61f469481fefca6256da82a3aff831a` für ThinkNode M1,
  SenseCAP T1000-E und Heltec WiFi LoRa 32 V3, jeweils Companion und Repeater.
  Beide Heltec-Builds verwenden Sysbuild mit MCUboot.
- Linkerwerte für den M1 mit 0.2.5. Companion 449.092 B Flash und
  226.272 B statischer RAM. Repeater 301.048 B Flash und 92.060 B statischer RAM.
- Die acht nRF-Dateien wurden gegen `zephyr.bin` geprüft. Bei den UF2-Dateien
  stimmen Blockfolge, Flashadressen und Nutzdaten, bei den DFU-ZIPs zusätzlich
  CRC und SoftDevice-Anforderung. Für Heltec wurden die MCUboot- und
  App-Positionen im Komplettimage und der MCUboot-App-Digest geprüft.
- Die zwölf Images und die M1-Fontlizenz liegen lokal in `firmware/` mit
  dem Suffix `0.2.5-zinkcore-24843fc-local` im Dateinamen.
  Alle Einträge aus `firmware/SHA256SUMS-0.2.5-zinkcore-24843fc-local.txt`
  stimmen mit den abgelegten Dateien überein.
- Der Maintainer hat Empfangszeit und Elch-Emoji auf dem M1 mit dem
  lokalen Testbuild `0.2.4-zinkcore-e467b79-dm-empfang-elch-test` bestätigt.
  Die Geräteprüfung der sechs auf 0.2.5 versionierten Images steht aus.

### GitHub-Release 0.2.5

[ZInkCore 0.2.5-zinkcore](https://github.com/dph245/ZInkCore/releases/tag/0.2.5-zinkcore)
wurde am 4. Dezember 2026 veröffentlicht. Der Tag zeigt auf Commit
`cb7bba72046691e2ae08fd0e48891aee6a442595` mit Versionsbump und
[Release Notes](releasenotes/RELEASE_NOTES_0.2.5-zinkcore.md).

Das Release enthält zwölf Firmwaredateien für ThinkNode M1, SenseCAP T1000-E
und Heltec WiFi LoRa 32 V3, jeweils als Companion und Repeater. Dazu kommen
die [SHA-256-Prüfsummenliste](https://github.com/dph245/ZInkCore/releases/download/0.2.5-zinkcore/SHA256SUMS-0.2.5-zinkcore-cb7bba7.txt)
und die [OFL-Lizenz des M1-Fonts](https://github.com/dph245/ZInkCore/releases/download/0.2.5-zinkcore/zinkcore-thinknode_m1-0.2.5-zinkcore-cb7bba7.OFL.txt).
Die Firmwaredateien entsprechen bytegenau den lokalen Builds. Ihre
Release-Dateinamen tragen das Commit-Kürzel `cb7bba7`.

Die Dateinamen, Dateigrößen und SHA-256-Werte aller 14 Anhänge wurden über
die GitHub-API mit den Upload-Dateien abgeglichen. Alle Werte stimmen überein.

### Validierung von 0.2.4

- 178 von 178 Hosttests bestanden regulär und mit ASan/UBSan. Beim
  instrumentierten Lauf war die Leckprüfung deaktiviert. Die Prüfung aller
  47 Boardmanifeste meldete keine Fehler.
- ThinkNode M1 Companion, M1 Repeater und LilyGO T-Echo Companion wurden
  mit Zephyr SDK 1.0.1 am dokumentierten Zephyr-Pin gebaut. Der M1 Companion belegt laut Linker
  442.788 B Flash und 225.952 B statischen RAM. Blockfolge, Flashadressen
  und Nutzdaten des Companion-UF2 wurden gegen das Build-Binary geprüft.
- Der Maintainer hat die Versions- und Buildanzeige auf dem ThinkNode M1 mit
  dem vorangegangenen Testbuild bestätigt. Für den Stand mit Versionsnummer
  `0.2.4-zinkcore` liegen Build- und Hosttestnachweise vor.

### GitHub-Release 0.2.4

[ZInkCore 0.2.4](https://github.com/dph245/ZInkCore/releases/tag/0.2.4-zinkcore)
wurde am 3. Dezember 2026 auf GitHub veröffentlicht. Der Tag
`0.2.4-zinkcore` zeigt auf Commit `54295b5`. Der veröffentlichte Text
entspricht den [Release Notes](releasenotes/RELEASE_NOTES_0.2.4-zinkcore.md).

Das Release enthält je vier Firmwaredateien für die drei Geräte, jeweils
als Companion und Repeater.

- ThinkNode M1 und SenseCAP T1000-E liefern je Rolle UF2 und DFU-ZIP.
- Heltec WiFi LoRa 32 V3 liefert je Rolle ein vollständiges MCUboot-Image
  (`-merged.bin`) und ein App-Update (`-update.bin`).
- Dazu kommen die [SHA-256-Prüfsummenliste](https://github.com/dph245/ZInkCore/releases/download/0.2.4-zinkcore/SHA256SUMS-0.2.4-zinkcore-54295b5.txt)
  und die [OFL-Lizenz des M1-Fonts](https://github.com/dph245/ZInkCore/releases/download/0.2.4-zinkcore/zinkcore-thinknode_m1-0.2.4-zinkcore-54295b5.OFL.txt).

Die Dateinamen, Dateigrößen und SHA-256-Werte aller 14 Anhänge wurden über
die GitHub-API mit den lokalen Dateien in `firmware/` abgeglichen. Alle
Werte stimmen überein.

### Validierung von 0.2.3

- `python3 tests/run.py run` und `python3 tests/run.py run --sanitize`
  bestanden je 176 von 176 Fällen. Beim instrumentierten Lauf war die
  Leckprüfung per `ASAN_OPTIONS=detect_leaks=0:halt_on_error=1` deaktiviert.
- Vorhandene Build-Protokolle und ELF-Dateien belegen sechs Builds mit
  `0.2.3-zinkcore` am dokumentierten Zephyr-Pin. ThinkNode M1, SenseCAP T1000-E
  und Heltec WiFi LoRa 32 V3 wurden jeweils als Companion und Repeater gebaut.
  Der Heltec-Build verwendet Sysbuild mit MCUboot.
- Der M1 Companion belegt laut Linker 441.652 B Flash und 225.888 B statischen
  RAM einschließlich statischer Reservierungen. Spitzenstack, Strom und
  Laufzeit bleiben Hardware-Messgrößen.

Die zwölf lokalen Firmwaredateien für `23827db` liegen in `firmware/`. Für
M1 und T1000-E gibt es je Rolle ein UF2 und ein DFU-ZIP, für Heltec V3 je
Rolle ein zusammengeführtes Flash-Image und ein MCUboot-App-Update. Alle
zwölf SHA-256-Prüfsummen aus `SHA256SUMS-0.2.3-zinkcore-23827db.txt`
stimmen. Geprüft wurden auch die UF2-Blockfolge, Adressen und die Nutzdaten
von UF2 und DFU gegen `zephyr.bin`. Beim Heltec wurden MCUboot am Image-Anfang
und das MCUboot-App-Binary ab `0x10000` mit den Build-Ausgaben abgeglichen.
`firmware/` und `test-results/` sind Git-ignoriert.

### GitHub-Release 0.2.3

[ZInkCore 0.2.3](https://github.com/dph245/ZInkCore/releases/tag/0.2.3-zinkcore)
wurde am 1. Dezember 2026 auf GitHub veröffentlicht. Der Tag
`0.2.3-zinkcore` zeigt auf Commit `23827db`. Das Release enthält zwölf
Firmwaredateien, die SHA-256-Prüfsummenliste und die OFL-Lizenz für den
M1-Font. Dateinamen, Dateigrößen und die von GitHub gemeldeten SHA-256-Werte
aller 14 Anhänge stimmen mit den lokalen Dateien überein. Ein aktiver
Eintrag beim Browser-Flasher ist weiterhin unbelegt.

### Hardwaretest mit ZInkCore 0.2.2

Laut Rückmeldung des Maintainers ließ sich der BLE-Kurzname mit der
Companion-Firmware `0.2.2-zinkcore` (Commit `68da3c7`) auf dem ThinkNode M1,
dem Heltec V3 und dem SenseCAP T1000-E erfolgreich umstellen.

## Offene Punkte und nächste Schritte

1. **Nearby und 8×16 am ThinkNode M1 abnehmen.** Lesbarkeit von Umlauten und
   langen Namen, Kürzung an der Wertespalte, Gesten bei dunklem Frontlight,
   Seitenumlauf, Ein-Byte-/mehrdeutige Präfixe und Ablauf bei Funkstille
   prüfen. Für `KM` die Sortierung mit bekannten und fehlenden Positionen prüfen.
2. **Messages und Msg alerts am M1 prüfen.** Textseiten und Reihenfolge,
   beide Filter, Ton und LED ohne verbundenen Client sowie die lokale
   Quittierung und den anschließenden App-Abruf prüfen.
3. **Funk, Display und Energie am M1 prüfen.** RF-Empfang mit SX126x-CAD,
   Display-Schlaf und Aufwachen, Refreshzahl, Ghosting, Frontlight,
   BLE-/USB-Reaktion, Stackreserve sowie Strom und Laufzeit mit demselben
   Gerätesetup erfassen. Rund fünf Tage waren das ursprüngliche Laufzeitziel
   bei weitgehend autarkem Betrieb.
4. **Den ESP32-C3-Observer nur bei Bedarf nachprüfen.** Zuerst die Toolchain
   einschließlich passendem `esptool` vervollständigen und den Build wiederholen.
   Aus dem historischen Abbruch ergibt sich kein nachgewiesener Firmwarefehler.

Die Umlautmeldung hat Quellcode- und Buildnachweise für die Korrektur. Weitere
reproduzierte ZInkCore-Fehler sind in den geprüften Unterlagen nicht belegt.
Der Formatter war Gegenstand einer separaten, rein lesenden Analyse. Auf M1
löscht er die NVS- und LittleFS-Partitionen sowie erkannte externe QSPI
einschließlich gegebenenfalls dort liegender Identitäten. SoftDevice und
UF2-Bootloader liegen außerhalb der internen Löschpartitionen. Die
NFC-Pin-Konfiguration kann UICR bereits beim Startup ändern. Die Analyse
umfasste keinen Löschversuch. Details zur Bedienung stehen in
[formatter/README.md](formatter/README.md) und der Quellcode unter
[zephcore/tools/formatter](zephcore/tools/formatter).

Eine frühere Binäranalyse des offiziellen ZephCore 1.18.2 M1-Companion-UF2
(`da3513a`) fand keine Doom-Spielsignaturen. Das Wio-Tracker-L1-Artefakt
desselben Releases diente als positiver Vergleich. Im ZInkCore-Checkout
steuert `CONFIG_ZEPHCORE_EASTER_EGG_DOOM` die Einbindung, der M1 aktiviert
die Option standardmäßig nicht. Ein M1-Doom-Build und dessen Bedienbarkeit
auf E-Paper wurden nicht bestätigt. Dies ist kein geplanter ZInkCore-Meilenstein.
