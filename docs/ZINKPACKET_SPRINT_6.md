# ZInkPacket Sprint 6 – WLAN über UART einrichten

Das WLAN-Profil des Heltec V3 bindet die vorhandene ZInkCore-Companion-CLI
automatisch über `serial_companion.conf` ein. Die WLAN-Befehle verwenden
die vorhandenen Einstellungen in `prefs.json`. Beim Start verbindet sich
der Heltec mit dem gespeicherten WLAN, sofern es aktiviert ist.

## Bauen und einrichten

```bash
west build --pristine --sysbuild -b heltec_wifi_lora32_v3/esp32s3/procpu -d build-wlan zephcore -- \
  -DEXTRA_CONF_FILE=boards/esp32/heltec_wifi_lora32_v3/ax25_kiss_tcp.conf
```

Den USB-UART-Anschluss im seriellen Terminal mit 115200 Baud, 8N1 und
ohne Flusskontrolle öffnen. Befehle mit Enter (CR oder LF) abschließen.
`<WLAN-Name>` und `<WLAN-Passwort>` durch die eigenen Werte ersetzen.
Befehle werden von der CLI zurückgespiegelt. Die Terminalaufzeichnung
während der Eingabe der Zugangsdaten ausschalten.

```text
get wifi.status
set wifi.ssid <WLAN-Name>
set wifi.pwd <WLAN-Passwort>
set wifi.enabled 1
reboot
```

Nach dem Neustart `get wifi.status` und `get wifi.ip` abfragen. Die
angezeigte Adresse gilt für MeshCore-Companion auf TCP 5000 und AX.25-KISS
auf TCP 8001.

## Abnahme auf dem Heltec V3 am 8. Dezember 2026

Der WLAN-Build mit nur einer Profildatei und der erneut gebaute BLE-Build
erzeugten jeweils dieselbe Kconfig und dasselbe signierte Applikationsimage
wie der entsprechende Sprint-5-Release. `esptool verify-flash` bestätigte
das WLAN-Applikationsimage am Gerät an USB-Port 8.

Die WLAN-CLI war bei deaktiviertem WLAN und ohne IPv4-Adresse erreichbar.
SSID, WPA2-Passwort und `wifi.enabled` wurden über UART gesetzt, bevor
der temporäre Test-Hotspot am Host eingerichtet wurde.

| Prüfung | Beobachtung |
| --- | --- |
| Speicherung und Wiederverbindung | Zwei Neustarts per UART-`reboot` mit Bootbanner bestätigt. Danach stimmten SSID, Passwort und Aktivierung jeweils mit den gesetzten Werten überein. Der Heltec verband sich jeweils selbstständig und erhielt eine IPv4-Adresse per DHCP. |
| MeshCore TCP 5000 | Bei gleichzeitig verbundenem KISS-Client beantwortete der Companion die Geräteabfrage mit Protokollversion 14 und 120 Kontakten. |
| KISS TCP 8001 | Ein KISS-Datenframe mit ungültiger AX.25-Nutzlast erhöhte den Ablehnungszähler. Der Sendezähler blieb gleich. Die UART-CLI antwortete bei beiden offenen TCP-Verbindungen. |

Der Test der beiden TCP-Dienste kam ohne LoRa-Aussendung aus. Anschließend
wurde die ursprüngliche WLAN-Konfiguration wiederhergestellt und nach
einem weiteren Neustart zurückgelesen. Der temporäre Hotspot wurde entfernt.

Der ThinkNode-M1-Companion wurde ebenfalls gebaut. Die 272 Host-Tests
bestanden unter ASan/UBSan bei deaktiviertem LeakSanitizer.
