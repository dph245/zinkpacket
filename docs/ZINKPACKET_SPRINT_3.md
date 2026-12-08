# ZInkPacket Sprint 3 – MeshCore- und AX.25-TX

> Historischer Sprint-3-Stand. Seit Sprint 11 gilt die optionale gemeinsame
> TX-Bandkonfiguration aus [ADR 0019](adr/0019-shared-regional-tx-band.md).

Der bestehende `Dispatcher` ist der gemeinsame Radio Manager. Kodierte
AX.25-UI-Frames gehen in denselben statischen Paketpool und dieselbe
Sendewarteschlange wie MeshCore. Ein AX.25-Frame liegt dort mit seiner
FCS und wird ohne MeshCore-Header an LoRa übergeben. Er hat dieselbe
Priorität wie ein gewöhnliches direktes MeshCore-Paket. Beide Protokolle
verwenden den bestehenden RX-Busy-Check, CAD, die Wiedereinreihung bei
belegtem Kanal und die Verarbeitung von TX_DONE. Die bestehende
`cad.ceiling`-Ausnahme von MeshCore gilt für AX.25 nicht.

Der Dispatcher übernimmt die Modem-Airtime beim angenommenen
Sendestart. Nach Abschluss bucht er sie einmal auf die gemeinsame
Airtime und das bestehende TX-Budget. Fehlt bei einer angenommenen
SRD-Sendung die Abschlussbestätigung, wird die geschätzte Sendezeit
weiterhin berechnet. Die AX.25-TX-Zählung erfasst bestätigte Abschlüsse
getrennt von den MeshCore-Paketzählern.

## Betrieb im SRD-Band

AX.25-TX ist auf Kanäle beschränkt, deren nominale Bandbreite vollständig
in 869,4–869,65 MHz liegt. In diesem Bereich hält der Companion nach
jeder Sendung eine aus deren Airtime berechnete gemeinsame Funkpause
für beide Protokolle ein. Die Dauer entspricht 9 % im laufenden
Betrieb. Der verbleibende Abstand zur 10-%-Grenze deckt im
Stundenfenster einen angeschnittenen letzten Frame ab. Deshalb beträgt
die größte zugelassene geschätzte Airtime dort weniger als 36 Sekunden.
Die Funkpause gilt auch für MeshCore-Administration und wird aus der
laufenden Gerätezeit geführt. Bei einem Neustart muss bereits zuvor
belegte Airtime im Betrieb berücksichtigt werden. Die zulässige ERP
hängt von eingestellter Leistung, Verlusten und Antenne ab. [Bundesnetzagentur Vfg. 91/2025, Tabelle 3](https://www.bundesnetzagentur.de/DE/Fachthemen/Telekommunikation/Frequenzen/Allgemeinzuteilungen/_DL/vfg91_2025.pdf?__blob=publicationFile&v=3#page=17)

## Heltec V3 mit UART und BLE

```bash
west build --pristine --sysbuild -b heltec_wifi_lora32_v3/esp32s3/procpu zephcore -- \
  '-DEXTRA_CONF_FILE=boards/common/serial_companion.conf;boards/common/no_wifi_companion.conf' \
  -Dzephcore_CONFIG_BT=y
```

Dieses Profil nutzt BLE und den vorhandenen binärfähigen UART-Companion
mit Text-CLI. WLAN wird im UART/BLE-Profil wegen des DRAM-Budgets
ausgelassen. Der reguläre Heltec-Build mit WLAN und BLE steht weiterhin
zur Verfügung. Beide Builds behalten 120 Kontakte. Die verbauten
UART-Treiber und der LoRa-Treiber bleiben wie in ZInkCore.

USB-UART öffnen bei 115200 Baud, 8N1, und in der Text-CLI eingeben.

```text
ax25 send ZPSRC-3 ZPDST-1 Hallo AX.25
ax25 stats
```

`OK - AX25 UI queued` bestätigt die Annahme. Der TX-Zähler in
`ax25 stats` steigt erst nach TX_DONE. Der Befehl erzeugt UI mit
PID `F0` und verwendet die eingegebenen Rufzeichen und SSIDs.
Auf dem regulären Empfangs-Build stehen die AX.25-Empfangszeilen auf
der UART-Gerätekonsole. Beim UART/BLE-Sendeprofil ist derselbe Anschluss
für das serielle Companion-Protokoll reserviert.

## Abnahme auf zwei Heltec V3 am 8. Dezember 2026

Der Sender an USB-Port 8 lief mit diesem Sprint im UART/BLE-Profil.
Der Empfänger an USB-Port 4 lief mit Sprint 2. Beide waren auf
869,525 MHz bei 62,5 kHz, SF8 und CR 4/8 eingestellt. Im bestätigten
Antennenaufbau in Deutschland war der Sender für den Versuch auf
−9 dBm eingestellt. Der Host reichte alle sechs Aufträge in 0,26 s
abwechselnd über den MeshCore-BLE-Companion und die AX.25-UART-CLI ein.

| Prüfung | Beobachtung |
| --- | --- |
| Reihenfolge | MeshCore 1, AX.25 1, MeshCore 2, AX.25 2, MeshCore 3, AX.25 3. |
| MeshCore-Empfang | 3/3 direkte RAW_CUSTOM-Frames bytegenau über BLE. |
| AX.25-Empfang | 3/3 UART-Einträge mit gültiger FCS und erwarteten Adressen, Länge und FCS-Wert. |
| CAD | Sechs freie Prüfungen und eine Belegt-Erkennung. Null CAD-Fehler und null Sendungen über `cad.ceiling`. |
| Gemeinsame Airtime | 2.463 ms geschätzt. Drei MeshCore-Frames zu 345 ms und drei AX.25-Frames zu 476 ms. Am Empfänger lagen 3,972 bis 5,301 s zwischen den Meldungen. |
| UART-Eingabe | Fehlerhafte Adresse und überlange Zeile wurden vor dem Funkversuch abgewiesen. |

Die ursprüngliche Leistungseinstellung von 22 dBm wurde anschließend
zurückgelesen. Der Sender bleibt auf Sprint 3, der Empfänger auf Sprint 2.
Das geflashte Update-Image für UART/BLE hat den SHA-256-Wert
`b8d0dbb2226123b9772ab681d9559b97f36e75df56a55be01cdadba1ab605818`.
Die Airtime-Werte sind Modemschätzungen. Die angegebenen Abstände
stammen aus den Empfangsmeldungen am Host.

271 Host-Tests bestanden regulär und mit ASan/UBSan bei deaktiviertem
LeakSanitizer. Der reguläre Heltec Companion, der Heltec UART/BLE
Companion und der ThinkNode M1 Companion wurden gebaut. Der
UART/BLE-Heltec belegte 297.168 von 380.672 Byte statischem DRAM.
