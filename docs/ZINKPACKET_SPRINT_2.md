# ZInkPacket Sprint 2 – AX.25-Empfang

ZInkPacket prüft auf demselben LoRa-Kanal empfangene AX.25-Frames getrennt
von MeshCore. Der Dispatcher prüft dazu Pakete mit einem für MeshCore
ungültigen Versionsfeld vor der Belegung eines MeshCore-Paketpuffers.
Die bestehende LoRa-CRC-Prüfung im Treiber liegt davor. Der erste
Adressbuchstabe oder die erste Ziffer von AX.25 liegt durch die
Bitverschiebung außerhalb des Wertebereichs gültiger MeshCore-Header.
MeshCore behält seine bestehenden Empfangs-, Companion- und Sendepfade.

Der ZephPacket-Codec aus `b255d03351a3c6205d17a5bac27163c58c5e04fa` liegt
unter [lib/ax25](../zephcore/lib/ax25/) mit seiner MIT-Lizenz. Er prüft die
komplette Adresskette und den CRC-16/IBM-SDLC des LoRa-Payloads. Auf dem
Kanal liegt genau ein AX.25-Frame mit niederwertigem FCS-Byte zuerst. Der
Codec verarbeitet modulo-8-I-Frames, RR, RNR, REJ, UI, SABM, DISC, DM, UA
und TEST mit bis zu sechs Via-Adressen.

Beim Standard-Companion des Heltec V3 laufen die AX.25-Diagnosen über
UART0 mit 115200 Baud und 8N1. `AX25 RX` enthält Quelle, Ziel, Anzahl der
Via-Adressen, Paket- und Informationslänge, RSSI in dBm, SNR in
Viertel-dB und den FCS-Wert. `AX25 DROP fcs=bad` meldet die FCS-Ablehnung
bei formal gültiger Adresskette. Die Ausgabe verwendet die vorhandene
Gerätekonsole. Bei Builds mit binärem UART-Companion bleibt dessen Port
der Companion-Schnittstelle vorbehalten.

## Builds und Host-Tests

- Heltec WiFi LoRa 32 V3 Companion mit `--sysbuild` und regulärer
  Boardkonfiguration. Gepinnter Zephyr-Stand `add26c03d61f`, SDK 1.0.1.
  Statische DRAM-Belegung unverändert bei 379.808 Byte.
- ThinkNode M1 Companion gebaut. Der Gerätetest umfasst die Heltec V3.
- 269 Host-Tests bestanden, sowohl regulär als auch unter ASan und UBSan
  mit deaktiviertem LeakSanitizer. Der zusätzliche Dispatcher-Test prüft MeshCore vor und
  nach AX.25, eine fehlerhafte FCS und einen Frame mit gültiger FCS und
  ungültiger Adresse. Die unabhängigen Codec-Vektoren aus ZephPacket
  bestanden ebenfalls unter ASan und UBSan.

## Heltec-Funkversuch

Der Empfänger ist der Sprint-1-Heltec am physischen USB-Port 4. Sein
App-Image für Sprint 2 hat den SHA-256-Wert
`34716f79ac13faa762d057f2424b6db005c1e90148d3966f59d0f6b5e3ccd974`.
Der zweite Heltec am USB-Port 8 verwendet für den Versuch die
bereitstehende Referenz-App mit SHA-256
`a2a2aeb7c67c5d041617e8ce7ac795aac781731abb38512157661c5cc1bfa963`.
Sie bestätigt jeden Abschluss über UART. Die Testvektoren werden
einzeln ausgelöst, mit mindestens vier Sekunden Pause je Abschluss.
Der Aufbau verwendet angeschlossene 868-MHz-Antennen in Deutschland
und 869,525 MHz bei 62,5 kHz Bandbreite, SF8, CR 4/8, 32 Präambelsymbolen,
privatem Syncword und LoRa-Payload-CRC. Der Referenzsender ist auf
−9 dBm eingestellt. [Bundesnetzagentur Vfg. 91/2025, Tabelle 3](https://www.bundesnetzagentur.de/DE/Fachthemen/Telekommunikation/Frequenzen/Allgemeinzuteilungen/_DL/vfg91_2025.pdf?__blob=publicationFile&v=3#page=17)

### Ergebnis vom 8. Dezember 2026

| Prüfvektoren | Beobachtung am Sprint-2-Heltec |
| --- | --- |
| `M01` bis `M05`, MeshCore RAW_CUSTOM | 5/5 bytegenau und jeweils einmal über BLE. Der Direct-RX-Zähler stieg von 0 auf 5. |
| `A01` bis `A05`, AX.25 UI | 5/5 jeweils einmal auf UART, darunter zwei Frames mit Via. Die gemeldeten FCS-Werte waren `aeb1`, `31cb`, `8da3`, `54fd` und `e895`. |
| `B01`, AX.25 mit absichtlich falscher FCS | Der Frame erreichte den Dispatcher und wurde als `AX25 DROP fcs=bad len=29 crc=41d4` verworfen. Die korrekte FCS für den Frame wäre `41d5`. Der danach gesendete gültige AX.25-Frame `A05` wurde angenommen. |

Die AX.25-Vektoren erschienen ausschließlich in der UART-Diagnose des
Empfängers. Seine MeshCore-TX-Pakete, TX-Airtime, Radio-RX-Fehler und
Companion-Fehlerflags blieben im Prüffenster bei null. Der Prüfsender
bestätigte alle elf Sendeabschlüsse und danach die Sperre `LOCK`.
Seine ursprünglichen App-Sektoren wurden aus der vor dem Versuch
erstellten Sicherung wiederhergestellt und von esptool verifiziert.
Der zweite Heltec antwortete danach wieder über sein ursprüngliches
Companion-Protokoll mit dem vor dem Versuch gelesenen Funkprofil.
Der Empfangs-Heltec bleibt auf Sprint 2.
