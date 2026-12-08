# ZInkPacket Sprint 12 – AX.25 UI-Digipeating

Basis ist `35f8775`. Der gemeinsame Dispatcher wiederholt gültige
AX.25-UI-Frames, wenn das eigene Rufzeichen mit SSID am ersten
unbenutzten VIA-Platz steht. Er setzt in der Sendekopie genau dieses
H-Bit und berechnet die FCS neu. Der lokale AX.25-Empfänger bekommt den
unveränderten Frame. Weiterleitungen verwenden den gemeinsamen
Paketpool, CAD und das bestehende Airtime-Budget. Die AX.25-Sendegrenze
von 184 Byte einschließlich FCS gilt auch hier.
[AX.25 2.2, §§ 3.12.4–3.12.5](https://files.tapr.org/tech_docs/AX25/AX25.2.2.pdf)

Die lokale CLI aktiviert diese Funktion mit `set ax25.digi CALL[-SSID]`.
`get ax25.digi` zeigt den gespeicherten Wert. `set ax25.digi off`
deaktiviert Digipeating. Die Grundeinstellung ist `off`. Forwarder
konfigurieren die Funkmodule einzeln mit `ax25.digi.a` und `ax25.digi.b`.
KISS-Hosts können UI-Frames mit explizitem VIA-Pfad senden.

## Drei Heltec V3

USB 4 war der Sender, USB 5 der Digipeater und USB 8 der Empfänger.
Sie verwendeten das BLE-Companion-Image mit SHA-256
`2073e80fcf3611a6331b0d3ff21a367c9370a6cadb682c4cf9dd82f804958906`.
Alle nutzten 869,525 MHz bei 62,5 kHz, SF8, CR 4/8 und −9 dBm eingestellter
Leistung. Das lokale Sendeband wurde für den Test auf 869,4 bis 869,65 MHz
mit 90 Promille Airtime begrenzt.
[Bundesnetzagentur Vfg. 91/2025, Tabelle 3](https://www.bundesnetzagentur.de/DE/Fachthemen/Telekommunikation/Frequenzen/Allgemeinzuteilungen/_DL/vfg91_2025.pdf?__blob=publicationFile&v=3#page=17)

| Test | Beobachtung |
| --- | --- |
| Grundeinstellung und falscher nächster Hop | Die beiden empfangenden Heltecs sahen die Originale. Bei `off`, vorgeschaltetem unbenutztem Fremdrufzeichen und bereits gesetztem eigenem H-Bit gab es keine Wiederholung. Eine kleingeschriebene Eingabe wurde abgelehnt. |
| Expliziter Pfad `ZP12B-7` | USB 5 wiederholte den Frame einmal. USB 8 empfing Original und Wiederholung bytegenau über KISS. Der Sender empfing die Wiederholung ebenfalls. |
| Pfad mit bereits markiertem Vorgänger | USB 5 setzte sein H-Bit an der zweiten Position. Das H-Bit des Vorgängers, die übrigen Adressbytes, P/F, PID und binäre Nutzdaten blieben in der bestätigten Sendekopie erhalten. |
| MeshCore parallel | USB 5 und USB 8 empfingen einen MeshCore-RAW-Frame bytegenau über BLE, während der AX.25-Test lief. |

Die Geräte standen in direkter Reichweite. Der Nachweis beruht auf der
zusätzlichen gültigen Funkkopie mit eindeutig geändertem H-Bit und auf
den Sendezählern des Digipeaters.

## Hosttests und Builds

303 von 303 Hosttests bestanden regulär und unter ASan/UBSan bei
deaktivierter Lecksuche. Die neuen Fälle prüfen unter anderem ungültige
FCS, UI gegenüber Connected Mode, SSID-Match, den ersten unbenutzten
VIA-Platz, die regionale Sendefreigabe, KISS-RX und die Speicherung.
Die Firmware wurde für Heltec V3 Companion BLE und WLAN, ThinkNode M1
Companion, Repeater und Room Server sowie RAK4631 Forwarder gebaut.

| Firmware-Build | Linker-Flash | Delta | Statischer DRAM bzw. RAM | Delta |
| --- | ---: | ---: | ---: | ---: |
| Heltec V3 BLE | 654.116 B | +80 B | 291.304 B | +32 B |
| Heltec V3 WLAN | 880.948 B | +80 B | 341.312 B | +32 B |
| ThinkNode M1 Companion | 508.512 B | +708 B | 226.336 B | 0 B |
| ThinkNode M1 Repeater | 304.560 B | +788 B | 92.124 B | +64 B |
| ThinkNode M1 Room Server | 298.508 B | +752 B | 91.676 B | 0 B |
| RAK4631 Forwarder | 297.844 B | +812 B | 105.884 B | 0 B |

Die Deltas beziehen sich auf `35f8775`. Zusätzlich wuchs auf Heltec der
separat ausgewiesene IROM um 704 B (BLE) bzw. 720 B (WLAN).

## Praktische Nachprüfung der Sprint-11-Korrekturen

Der WA8DED-Test lief mit dem regulären Sprint-12-Image. Für die beiden
UA-Grenzfälle lief auf USB 4 und USB 8 ein separates Diagnoseimage
mit SHA-256 `a47075d4db3fd1af2befb61d9fc146d85e7b7140a991b1f0930c2588e2a75302`.
Es erzwingt die jeweilige Zeitreihenfolge im Link-Layer. Die Frames
wurden über Funk ausgetauscht und von USB 5 mit dem regulären Image
über UART-KISS aufgezeichnet.

| Nachprüfung | Beobachtung |
| --- | --- |
| WA8DED mit offenem REJ und lokalem Busy | Die I-Frames N(S)=0, 2 und 1 erzeugten RR, REJ und RNR über Funk. `L` lieferte 13. Der Host las die unveränderten Nutzdaten des ersten Frames. Danach folgten RR und ein bestätigter DISC. |
| UA nach Setup-Timeout | Das Diagnoseimage ignorierte die ersten beiden UA und verarbeitete beim dritten UA zuerst den T1-Ablauf. Der Monitor empfing drei SABM/UA-Paare und anschließend DM mit F=0. Beide Stationen meldeten den getrennten Zustand. |
| Ablauf vor Verarbeitung von TX_DONE | Die Diagnose löste das Fristende vor der Verarbeitung von TX_DONE einmal aus. Das UA kam über Funk an und beide Stationen meldeten einen verbundenen Link. Binäre Nutzdaten kamen in beide Richtungen unverändert an, der anschließende DISC gab beide Kanäle frei. |

Die drei Prüfprotokolle liegen lokal unter
`build-tests/sprint-12/hardware-digipeat.log`,
`hardware-wa8ded.log` und `hardware-ua.log`.

Die vor dem Test gesicherten App-Bereiche wurden auf allen drei Heltecs
wiederhergestellt. Das Flashwerkzeug bestätigte alle Schreibprüfsummen.
