#!/usr/bin/env python3
"""Render Sprint 18 raw AirTime results as Markdown tables or per-phase CSV."""
import argparse
import csv
import json
import statistics
import sys
from pathlib import Path

SCENARIOS = {
    "clean": "Ohne Verlustinjektion",
    "i-first-hop": "I-Frame auf Segment 1",
    "i-second-hop": "I-Frame auf Segment 2",
    "rr": "RR auf Segment 1",
    "consecutive": "Zwei I-Frames auf Segment 2",
}
MODES = {"transparent": "Transparent", "intelligent": "Intelligent"}
PHASES = {"setup": "Verbindungsaufbau", "data": "Datenübertragung", "disconnect": "Disconnect"}
COUNTERS = ("i", "rep", "c", "poll", "sabm", "ua", "disc", "air", "total", "drop")
DEVICES = ("USB 4", "USB 5", "USB 8")


def number(value, digits=1):
    return "—" if value is None else f"{value:.{digits}f}".replace(".", ",")


def mean(values):
    return statistics.mean(values) if values else None


def average(values, digits=1):
    return number(mean(list(values)), digits)


def trial_air(row):
    return (sum(device["air"] for phase in row["phases"].values() for device in phase["devices"])
            + sum(row["off_window_air_ms"]))


def group_rows(rows):
    for scenario, label in SCENARIOS.items():
        for mode, name in MODES.items():
            group = [row for row in rows if row["scenario"] == scenario and row["mode"] == mode]
            if group:
                yield label, name, group


def table(head, rows):
    print("| " + " | ".join(head) + " |")
    print("| " + " | ".join("---:" if i > 1 else "---" for i in range(len(head))) + " |")
    for row in rows:
        print("| " + " | ".join(row) + " |")


def markdown(rows):
    print("## Gesamtvergleich\n")
    overall = []
    for scenario, mode, group in group_rows(rows):
        delivered = sum(row["delivered"] for row in group)
        aggregate_air = sum(trial_air(row) for row in group)
        confirmed = sum(row["status"] == "ok" for row in group)
        goodput = [row["delivered"] / row["delivery_s"] for row in group if row["delivery_s"]]
        cycle = [
            row["delivered"] / row["phases"]["data"]["duration_s"]
            for row in group if "data" in row["phases"] and row["phases"]["data"]["duration_s"] > 0
        ]
        overall.append((
            scenario, mode, f"{confirmed}/{len(group)}", str(delivered),
            average(row["phases"]["setup"]["duration_s"] for row in group),
            average(goodput), average(cycle), average(trial_air(row) for row in group),
            average(sum(row["off_window_air_ms"]) for row in group),
            number(aggregate_air / delivered if delivered else None, 2),
        ))
    table(("Verlust", "Modus", "Bestanden", "Bytes", "Aufbau s", "Nutzdurchsatz B/s",
           "Zyklus B/s", "TX-Airtime ms", "Davon Nachlauf ms", "ms/Byte"), overall)

    print("\n## TX-Airtime je Gerät über alle Phasen\n")
    device_rows = []
    for scenario, mode, group in group_rows(rows):
        totals = [
            average(sum(p["devices"][index]["air"] for p in row["phases"].values())
                    + row["off_window_air_ms"][index] for row in group)
            for index in range(len(DEVICES))
        ]
        device_rows.append((scenario, mode, *totals, average(trial_air(row) for row in group)))
    table(("Verlust", "Modus", *(f"{name} ms" for name in DEVICES), "Summe ms"), device_rows)

    for phase, label in PHASES.items():
        print(f"\n## {label}\n")
        phase_rows = []
        for scenario, mode, group in group_rows(rows):
            present = [row for row in group if phase in row["phases"]]
            samples = [row["phases"][phase] for row in present]
            if not samples:
                continue
            def total(sample, key):
                return sum(device[key] for device in sample["devices"])
            delivered = sum(row["delivered"] for row in present)
            aggregate_air = sum(total(sample, "air") for sample in samples)
            phase_rows.append((
                scenario, mode, average(sample["duration_s"] for sample in samples),
                *(average(sample["devices"][index]["air"] for sample in samples) for index in range(3)),
                average(total(sample, "air") for sample in samples),
                number(aggregate_air / delivered if delivered else None, 2),
                *(average(total(sample, key) for sample in samples) for key in ("i", "c", "rep", "poll")),
            ))
        table(("Verlust", "Modus", "Dauer s", *(f"{name} ms" for name in DEVICES),
               "Summe ms", "ms/Byte", "I-Frames", "Steuerframes", "I-Wdh.", "Polls"), phase_rows)


def csv_report(rows):
    metrics = ["round", "scenario", "mode", "status", "delivered_bytes", "delivery_s", "phase", "phase_s",
               "air_ms", "air_ms_per_byte"]
    writer = csv.writer(sys.stdout)
    writer.writerow(metrics + [f"usb{device.split()[1]}_{key}" for device in DEVICES for key in COUNTERS])
    for row in rows:
        for phase in PHASES:
            if phase not in row["phases"]:
                continue
            data = row["phases"][phase]
            air = sum(device["air"] for device in data["devices"])
            writer.writerow(
                [row["round"], row["scenario"], row["mode"], row["status"], row["delivered"],
                 row["delivery_s"], phase, data["duration_s"], air,
                 round(air / row["delivered"], 4) if row["delivered"] else ""]
                + [device[key] for device in data["devices"] for key in COUNTERS]
            )
        gaps = row["off_window_air_ms"]
        if any(gaps):
            air = sum(gaps)
            writer.writerow(
                [row["round"], row["scenario"], row["mode"], row["status"], row["delivered"],
                 row["delivery_s"], "off_window", "", air,
                 round(air / row["delivered"], 4) if row["delivered"] else ""]
                + [value if key == "air" else "" for value in gaps for key in COUNTERS]
            )


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("input", type=Path, nargs="+")
    parser.add_argument("--format", choices=("markdown", "csv"), default="markdown")
    args = parser.parse_args()
    rows = [json.loads(line) for path in args.input for line in path.read_text().splitlines() if line.strip()]
    if not rows:
        raise SystemExit("No measurement rows")
    (markdown if args.format == "markdown" else csv_report)(rows)
