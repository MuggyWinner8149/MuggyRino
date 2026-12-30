#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Contributors to MuggyRino
# SPDX-License-Identifier: MIT

"""Replay busy Twitch chat against an isolated macOS MuggyRino package."""

import argparse
import csv
import ctypes
import hashlib
import json
import os
import plistlib
import re
import selectors
import shutil
import signal
import socket
import socketserver
import statistics
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zipfile
from contextlib import ExitStack, contextmanager
from datetime import datetime, timezone
from pathlib import Path

EMOTE_ID = "soak_fixture_animation"
EMOTE_NAME = "SoakEmote"
EMOTE_URL = "https://static-cdn.jtvnw.net/emoticons/v2/{}/default/dark/{}.0"
MARKER = re.compile(rb"\bsoak-(\d+)-(\d+)\b")
MIB = 1024 * 1024
UI_TIMING = re.compile(rb"\bMUGGY_REPLAY_UI (typing|scrolling) ([0-9]+\.[0-9]+)\b")
UI_TIMEOUT = re.compile(rb"\bMUGGY_REPLAY_UI_TIMEOUT (typing|scrolling)\b")


def now_utc():
    return datetime.now(timezone.utc).isoformat(timespec="seconds")


def positive(value):
    number = int(value)
    if number <= 0:
        raise argparse.ArgumentTypeError("must be greater than zero")
    return number


class ProcessUsage:
    """Use the same memory footprint and calibrated Mach CPU time as the release benchmark."""

    class Timebase(ctypes.Structure):
        _fields_ = [("numerator", ctypes.c_uint32), ("denominator", ctypes.c_uint32)]

    class Counters(ctypes.Structure):
        _fields_ = [("uuid", ctypes.c_ubyte * 16)] + [
            (key, ctypes.c_uint64)
            for key in (
                "user",
                "system",
                "package_wakeups",
                "interrupt_wakeups",
                "pageins",
                "wired",
                "rss",
                "footprint",
                "started",
                "exited",
            )
        ]

    def __init__(self):
        self.process_type = None
        if sys.platform != "darwin":
            import psutil

            self.process_type = psutil.Process
            return
        scale = self.Timebase()
        if ctypes.CDLL(None).mach_timebase_info(ctypes.byref(scale)) != 0:
            raise RuntimeError("Could not read the Mach CPU timebase")
        self.seconds_per_tick = scale.numerator / scale.denominator / 1e9
        self.read = ctypes.CDLL(
            "/usr/lib/libproc.dylib", use_errno=True
        ).proc_pid_rusage
        self.read.argtypes = [ctypes.c_int, ctypes.c_int, ctypes.c_void_p]
        self.read.restype = ctypes.c_int

    def __call__(self, pid):
        if self.process_type is not None:
            process = self.process_type(pid)
            times = process.cpu_times()
            return process.memory_info().rss / MIB, times.user + times.system
        counters = self.Counters()
        if self.read(pid, 0, ctypes.byref(counters)) != 0:
            raise OSError(ctypes.get_errno(), "Could not read process counters")
        return counters.footprint / MIB, (
            counters.user + counters.system
        ) * self.seconds_per_tick


def fixture_gif(size):
    """Draw four frames with changing colors and a moving highlight."""
    data = bytearray(b"GIF89a")
    data.extend(struct.pack("<HHBBB", size, size, 0x81, 0, 0))
    data.extend(bytes((22, 35, 49, 26, 211, 166, 247, 108, 156, 248, 216, 110)))
    data.extend(b"\x21\xff\x0bNETSCAPE2.0\x03\x01\x00\x00\x00")
    for frame in range(4):
        data.extend(b"\x21\xf9\x04\x04\x0c\x00\x00\x00")
        data.extend(b"\x2c" + struct.pack("<HHHHB", 0, 0, size, size, 0))
        # Resetting between pixels lets this tiny fixture use a fixed 3-bit code.
        payload = bytearray()
        word = bits = 0
        for position in range(size * size + 1):
            x, y = position % size, position // size
            if position == size * size:
                codes = (5,)
            else:
                marker = abs(x - (frame + 1) * size // 5) + abs(y - size // 2)
                color = 3 if marker < size // 5 else 1 + (frame + (x > y)) % 2
                codes = (4, color)
            for code in codes:
                word |= code << bits
                bits += 3
                if bits >= 8:
                    payload.append(word & 255)
                    word >>= 8
                    bits -= 8
        if bits:
            payload.append(word)
        data.append(2)
        for offset in range(0, len(payload), 255):
            chunk = payload[offset : offset + 255]
            data.append(len(chunk))
            data.extend(chunk)
        data.append(0)
    data.append(0x3B)
    return data


class ChatHandler(socketserver.StreamRequestHandler):
    def setup(self):
        super().setup()
        self.nick = ""
        self.write_lock = threading.Lock()

    def send_lines(self, lines):
        with self.write_lock:
            self.request.sendall(("\r\n".join(lines) + "\r\n").encode())

    def handle(self):
        try:
            for data in self.rfile:
                verb, _, args = data.decode("utf-8", "replace").strip().partition(" ")
                if verb == "CAP" and args.startswith("REQ "):
                    self.send_lines([f":fixture CAP * ACK {args[4:]}"])
                elif verb == "NICK":
                    self.nick = args
                    self.send_lines(
                        [
                            f":fixture 001 {args} :Welcome",
                            f":fixture 376 {args} :End of MOTD",
                        ]
                    )
                elif verb == "JOIN":
                    for room in args.split(","):
                        self.join_room(room)
                elif verb == "PING":
                    self.send_lines([f":fixture PONG fixture {args}"])
        except (BrokenPipeError, ConnectionResetError):
            pass
        finally:
            with self.server.lock:
                for room in list(self.server.peers):
                    if self.server.peers[room] is self:
                        del self.server.peers[room]

    def join_room(self, room):
        if room not in self.server.room_ids:
            return
        room_id = self.server.room_ids[room]
        self.send_lines(
            [
                f":{self.nick}!fixture@fixture JOIN {room}",
                f":fixture 353 {self.nick} = {room} :{self.nick}",
                f":fixture 366 {self.nick} {room} :End of NAMES",
                f"@room-id={room_id};slow=0;emote-only=0;followers-only=-1;subs-only=0 :fixture ROOMSTATE {room}",
            ]
        )
        with self.server.lock:
            self.server.peers[room] = self


class ChatServer(socketserver.ThreadingTCPServer):
    daemon_threads = True

    def __init__(self, rooms):
        super().__init__(("127.0.0.1", 0), ChatHandler)
        self.room_ids = {f"#{room}": 990100000 + n for n, room in enumerate(rooms)}
        self.peers = {}
        self.lock = threading.Lock()

    def ready(self):
        with self.lock:
            return len(self.peers) == len(self.room_ids)

    def disconnect(self):
        with self.lock:
            peers = set(self.peers.values())
            self.peers.clear()
        for peer in peers:
            try:
                peer.request.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass

    def send(self, first, count):
        with self.lock:
            peers = tuple(self.peers.items())
        if len(peers) != len(self.room_ids):
            raise RuntimeError("A fixture room disconnected")
        wall_ms = int(time.time() * 1000)
        batches = {}
        for room, peer in peers:
            room_id = self.room_ids[room]
            room_number = int(room.rsplit("_", 1)[1])
            lines = batches.setdefault(peer, [])
            for index in range(first, first + count):
                name = f"Viewer{index % 24:02d}"
                marker = f"soak-{room_number:02d}-{index:06d}"
                body = f"{EMOTE_NAME} {marker} Checking the chat layout and its place in history."
                lines.append(
                    f"@color=#80b0ff;display-name={name};"
                    f"emotes={EMOTE_ID}:0-{len(EMOTE_NAME) - 1};id=fixture-{room_number}-{index};"
                    f"room-id={room_id};tmi-sent-ts={wall_ms};user-id={800 + index % 24} "
                    f":{name.lower()}!fixture@fixture PRIVMSG {room} :{body}"
                )
        for peer, lines in batches.items():
            peer.send_lines(lines)


class ProxyHandler(socketserver.BaseRequestHandler):
    """Allow the isolated app's IRC socket to reach the fixture through Qt's proxy."""

    def handle(self):
        self.request.settimeout(4)
        try:
            self.connect_fixture()
        except (OSError, ValueError):
            return

    def connect_fixture(self):
        data = b""
        while b"\r\n\r\n" not in data and len(data) < 8192:
            chunk = self.request.recv(4096)
            if not chunk:
                return
            data += chunk
        header, delimiter, initial = data.partition(b"\r\n\r\n")
        target = f"127.0.0.1:{self.server.irc_port}".encode()
        if not delimiter or header.split(b"\r\n", 1)[0].split()[:2] != [
            b"CONNECT",
            target,
        ]:
            self.request.sendall(
                b"HTTP/1.1 403 Fixture only\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"
            )
            return
        with socket.create_connection(
            ("127.0.0.1", self.server.irc_port), timeout=4
        ) as irc:
            self.request.sendall(b"HTTP/1.1 200 Connection Established\r\n\r\n")
            if initial:
                irc.sendall(initial)
            with selectors.DefaultSelector() as ready:
                ready.register(irc, selectors.EVENT_READ, self.request)
                ready.register(self.request, selectors.EVENT_READ, irc)
                while True:
                    for key, _ in ready.select(timeout=10):
                        chunk = key.fileobj.recv(65536)
                        if not chunk:
                            return
                        key.data.sendall(chunk)


class LocalProxy(socketserver.ThreadingTCPServer):
    daemon_threads = True

    def __init__(self, irc_port):
        super().__init__(("127.0.0.1", 0), ProxyHandler)
        self.irc_port = irc_port


@contextmanager
def serving(server):
    with server:
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            yield server.server_address[1]
        finally:
            server.shutdown()


def seed_bundle(source, output, rooms, scrollback, fixture_name="Soak"):
    display_name = f"MuggyRino {fixture_name} QA"
    app = output / f"{display_name}.app"
    subprocess.run(["ditto", str(source), str(app)], check=True, timeout=60)
    plist = app / "Contents/Info.plist"
    with plist.open("rb") as stream:
        metadata = plistlib.load(stream)
    output_id = hashlib.sha256(os.fsencode(output)).hexdigest()[:10]
    metadata["CFBundleIdentifier"] = (
        f"app.muggyrino.qa.{fixture_name.lower()}.{output_id}"
    )
    metadata["CFBundleDisplayName"] = display_name
    metadata["CFBundleName"] = display_name
    with plist.open("wb") as stream:
        plistlib.dump(metadata, stream)
    subprocess.run(
        ["codesign", "--force", "--sign", "-", str(app)], check=True, timeout=30
    )

    storage = app / "Contents/MacOS"
    (storage / "modes").write_text("portable\n")
    seed_profile(storage, rooms, scrollback)
    return app, storage, metadata["CFBundleShortVersionString"]


def seed_native_package(package, output, rooms, scrollback, release_tag):
    if sys.platform == "win32":
        destination = output / "program"
        with zipfile.ZipFile(package) as archive:
            archive.extractall(destination)
        candidates = list(destination.rglob("MuggyRino.exe"))
        if len(candidates) != 1:
            raise RuntimeError("The portable ZIP must contain one MuggyRino.exe")
        launcher = candidates[0]
        storage = launcher.parent
    else:
        image = output / "MuggyRino.AppImage"
        shutil.copyfile(package, image)
        image.chmod(0o755)
        subprocess.run(
            [image, "--appimage-extract"], cwd=output, check=True,
            stdout=subprocess.DEVNULL, timeout=90,
        )
        unpacked = output / "squashfs-root"
        launcher = unpacked / "AppRun"
        storage = unpacked / "usr" / "bin"
        if not launcher.is_file() or not (storage / "MuggyRino").is_file():
            raise RuntimeError("The AppImage did not contain the expected MuggyRino launcher")
    modes = storage / "modes"
    if (storage / "Settings").exists():
        raise RuntimeError("Replays require an empty test profile")
    original_modes = modes.read_text() if modes.exists() else ""
    modes.write_text(original_modes.rstrip() + "\nportable\n")
    seed_profile(storage, rooms, scrollback)
    return launcher, storage, release_tag


def seed_profile(storage, rooms, scrollback):
    """Use the same anonymous tabs and local emote for package tests."""
    settings = storage / "Settings"
    settings.mkdir(parents=True)
    (settings / "settings.json").write_text(
        json.dumps(
            {
                "logging": {"enabled": True},
                "emotes": {
                    **{
                        provider: {
                            "global": False,
                            "channel": False,
                            "liveupdates": False,
                        }
                        for provider in ("bttv", "ffz", "seventv", "7tv")
                    },
                    "enableGifAnimations": True,
                },
                "misc": {
                    "scrollback": {"splitLimit": scrollback},
                    "twitch": {"loadMessageHistoryOnConnect": False},
                },
                "muggyrino": {"updates": {"automaticChecks": False}},
            }
        )
    )
    (settings / "window-layout.json").write_text(
        json.dumps(
            {
                "windows": [
                    {
                        "type": "main",
                        "x": 110,
                        "y": 110,
                        "width": 940,
                        "height": 560,
                        "state": "normal",
                        "tabs": [
                            {
                                "title": f"Soak {number:02d}",
                                "selected": number == 0,
                                "splits2": {
                                    "type": "split",
                                    "data": {
                                        "type": "twitch",
                                        "name": name,
                                        "anonymous": True,
                                    },
                                },
                            }
                            for number, name in enumerate(rooms)
                        ],
                    }
                ],
            }
        )
    )
    # Seed only the synthetic emote in this disposable profile's normal cache.
    cache = storage / "Cache"
    cache.mkdir()
    for scale, size in enumerate((28, 56, 112), 1):
        url = EMOTE_URL.format(EMOTE_ID, scale).encode()
        image = fixture_gif(size)
        for header in (b"User-Agent", b"user-agent"):
            filename = hashlib.sha256(url + header).hexdigest()
            (cache / filename).write_bytes(image)


class LogCheck:
    def __init__(self, directory, rooms):
        self.directory = directory
        self.next_numbers = [0] * rooms
        self.offsets = {}
        self.lines = 0
        self.unexpected = 0
        self.first_error = None

    def scan(self):
        for path in sorted(self.directory.glob("soak_*/*.log")):
            room_number = int(path.parent.name.rsplit("_", 1)[1])
            with path.open("rb") as stream:
                stream.seek(self.offsets.get(path, 0))
                while True:
                    offset = stream.tell()
                    line = stream.readline()
                    if not line.endswith(b"\n"):
                        self.offsets[path] = offset
                        break
                    match = MARKER.search(line)
                    if not match:
                        continue
                    room, number = map(int, match.groups())
                    self.lines += 1
                    expected = self.next_numbers[room_number]
                    if room != room_number or number != expected:
                        self.unexpected += 1
                        if self.first_error is None:
                            self.first_error = {
                                "room": room_number,
                                "seen_room": room,
                                "expected_message": expected,
                                "logged_message": number,
                            }
                    self.next_numbers[room_number] = max(expected, number + 1)

    def caught_up(self, sent_per_room):
        self.scan()
        return all(number == sent_per_room for number in self.next_numbers)


def wait_for(check, process, seconds, description):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        exit_code = process.poll()
        if exit_code is not None:
            raise RuntimeError(f"MuggyRino exited with code {exit_code} while {description}")
        if check():
            return
        time.sleep(0.1)
    raise RuntimeError(f"Timed out while {description}")


def save_result(output, result):
    temporary = output / "report.tmp"
    temporary.write_text(json.dumps(result, indent=2) + "\n")
    temporary.replace(output / "report.json")


def application_environment():
    return {
        name: value for name, value in os.environ.items()
        if name not in {"GH_TOKEN", "GITHUB_TOKEN", "CHATTERINO_LOG_TO_FILE"}
        and not name.startswith("ACTIONS_")
    }


def fixture_environment(port, proxy_port):
    return application_environment() | {
        "CHATTERINO2_TWITCH_SERVER_HOST": "127.0.0.1",
        "CHATTERINO2_TWITCH_SERVER_SECURE": "false",
        "CHATTERINO2_TWITCH_SERVER_PORT": str(port),
        "CHATTERINO2_PROXY_URL": f"http://127.0.0.1:{proxy_port}",
        "QT_LOGGING_RULES": "chatterino.http.debug=true;chatterino.helper.debug=true",
    }


def launch_copy(storage, port, proxy_port, output_stream, launcher=None, measure=False):
    environment = fixture_environment(port, proxy_port)
    environment["QT_FORCE_STDERR_LOGGING"] = "1"
    environment["QT_MESSAGE_PATTERN"] = "[%{time process}] %{category}: %{message}"
    if measure:
        environment["MUGGYRINO_REPLAY_UI"] = "1"
    return subprocess.Popen(
        [str(launcher or (storage / "MuggyRino")), "--safe-mode", "--login", "soak_guest"],
        env=environment,
        stdout=output_stream,
        stderr=subprocess.STDOUT,
    )


def stop_copy(process):
    if process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=12)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=5)


def read_ui_timings(log, start):
    samples = {"typing": [], "scrolling": []}
    timeouts = {"typing": 0, "scrolling": 0}
    with log.open("rb") as stream:
        stream.seek(start)
        for line in stream:
            if match := UI_TIMING.search(line):
                kind, milliseconds = match.groups()
                samples[kind.decode()].append(float(milliseconds))
            elif match := UI_TIMEOUT.search(line):
                timeouts[match[1].decode()] += 1
    report = {}
    for kind, values in samples.items():
        values.sort()
        report[kind] = {
            "samples": len(values),
            "timeouts": timeouts[kind],
            "p50_ms": statistics.median(values) if values else None,
            "p95_ms": values[(95 * len(values) + 99) // 100 - 1] if values else None,
        }
    return report


def run(args, output):
    rooms = [f"soak_{i:02d}" for i in range(args.rooms)]
    result = {
        "status": "preparing",
        "duration_seconds": args.seconds,
        "room_count": args.rooms,
        "scrollback": args.scrollback,
        "steady_messages_per_second": args.rooms * args.rate,
        "sample_every_seconds": args.sample_seconds,
        "reconnects": [],
    }
    save_result(output, result)
    if sys.platform == "darwin":
        application, storage, version = seed_bundle(args.app, output, rooms, args.scrollback)
        launcher = None
    else:
        application, storage, version = seed_native_package(
            args.app, output, rooms, args.scrollback, args.release_tag
        )
        launcher = application
    result.update(app=str(application), version=version, status="connecting")
    result["memory_measurement"] = "physical footprint" if sys.platform == "darwin" else "RSS"

    usage = ProcessUsage()
    checker = LogCheck(storage / "Logs/Twitch/Channels", args.rooms)
    started = None
    app_log = output / "app.log"
    samples = []
    sent = 0
    largest_send_delay = 0.0

    with ExitStack() as fixtures:
        irc = ChatServer(rooms)
        port = fixtures.enter_context(serving(irc))
        proxy_port = fixtures.enter_context(serving(LocalProxy(port)))
        output_stream = fixtures.enter_context(app_log.open("wb"))
        process = launch_copy(storage, port, proxy_port, output_stream, launcher, measure=True)
        fixtures.callback(stop_copy, process)
        result["pid"] = process.pid
        save_result(output, result)
        print(
            json.dumps(
                {"status": "connecting", "app": str(application), "pid": process.pid}
            ),
            flush=True,
        )
        try:
            wait_for(irc.ready, process, 120, "joining all fixture rooms")
            for start in range(0, args.scrollback, 32):
                count = min(32, args.scrollback - start)
                irc.send(sent, count)
                sent += count
            wait_for(lambda: checker.caught_up(sent), process, 40, "filling scrollback")

            ui_start = app_log.stat().st_size
            result["status"] = "running"
            result["started_utc"] = now_utc()
            started = time.monotonic()
            last_sample = started
            _, last_cpu = usage(process.pid)

            def sample():
                nonlocal last_sample, last_cpu
                checker.scan()
                stamp = time.monotonic()
                footprint, cpu = usage(process.pid)
                record = {
                    "seconds": round(stamp - started, 2),
                    "footprint_mib": round(footprint, 1),
                    "cpu_percent_one_core": round(
                        (cpu - last_cpu) * 100 / max(stamp - last_sample, 0.001), 2
                    ),
                    "sent": sent * args.rooms,
                    "logged": checker.lines,
                    "largest_room_backlog": max(sent - n for n in checker.next_numbers),
                    "unexpected_lines": checker.unexpected,
                }
                samples.append(record)
                result.update(
                    last_sample=record, first_order_problem=checker.first_error
                )
                save_result(output, result)
                print(json.dumps(record), flush=True)
                return record

            with (output / "samples.csv").open("w", newline="") as sample_file:
                columns = (
                    "seconds",
                    "footprint_mib",
                    "cpu_percent_one_core",
                    "sent",
                    "logged",
                    "largest_room_backlog",
                    "unexpected_lines",
                )
                csv_writer = csv.DictWriter(sample_file, fieldnames=columns)
                csv_writer.writeheader()
                csv_writer.writerow(sample())
                sample_file.flush()
                next_sample = started + args.sample_seconds
                reconnect_delay = 0.0
                for pulse in range(args.seconds * args.rate):
                    deadline = started + pulse / args.rate + reconnect_delay
                    time.sleep(max(0, deadline - time.monotonic()))
                    largest_send_delay = max(
                        largest_send_delay, time.monotonic() - deadline
                    )
                    if process.poll() is not None:
                        raise RuntimeError("MuggyRino exited during the replay")
                    if pulse and args.reconnect_every and pulse % (
                        args.reconnect_every * args.rate
                    ) == 0:
                        # Finish the current batch before dropping the fixture
                        # connection so every sent message remains checkable.
                        wait_for(
                            lambda sent=sent: checker.caught_up(sent), process, 20,
                            "logging messages before the disconnect",
                        )
                        disconnected = time.monotonic()
                        trace = {"start": app_log.stat().st_size}
                        irc.disconnect()
                        wait_for(irc.ready, process, 75,
                                 "rejoining all rooms during the replay")
                        elapsed = time.monotonic() - disconnected
                        trace["end"] = app_log.stat().st_size
                        result.setdefault("reconnect_log_ranges", []).append(trace)
                        reconnect_delay += max(0, time.monotonic() - deadline)
                        result["reconnects"].append(round(elapsed, 2))
                        save_result(output, result)
                    count = 8 if pulse and pulse % (args.rate * 300) == 0 else 1
                    irc.send(sent, count)
                    sent += count
                    if time.monotonic() >= next_sample:
                        csv_writer.writerow(sample())
                        sample_file.flush()
                        next_sample += args.sample_seconds
                time.sleep(max(0, started + args.seconds + reconnect_delay - time.monotonic()))
                wait_for(
                    lambda: checker.caught_up(sent),
                    process,
                    60,
                    "draining the chat logs",
                )
                csv_writer.writerow(sample())
                sample_file.flush()

            # Keep only quantitative observations in the report.
            result["elapsed_seconds"] = round(time.monotonic() - started, 2)
            result["largest_send_delay_seconds"] = round(largest_send_delay, 3)
            result["sent"] = sent * args.rooms
            result["logged"] = checker.lines
            result["unexpected_lines"] = checker.unexpected
            with app_log.open("rb") as stream:
                result["fixture_emote_cache_hits"] = sum(
                    b"[CACHED] 200" in line and EMOTE_ID.encode() in line
                    for line in stream
                )
            peaks = [item["footprint_mib"] for item in samples]
            result["memory"] = {
                "first_mib": peaks[0],
                "last_mib": peaks[-1],
                "peak_mib": max(peaks),
            }
            if len(peaks) >= 12:
                span = min(15, len(peaks) // 3)
                early = statistics.median(peaks[1 : 1 + span])
                late = statistics.median(peaks[-span:])
                result["memory"].update(
                    early_median_mib=early,
                    late_median_mib=late,
                    median_change_mib=round(late - early, 1),
                )
            result["ui_timings"] = read_ui_timings(app_log, ui_start)
            if args.require_ui_timings and any(
                measurement["samples"] < 2 or measurement["timeouts"]
                for measurement in result["ui_timings"].values()
            ):
                raise RuntimeError("Typing or scrolling samples did not reach a paint in time")
            if args.max_ui_p95_ms and any(
                measurement["p95_ms"] is not None
                and measurement["p95_ms"] > args.max_ui_p95_ms
                for measurement in result["ui_timings"].values()
            ):
                raise RuntimeError("Typing or scrolling exceeded the replay latency budget")
            if checker.unexpected or checker.lines != result["sent"]:
                raise RuntimeError(
                    "Logged messages differ from the sent room sequences"
                )
            if result["fixture_emote_cache_hits"] == 0:
                raise RuntimeError("No fixture emote was loaded during the replay")
            result["status"] = "passed"
        except (Exception, KeyboardInterrupt) as error:
            result.update(
                status="failed",
                error=str(error) or type(error).__name__,
                elapsed_seconds=round(time.monotonic() - started, 2) if started else 0,
                sent=sent * args.rooms,
                logged=checker.lines,
            )
            raise
        finally:
            save_result(output, result)
    return result


def connection_failures(source, output):
    rooms = ["soak_00", "soak_01"]
    _, storage, _ = seed_bundle(source, output, rooms, 1000, "Reconnect")
    checker = LogCheck(storage / "Logs/Twitch/Channels", len(rooms))
    irc = ChatServer(rooms)
    with (
        serving(irc) as port,
        serving(LocalProxy(port)) as proxy_port,
        (output / "reconnect.log").open("wb") as log,
    ):
        process = launch_copy(storage, port, proxy_port, log)
        try:
            wait_for(irc.ready, process, 30, "joining reconnect test rooms")
            irc.send(0, 32)
            wait_for(
                lambda: checker.caught_up(32),
                process,
                10,
                "logging the first messages",
            )
            started = time.monotonic()
            irc.disconnect()
            wait_for(
                irc.ready,
                process,
                75,
                "rejoining after the fixture drops the connection",
            )
            reconnect_seconds = time.monotonic() - started
            irc.send(32, 256)
            wait_for(
                lambda: checker.caught_up(288),
                process,
                20,
                "logging the reconnect burst",
            )
            if checker.unexpected or checker.lines != 288 * len(rooms):
                raise RuntimeError(
                    "Messages before and after the disconnect did not match"
                )

            # Test a crash only after the earlier lines are confirmed on disk.
            process.kill()
            process.wait(timeout=8)
            irc.disconnect()
            process = launch_copy(storage, port, proxy_port, log)
            wait_for(
                irc.ready,
                process,
                30,
                "reopening after the test process was killed",
            )
            irc.send(288, 16)
            checker = LogCheck(storage / "Logs/Twitch/Channels", len(rooms))
            wait_for(
                lambda: checker.caught_up(304),
                process,
                12,
                "checking logs across the restart",
            )
            if checker.unexpected or checker.lines != 304 * len(rooms):
                raise RuntimeError(
                    "Flushed messages changed after restarting the test copy"
                )
            return {
                "reconnect_seconds": round(reconnect_seconds, 2),
                "reconnect_burst_messages": 256 * len(rooms),
                "ordered_lines_across_restart": checker.lines,
            }
        finally:
            stop_copy(process)


def log_directory_failure(source, output, report, observe_seconds):
    rooms = ["soak_00"]
    app, storage, _ = seed_bundle(source, output, rooms, 1000, "LogWrite")
    destination = output / "log-test-destination"
    destination.write_text("Fixture file occupying the directory path.\n")
    settings_path = storage / "Settings/settings.json"
    settings = json.loads(settings_path.read_text())
    settings["logging"]["path"] = str(destination)
    settings_path.write_text(json.dumps(settings))
    log_path = output / "log-directory.log"
    open_failure = b"Unable to create logging path"

    def log_files():
        return sorted((destination / "Twitch/Channels/soak_00").glob("*.log"))

    def logged_numbers():
        return [
            int(match[1])
            for path in log_files()
            for match in MARKER.findall(path.read_bytes())
        ]

    irc = ChatServer(rooms)
    with (
        serving(irc) as port,
        serving(LocalProxy(port)) as proxy_port,
        log_path.open("wb") as log,
    ):
        process = launch_copy(storage, port, proxy_port, log)
        try:
            wait_for(irc.ready, process, 30, "joining the log-directory test")
            irc.send(0, 16)
            wait_for(
                lambda: open_failure in log_path.read_bytes(),
                process,
                12,
                "detecting the blocked log directory",
            )
            report.update(stage="log_directory_blocked", app=str(app))
            save_result(output, report)
            time.sleep(observe_seconds)
            destination.unlink()
            destination.mkdir()
            wait_for(
                lambda: logged_numbers() == list(range(16)),
                process,
                14,
                "recovering all messages from the outage without new chat",
            )
            irc.send(16, 16)
            wait_for(
                lambda: logged_numbers() == list(range(32)),
                process,
                12,
                "logging new messages after the first recovery",
            )

            # Take away an already open destination and exceed the per-file limit.
            retained = 256
            skipped = 16
            entry_count = retained + skipped
            saved_directory = output / "temporarily-unavailable-logs"
            destination.rename(saved_directory)
            irc.send(32, entry_count)
            report.update(stage="log_queue_overflow")
            save_result(output, report)
            time.sleep(max(2, observe_seconds))
            saved_directory.rename(destination)
            before_restart = list(range(32 + retained))

            def overflow_recovered():
                markers = sum(
                    path.read_bytes().count(b"# Log gap 16 entries skipped")
                    for path in log_files()
                )
                return markers == 1 and logged_numbers() == before_restart

            wait_for(
                overflow_recovered,
                process,
                16,
                "saving the queue and marking the overflow gap",
            )
            report.update(stage="log_queue_drained")
            save_result(output, report)

            stop_copy(process)
            irc.disconnect()
            process = launch_copy(storage, port, proxy_port, log)
            wait_for(irc.ready, process, 30, "reopening with a usable log directory")
            first_new = 32 + entry_count
            irc.send(first_new, 24)
            expected = before_restart + list(range(first_new, first_new + 24))
            wait_for(
                lambda: logged_numbers() == expected,
                process,
                12,
                "logging after the directory was repaired and the app reopened",
            )
            return {
                "lines_restored_without_new_chat": 16,
                "lines_logged_normally_after_recovery": 16,
                "overflow_lines_recovered": retained,
                "overflow_lines_marked_skipped": skipped,
                "lines_logged_after_reopening": 24,
            }
        finally:
            stop_copy(process)


def run_faults(args, output):
    result = {"status": "running", "stage": "connection_failures"}
    save_result(output, result)
    try:
        result["connection"] = connection_failures(args.app, output)
        result["stage"] = "testing_log_directory"
        save_result(output, result)
        result["logging"] = log_directory_failure(
            args.app, output, result, args.observe_fault_seconds
        )
        result.update(status="passed", stage="complete")
    except (Exception, KeyboardInterrupt) as error:
        result.update(status="failed", error=str(error) or type(error).__name__)
        raise
    finally:
        save_result(output, result)
    return result


def main():
    if not (sys.platform in {"darwin", "win32"} or sys.platform.startswith("linux")):
        raise SystemExit("The replay runner supports macOS, Windows, and Linux.")
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("app", type=Path, help="MuggyRino.app, portable ZIP, or AppImage")
    parser.add_argument("--release-tag", help="Release identifier to include in the report")
    parser.add_argument("--require-ui-timings", action="store_true")
    parser.add_argument("--max-ui-p95-ms", type=positive,
                        help="Optional maximum p95 for both measured widget actions")
    parser.add_argument(
        "--output", type=Path, help="New directory for the isolated app and report"
    )
    parser.add_argument("--seconds", type=positive, default=3 * 60 * 60)
    parser.add_argument("--rooms", type=positive, default=50)
    parser.add_argument(
        "--rate",
        type=positive,
        default=4,
        help="Steady messages per second in each room",
    )
    parser.add_argument("--scrollback", type=positive, default=1000)
    parser.add_argument("--sample-seconds", type=positive, default=60)
    parser.add_argument(
        "--reconnect-every", type=positive,
        help="Drop the fixture connection after this many seconds of replay",
    )
    parser.add_argument(
        "--faults",
        action="store_true",
        help="Run a short disconnect, restart, and log-directory drill",
    )
    parser.add_argument(
        "--observe-fault-seconds",
        type=positive,
        default=1,
        help="Time to inspect the temporary app while writes are blocked",
    )
    args = parser.parse_args()
    args.app = args.app.resolve()
    if sys.platform == "darwin":
        source_storage = args.app / "Contents/MacOS"
        if not (source_storage / "MuggyRino").is_file():
            parser.error("app must be a MuggyRino.app bundle")
        modes = source_storage / "modes"
        if (source_storage / "Settings").exists() or (
            modes.is_file() and b"portable" in modes.read_bytes().split()
        ):
            parser.error("use an app bundle without an existing portable profile")
    else:
        suffix = ".zip" if sys.platform == "win32" else ".appimage"
        if not args.app.is_file() or args.app.suffix.lower() != suffix:
            parser.error(f"use a released MuggyRino {suffix} package")
        if args.faults:
            parser.error("the standalone fault drill currently uses the Mac bundle")

    output = (
        args.output.resolve()
        if args.output
        else Path(tempfile.mkdtemp(prefix="muggyrino-soak-"))
    )
    if args.output:
        if output.is_relative_to(args.app):
            parser.error("--output must be outside the source app bundle")
        output.mkdir(parents=True, mode=0o700)
    print(f"Report directory: {output}", flush=True)

    def stop(_signum, _frame):
        raise KeyboardInterrupt

    signal.signal(signal.SIGTERM, stop)
    result = run_faults(args, output) if args.faults else run(args, output)
    print(json.dumps(result, indent=2), flush=True)


if __name__ == "__main__":
    main()
