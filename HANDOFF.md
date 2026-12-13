# Projektübergabe ZInkPacket · 13. Dezember 2026

## Stand vor dieser Übergabe

| Checkout | Branch | HEAD |
| --- | --- | --- |
| Dieses Projekt `~/src/ZInkPacket` | `codex/sprint-20-xpacket-wa8ded` mit `origin/codex/sprint-20-xpacket-wa8ded` als Tracking-Ref | `df146ccd68ef1217e88d526416120e365ae87635` |
| [Integrations-Worktree](../../.codex/worktrees/zinkcore-027-integration/ZInkPacket) | `codex/zinkcore-027-integration` | `f003fbab646f8dba181aadd779cb6c954f3b4f42` |
| [ZInkCore](../zinkcore) | `zinkcore/dev` | `9d09bce0fb1bf35f4758da055b95c6901306b126` |

Alle drei Checkouts stehen auf Branches. Im Stammcheckout sind keine Änderungen vorgemerkt.
Im Arbeitsbaum sind [.github/workflows/build.yml](.github/workflows/build.yml),
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) und die
[0.2.6-Release-Notizen](releasenotes/RELEASE_NOTES_0.2.6-zinkcore.md)
geändert. Das [T1000-E-KISS-Profil](zephcore/boards/nrf52840/t1000_e/ax25_kiss.conf)
ist unversioniert. Diese Änderungen stammen aus der Arbeit am T1000-E-Profil
und sind zu erhalten. Integrations- und ZInkCore-Checkout waren bei der
Übergabe sauber. Das ignorierte Testpaket liegt in
[firmware-integrationstest/](firmware-integrationstest/).

Eigene Änderung dieser Übergabe ist ausschließlich die neue, unversionierte
`HANDOFF.md`. Keine Tests gestartet, keine Git-Refs oder externen Dienste
verändert. Der frühere temporäre west-Arbeitsbereich ist lokal nicht mehr
vorhanden. Die abgelegten Images und die Dokumentation sind die verfügbaren
Belege für den Buildstand.

## Ziel und verifizierter Stand

Eine gemeinsame Codebasis soll ZInkCore für reine MeshCore-Profile und
ZInkPacket für die optionalen AX.25-Profile tragen. Der veröffentlichte
ZInkCore-Tag `0.2.7-zinkcore` zeigt auf
`0df1e853a7ce0b339d5231b917924fb381588233` mit ZephCore 1.19.0
(`0076c92`). Er enthält kein AX.25. Der bereits gepushte ZInkCore-Dev-Stand
`9d09bce` hat denselben Dateibaum. Die 42 ZInkPacket-Commits wurden im
separaten Worktree darauf rebasiert. Der Integrationsstand blieb lokal.
[Integrationsprotokoll](../../.codex/worktrees/zinkcore-027-integration/ZInkPacket/PROJECT_STATUS.md#gemeinsame-codebasis-für-zinkcore-und-zinkpacket)

Den Standard-Companion identifizieren `ver` und BLE Device Information
als ZInkCore. Die BLE-Erkennung behält `MeshCore-`. Kconfig schließt AX.25
für Standardimages aus und aktiviert es gezielt für KISS und den Hybrid.
MeshCore und AX.25 teilen sich im Hybrid Dispatcher, CAD und Airtime.
Fällige Flood-ACKs und Pfadantworten haben Priorität 0. Bei gleicher
Priorität zählt die Reihenfolge der bereits fälligen Frames. Das
optionale `radio.txband` gilt für beide Protokolle und ist standardmäßig
aus. Landes- oder Testgrenzen gehören in die Gerätekonfiguration.
[Architektur im Integrationsbranch](../../.codex/worktrees/zinkcore-027-integration/ZInkPacket/docs/ARCHITECTURE.md#45-dispatcher-scheduling) ·
[ADR 0019](docs/adr/0019-shared-regional-tx-band.md)

Der reine 0.2.7-Stand wurde bewusst vor der AX.25-Integration erprobt und
veröffentlicht. Der mit dem Chat verknüpfte Worktree bleibt für die
Testphase am bisherigen Ort, damit die Änderungen im Stammcheckout
getrennt bleiben. Eine spätere Übernahme in `~/src/ZInkPacket` wurde
besprochen. Vorher ist der vorhandene T1000-E-Diff zu sichern und gegen
die bereits im Integrationsstand enthaltene Fassung abzugleichen.

## Abnahme und offene Befunde

| Ebene | Stand und Ergebnis |
| --- | --- |
| Host | `f003fba`, 377/377 regulär und mit ASan, UBSan und LeakSanitizer bestanden. `UNIT-CHAT-012` prüft die Sendereihenfolge bei wartendem AX.25-Verkehr und die gemeinsame Airtime-Pause. |
| Simulation und Emulator | Für diesen Integrationsstand liegt kein separater Ergebnisbeleg vor. Ob entsprechende Prüfungen ausgeführt wurden, ist unbekannt. |
| Builds und Artefakte | 47 Board-Manifeste und acht Integrationsbuilds bestanden. Der zusätzliche M1-Mischbuild wurde für die Übergabe aus dem T1000-E-Profil abgeleitet und erfolgreich gelinkt. Sechs Testprofile mit je zwei Flashformaten wurden gegen die Build-Ausgaben geprüft. [Profile und Flashformate](firmware-integrationstest/README.md) · [SHA-256](firmware-integrationstest/SHA256SUMS) |
| Gerätebetrieb laut Nutzer | Das veröffentlichte ZInkCore 0.2.7 lief mit fremden Companions auch über ein bis zwei Hops unauffällig. Der parallele AX.25-/MeshCore-Betrieb auf den Integrations-Companions funktioniert laut Nutzer generell gut. Einzelne geprüfte Profile, Dauer und Paketmitschnitte sind offen. |
| Reale HF-Messung | Der gezielte Ausfall eines direkten ACKs und der Hybrid-Mischbetrieb auf `f003fba` sind noch ohne Abnahmebeleg. Ältere Hybrid-Funkmessungen beziehen sich auf frühere Stände. [Hybrid-Leitfaden und frühere Messungen](docs/HELTEC_V3_HYBRID.md#build-und-frühere-funkabnahme-vom-9-dezember-2026) |

- **Heltec V3 Hybrid:** 2.744 B Reserve im internen Linker-DRAM. Der M1-Mischbuild lässt 13.736 B RAM laut Linker. Die Laufzeitreserve bleibt offen. Bei einer früheren Erstkonfiguration waren in einem separaten Lauf mit zwei TLS-Brokern nur Verbindungen zu Slot 1 nachweisbar. Die Ursache blieb offen, ein früherer Funklauf mit zwei TLS-Sitzungen war erfolgreich. [Historische Nachweise](docs/HELTEC_V3_HYBRID.md#paket-zur-erstkonfiguration-vom-9-dezember-2026)
- **T1000-E-Taste:** Der Nutzer bemerkte anfangs scheinbar verschluckte Doppel- und Dreifachklicks und konnte beide Gesten anschließend wiederholt auslösen. In ZephCore werden Klicks beim Loslassen gezählt. Sehr kurze Flanken oder mehr als 400 ms zwischen Loslassereignissen können die Auswertung beeinflussen. Welche Ursache am Gerät vorlag, ist offen. Die Tastenlogik stammt aus ZephCore und wurde im Zuge der Integration unverändert übernommen. [Tastenbelegung](zephcore/boards/nrf52840/t1000_e/t1000_e_nrf52840.dts) · [Klickfilter](zephcore/helpers/ui/input_multi_tap.c)
- **ACK im Feld:** Eine bestätigte DM allein belegt den neuen Fallback nicht. Setzt die App den Pfad früh zurück und wiederholt als Flood, enthält die Pfadantwort das ACK auf dem regulären Weg. Für den neuen Fallback im Mitschnitt einen weiterhin direkten Retry und ein eigenständiges geflutetes ACK korrelieren. [Empfangs- und ACK-Pfad](../../.codex/worktrees/zinkcore-027-integration/ZInkPacket/zephcore/helpers/BaseChatMesh.cpp)

## Nächste Schritte

1. **Heimtest des Heltec-V3-Hybrids auswerten.** Der Nutzer hat den Test zu Hause geplant und will erst bei gutem Ergebnis einen Repeater extern aufstellen. Empfohlenes Prüfkriterium ist mindestens ein beobachteter MeshCore-Weiterleitungsfall und ein AX.25-Fall bei laufendem MQTT. Build, tatsächlich genutzten Hostmodus und Brokerzustand festhalten. Bei Auffälligkeiten zwischen Weiterleitung, MQTT-Verbindung und lokaler Queue unterscheiden.
2. **ACK-Beobachtung fortsetzen.** Wenn sich ein Retry ergibt, Richtung, Uhrzeit und DIRECT-/FLOOD-Einstellung der App neben die Paketfolge legen. Gezielte Funk- und Flashversuche richten sich nach dem jeweils erteilten Auftrag.
3. **Branch-Promotion nach der Geräteabnahme abstimmen.** Erst den lokalen T1000-E-Diff abgleichen und sichern, dann den geprüften Integrationsstand übernehmen. Ein Push, eine Veröffentlichung oder ein externer Rollout des Integrationsstands wurde in dieser Übergabe nicht beauftragt. Bei Rollenwechseln vor autorisiertem Flashen die Identität exportieren. [Projektregeln](AGENTS.md)
