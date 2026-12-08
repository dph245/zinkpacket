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
- Kein Flashen und kein HF-Hardwaretest in diesem Sprint.

| Companion-Build | Linker-Flash | Delta | Statischer DRAM bzw. RAM | Delta |
| --- | ---: | ---: | ---: | ---: |
| Heltec V3 BLE | 653.972 B | +160 B | 291.256 B | +16 B |
| Heltec V3 WLAN | 880.836 B | +96 B | 341.264 B | +16 B |
| ThinkNode M1 | 507.656 B | +864 B | 226.272 B | 0 B |

Bei den Heltec-Builds wächst zusätzlich das separat ausgewiesene
`irom0_0_seg` um 832 B (BLE) bzw. 800 B (WLAN). Die Deltas beziehen
sich auf die gleich konfigurierten Sprint-10-Builds.
