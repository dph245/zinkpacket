#!/usr/bin/env python3
"""Measure both digipeater modes using three Heltec BLE Companion devices."""
import argparse
import asyncio
import json
import struct
import time
from pathlib import Path

from bleak import BleakClient, BleakScanner

NUS_RX = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"
NUS_TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"
PROFILE = (869525, 62500, 8, 8)
BAND = "> 869400000 869650000 90"
RELAY = "ZP18R-7"
PAYLOAD = bytes((0x43 + 29 * i) % 256 for i in range(48))
PHASE_GAP = 4.5
SCENARIOS = {
    "clean": None,
    "i-first-hop": (1, "i", 0, 1),
    "i-second-hop": (2, "i", 1, 1),
    "rr": (0, "r", 1, 1),
    "consecutive": (2, "i", 1, 2),
}
COUNTERS = ("i", "rep", "c", "poll", "sabm", "ua", "disc", "air", "total", "drop")


class Peer:
    def __init__(self, device):
        self.client = BleakClient(device, timeout=20)
        self.replies = asyncio.Queue()
        self.lock = asyncio.Lock()

    def notify(self, _, frame):
        if frame and frame[0] < 0x80:
            self.replies.put_nowait(bytes(frame))

    async def open(self):
        await self.client.connect()
        await self.client.start_notify(NUS_TX, self.notify)

    async def query(self, frame, command):
        async with self.lock:
            await self.client.write_gatt_char(NUS_RX, frame, response=True)
            async with asyncio.timeout(6):
                while True:
                    data = await self.replies.get()
                    if data[0] == command:
                        return data
                    if data[0] == 1:
                        raise ValueError(f"Companion error {data.hex()}")

    async def cli(self, line):
        return (await self.query(b"\x42" + line.encode("ascii"), 0x1D))[1:].decode().strip()

    async def require(self, line, expected="OK"):
        reply = await self.cli(line)
        if reply != expected:
            raise ValueError(f"{line}: expected {expected!r}, received {reply!r}")

    async def profile(self):
        info = await self.query(b"\x01" + bytes(7), 5)
        return struct.unpack_from("<IIBB", info, 48), struct.unpack_from("b", info, 2)[0]

    async def values(self, line):
        return dict(entry.split("=", 1) for entry in (await self.cli(line)).split())


async def until(check, timeout):
    async with asyncio.timeout(timeout):
        while True:
            result = await check()
            if result is not None:
                return result
            await asyncio.sleep(.2)


class Benchmark:
    def __init__(self, peers):
        self.origin, self.relay, self.target = self.peers = peers

    async def measure(self):
        replies = await asyncio.gather(*(peer.values("get ax25.bench") for peer in self.peers))
        return [{name: int(value) for name, value in reply.items()} for reply in replies]

    async def quiet(self, timeout=25):
        async def sample():
            values = await self.measure()
            if all(row["idle"] and not row["buf"] for row in values):
                return values
        return await until(sample, timeout)

    async def links(self):
        origin, relay, target = await asyncio.gather(
            self.origin.values("get ax25.link"),
            self.relay.values("get ax25.digi.link"),
            self.target.values("get ax25.link"),
        )
        return origin["state"], relay, target["state"]

    async def down(self):
        async def sample():
            origin, relay, target = await self.links()
            if origin == target == "down" and relay["active"] == "0":
                return await self.quiet()
        return await until(sample, 90)

    async def up(self, mode):
        async def sample():
            origin, relay, target = await self.links()
            if origin == target == "up" and (mode == "transparent" or relay["up"] == relay["down"] == "up"):
                return await self.quiet()
        return await until(sample, 55)

    async def disconnect(self):
        origin, _, target = await self.links()
        if origin == "up":
            await self.origin.require("ax25 disconnect", "OK - DISC queued")
        elif target == "up":
            await self.target.require("ax25 disconnect", "OK - DISC queued")
        return await self.down()

    async def deliver(self):
        async def sample():
            reply = await self.target.cli("ax25 read")
            if reply == "more=0 data=" + PAYLOAD.hex():
                return time.monotonic()
            if reply != "empty":
                raise ValueError(f"Unexpected payload {reply!r}")
            if (await self.origin.values("get ax25.link"))["state"] == "down":
                raise TimeoutError("Origin went down before delivery")
        return await until(sample, 85)

    async def ack(self):
        async def sample():
            data = await self.origin.values("get ax25.data")
            if data["va"] == "1" and data["pending"] == "0":
                return await self.quiet()
            if (await self.origin.values("get ax25.link"))["state"] == "down":
                raise TimeoutError("Origin went down before the data acknowledgement")
        return await until(sample, 45)

    @staticmethod
    def phase(before, after, duration):
        return {
            "duration_s": round(duration, 3),
            "devices": [
                {key: right[key] - left[key] for key in COUNTERS} for left, right in zip(before, after)
            ],
        }

    async def trial(self, round_number, scenario, mode):
        result = dict(round=round_number, scenario=scenario, mode=mode, delivered=0,
                      delivery_s=None, status="ok", phases={})
        await self.down()
        await self.relay.require("set ax25.digi.mode " + mode)
        await asyncio.gather(*(peer.require("reset ax25.bench") for peer in self.peers))
        baseline = await self.measure()
        t0 = time.monotonic()
        try:
            await self.origin.require(f"ax25 connect ZP10B-2 VIA {RELAY}", "OK - SABM queued")
            setup_end = await self.up(mode)
        except (TimeoutError, ValueError) as error:
            setup_end = await self.measure()
            result["status"] = f"setup: {error}"
        result["phases"]["setup"] = self.phase(baseline, setup_end, time.monotonic() - t0)
        data_end = setup_end
        if result["status"] == "ok":
            await asyncio.sleep(PHASE_GAP)
            fault = SCENARIOS[scenario]
            if fault:
                index, kind, marked, count = fault
                await self.peers[index].require(f"set ax25.bench {kind} {marked} {count}")
            received = int((await self.target.values("get ax25.data"))["received"])
            data_start = await self.measure()
            t0 = time.monotonic()
            try:
                await self.origin.require(f"ax25 sendhex {PAYLOAD.hex()}", "OK - AX25 data queued")
                delivered_at = await self.deliver()
                result["delivered"] = len(PAYLOAD)
                result["delivery_s"] = round(delivered_at - t0, 3)
                data_end = await self.ack()
                await self.target.require("ax25 read", "empty")
                observed = int((await self.target.values("get ax25.data"))["received"]) - received
                if observed != 1:
                    raise ValueError(f"Receiver admitted {observed} I frames for a one-frame payload")
            except (TimeoutError, ValueError) as error:
                data_end = await self.measure()
                result["status"] = f"data: {error}"
            result["phases"]["data"] = self.phase(data_start, data_end, time.monotonic() - t0)
            expected = [0, 0, 0]
            if fault:
                expected[fault[0]] = fault[3]
            actual = [row["drop"] for row in result["phases"]["data"]["devices"]]
            if actual != expected:
                result["status"] += f"; drop count {actual}, expected {expected}"
        await asyncio.sleep(PHASE_GAP)
        close_start = await self.measure()
        t0 = time.monotonic()
        try:
            close_end = await self.disconnect()
        except (TimeoutError, ValueError) as error:
            result["status"] += f"; release: {error}"
            close_end = await self.measure()
        result["phases"]["disconnect"] = self.phase(close_start, close_end, time.monotonic() - t0)
        # Separate any traffic outside the declared phase windows.
        result["off_window_air_ms"] = [
            final["air"] - first["air"] - sum(phase["devices"][index]["air"] for phase in result["phases"].values())
            for index, (first, final) in enumerate(zip(baseline, close_end))
        ]
        return result


async def run(args):
    addresses = (args.origin, args.relay, args.target)
    found = {device.address.upper(): device for device in await BleakScanner.discover(timeout=8)}
    if not all(address.upper() in found for address in addresses):
        raise SystemExit("One or more requested Heltec devices were not discovered")
    peers = [Peer(found[address.upper()]) for address in addresses]
    bench = Benchmark(peers)
    relay_enabled = False
    try:
        for index, peer in enumerate(peers):
            await peer.open()
            profile, power = await peer.profile()
            if (profile, power) != (PROFILE, -9):
                raise ValueError(f"Device {index + 1} has unexpected radio settings {profile}, {power}")
            await peer.require("get radio.txband", BAND)
            await peer.require("get repeat", "> off")
            await peer.require("get ax25.uart", "kiss")
            print(f"Device {index + 1}: {profile}, {power} dBm, {BAND}", flush=True)

        previous = await bench.relay.cli("get ax25.digi")
        if previous not in ("> off", "> " + RELAY):
            raise ValueError(f"Unexpected digipeater configuration: {previous}")
        await bench.relay.require(f"set ax25.digi {RELAY}")
        relay_enabled = True
        for peer, call in ((bench.origin, "ZP10A-1"), (bench.target, "ZP10B-2")):
            reply = await peer.cli(f"set ax25.local {call}")
            if not reply.startswith("OK"):
                raise ValueError(reply)
        with args.output.open("x", encoding="utf-8", buffering=1) as output:
            for round_number in range(args.first_round, args.first_round + args.rounds):
                modes = ("transparent", "intelligent")
                if round_number % 2 == 0:
                    modes = modes[::-1]
                for scenario in SCENARIOS:
                    for mode in modes:
                        result = await bench.trial(round_number, scenario, mode)
                        print(json.dumps(result, sort_keys=True), file=output)
                        phases = result["phases"]
                        air = (sum(row["air"] for phase in phases.values() for row in phase["devices"])
                               + sum(result["off_window_air_ms"]))
                        print(f"{round_number} {scenario} {mode}: {result['status']}; {air} ms; "
                              f"{result['delivered']} bytes", flush=True)
    finally:
        try:
            if relay_enabled and all(peer.client.is_connected for peer in peers):
                await bench.disconnect()
                await bench.relay.require("set ax25.digi.mode transparent")
                await bench.relay.require("set ax25.digi off")
                for peer in (bench.origin, bench.target):
                    reply = await peer.cli("set ax25.local off")
                    if not reply.startswith("OK"):
                        raise ValueError(reply)
                for peer in peers:
                    if await peer.profile() != (PROFILE, -9):
                        raise ValueError("Radio profile changed during measurement")
                    await peer.require("get radio.txband", BAND)
        finally:
            await asyncio.gather(*(peer.client.disconnect() for peer in peers))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--origin", required=True, help="BLE address of the originating Heltec")
    parser.add_argument("--relay", required=True, help="BLE address of the digipeater")
    parser.add_argument("--target", required=True, help="BLE address of the receiving Heltec")
    parser.add_argument("--rounds", default=2, type=int)
    parser.add_argument("--first-round", default=1, type=int)
    parser.add_argument("--output", required=True, type=Path)
    asyncio.run(run(parser.parse_args()))
