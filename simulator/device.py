# SPDX-License-Identifier: Apache-2.0
"""Relay a selected board's input and upload Studio edits over one serial connection."""

import json
import queue
import re
import subprocess
import sys
import tempfile
import threading
import time
import zlib
from contextlib import suppress
from pathlib import Path
from urllib.parse import urlsplit

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from sync_sdcard import ANSI, open_device, read_token, send_blocks

POINTER = re.compile(r"TOUCH (DOWN|MOVE|UP) (\d+) (\d+)")
TAP = re.compile(r"\btap source=touch x=(\d+) y=(\d+)\b")
LEGACY_HELP = "commands: scene [n] | stock [n] | mode | food 0..3 | light 0..4 | visitor | breed"


def serial_ports():
    from serial.tools import list_ports

    # Prefer a persistent name when Linux exposes one.
    aliases = {p.resolve(): str(p) for p in Path("/dev/serial/by-id").glob("*")}
    return [{"port": aliases.get(Path(p.device).resolve(), p.device), "name": p.description}
            for p in list_ports.comports() if p.vid is not None]


class UploadInterrupted(OSError):
    """The receiver may still expect binary data."""


def board_profile(ser):
    # Some bridges reset the board when opened. Retry on this connection while it boots.
    for attempt in range(5):
        ser.write(b"\nlayoutinfo\n")
        try:
            reply = read_token(ser, ("LAYOUTINFO ", LEGACY_HELP), timeout=2)
            break
        except TimeoutError:
            if attempt == 4:
                raise
    if reply.startswith(LEGACY_HELP):
        return None
    fields = reply.split()
    if len(fields) != 4 or fields[1:3] != ["1024", "600"] or fields[3] not in ("esp32s31", "esp32p4"):
        raise ValueError(f"Unsupported ESP-Shoal layout profile: {reply}")
    return fields[3]


def send_layout(ser, data, on_line=None):
    try:
        ser.write(f"layoutput {len(data)} {zlib.crc32(data):08x}\n".encode("ascii"))
        ready = read_token(ser, ("LAYOUT_READY", "LAYOUT ERR", LEGACY_HELP), on_line=on_line)
        if ready.startswith(LEGACY_HELP):
            raise ValueError("Update board firmware to enable in-memory layout uploads.")
        if ready != "LAYOUT_READY":
            raise ValueError(f"Layout rejected: {ready}")
        send_blocks(ser, data, "LAYOUT ERR", on_line)
        result = read_token(ser, ("LAYOUT OK", "LAYOUT ERR"), timeout=30, on_line=on_line)
        if result != "LAYOUT OK":
            raise ValueError(f"Layout activation failed: {result}")
    except (OSError, EOFError, RuntimeError, queue.Empty) as exc:
        raise UploadInterrupted(f"Layout transfer interrupted: {exc}") from exc


def push_layout(ser, gspc, source, directory, soc, on_line, progress):
    scene = source or ROOT / "scenes/aquarium.json"
    source_json = json.loads(scene.read_text(encoding="utf-8"))
    width, height = 1024, 600
    if not isinstance(source_json, dict) or (source_json.get("w"), source_json.get("h")) != (width, height):
        raise ValueError(f"Expected a {width} × {height} scene for this board.")
    objects = source_json.get("objects", [])
    if not isinstance(objects, list) or not any(isinstance(o, dict) and o.get("bind") == "habitat"
                                                and o.get("canvas") == "draw" for o in objects):
        raise ValueError("Keep the habitat draw canvas in this layout.")
    bundle = directory / "studio.gspb"
    progress(f"Compiling {scene.name} for {soc}")
    result = subprocess.run([gspc, "pack", scene, "--platform-soc", soc,
                             "--psram", "--deployable", "--gen-dir", directory / "gen",
                             "--api-header", directory / "layout.h", "-o", bundle],
                            capture_output=True, text=True, timeout=90)
    if result.returncode:
        raise ValueError((result.stderr or result.stdout or "GSP layout compilation failed").strip()[-1000:])
    if not 32 <= bundle.stat().st_size <= 2 * 1024 * 1024:
        raise ValueError("Compiled layout must fit the board's 2 MiB upload limit.")
    compiled = json.loads((directory / "layout.api.json").read_text(encoding="utf-8"))["scenes"][0]
    canvas = next((o for o in compiled["objects"] if o.get("name") == "habitat"), {})
    expected = {"x1": 0, "y1": 0, "x2": width, "y2": height}
    if canvas.get("bounds") != expected or canvas.get("type") != "image" or not canvas.get("canvas"):
        raise ValueError("Keep the habitat canvas at the board profile's original size and position.")
    progress("Sending layout")
    send_layout(ser, bundle.read_bytes(), on_line)


class DeviceLink:
    def __init__(self, backend, api, layout=None):
        sys.path.insert(0, str(backend.component / "tools/sim_bridge"))
        from rpc_client import connect

        endpoint = urlsplit(api)
        self.rpc = lambda: connect(host=endpoint.hostname, port=endpoint.port, timeout=2)
        self.layout, self.gspc = layout, backend.gspc
        self.cv = threading.Condition()
        self.state = dict(port="", mode="", busy=False, detail="", error="", events=0)
        self.job = None
        self.closed = False
        self.session_id = 0
        self.thread = threading.Thread(target=self._run, name="shoal-usb", daemon=True)
        self.thread.start()

    def status(self):
        with self.cv:
            return self.state.copy()

    def select(self, port):
        with self.cv:
            if self.state["busy"]:
                raise ValueError("A USB transfer is in progress.")
            self.session_id += 1
            self.state.update(port=port, mode="", detail="", error="", events=0)
            self.cv.notify_all()

    def request(self, job):
        with self.cv:
            if job != "layout":
                raise ValueError("Unknown USB operation.")
            if self.state["mode"] != "pointer" or self.state["busy"]:
                raise ValueError("Layout push requires a connected, idle board with layout support.")
            self.job = job
            self.state.update(busy=True, detail="Queued", error="")
            self.cv.notify_all()

    def close(self):
        with self.cv:
            self.closed = True
            self.cv.notify_all()
        self.thread.join()

    def _run(self):
        while True:
            with self.cv:
                self.cv.wait_for(lambda: self.closed or self.state["port"])
                if self.closed:
                    return
                session, port = self.session_id, self.state["port"]
            try:
                with open_device(port, 115200) as ser, self.rpc() as peer:
                    self._connected(session, ser, peer)
            except (OSError, EOFError, RuntimeError, ValueError, ImportError, queue.Empty) as exc:
                with self.cv:
                    if self.session_id == session:
                        self.job = None
                        self.state.update(mode="", busy=False, error=str(exc) or "Link interrupted")
                        # Let the device expire its 8 s block read and 2 s CRC read.
                        retry_delay = 11 if isinstance(exc, UploadInterrupted) else 1.5
                        self.cv.wait_for(lambda: self.closed or self.session_id != session, timeout=retry_delay)

    def _connected(self, session, ser, peer):
        def active():
            return not self.closed and self.session_id == session

        def progress(message):
            with self.cv:
                if not active():
                    raise InterruptedError("USB session ended.")
                self.state["detail"] = message

        soc = board_profile(ser)
        mode = "tap"
        if soc:
            ser.write(b"touchstream on\n")
            ack = read_token(ser, ("TOUCHSTREAM ",), timeout=2)
            if ack != "TOUCHSTREAM ON":
                raise ValueError(f"Unexpected touch reply: {ack}")
            mode = "pointer"
        contact = None
        last_sample = 0.
        pressed_at = 0.

        def pointer(x, y, down):
            nonlocal contact, last_sample, pressed_at
            if not down and contact is not None:
                # Let the native observer sample even a very short press.
                time.sleep(max(0., .045 - (time.monotonic() - pressed_at)))
            reply = peer.call("feed_pointer", {"x": x, "y": y, "pressed": down}, timeout=2)
            if not reply.get("result", {}).get("ok"):
                raise RuntimeError("GSP rejected pointer input.")
            last_sample = time.monotonic()
            if down and contact is None:
                pressed_at = last_sample
            contact = (x, y) if down else None
            with self.cv:
                if active():
                    self.state["events"] += 1

        def line_received(line):
            if not active():
                raise InterruptedError("USB session ended.")
            if "SHOAL_READY target=" in line:
                raise ConnectionError("Board restarted")
            if mode == "pointer":
                match = POINTER.fullmatch(line)
                if not match:
                    return
                action = match[1]
                x, y = int(match[2]), int(match[3])
                if not (0 <= x < 1024 and 0 <= y < 600):
                    return
                if action == "DOWN" or contact is not None:
                    pointer(x, y, action != "UP")
            else:
                match = TAP.search(line)
                if match:
                    x, y = map(int, match.groups())
                    if 0 <= x < 1024 and 0 <= y < 600:
                        pointer(x, y, True)
                        pointer(x, y, False)

        pending = bytearray()
        idle = True
        try:
            with self.cv:
                if not active():
                    return
                self.state.update(mode=mode, error="")
            while active():
                with self.cv:
                    job, self.job = self.job, None
                if job:
                    idle = False
                    try:
                        with tempfile.TemporaryDirectory(prefix="shoal-push-") as tmp:
                            push_layout(ser, self.gspc, self.layout, Path(tmp), soc, line_received, progress)
                        progress("Layout active")
                    except (ValueError, subprocess.SubprocessError) as exc:
                        progress(f"Push failed: {exc}")
                    except (OSError, EOFError, RuntimeError, queue.Empty) as exc:
                        progress(f"Push failed: {exc}")
                        raise
                    idle = True
                    with self.cv:
                        self.state["busy"] = False
                chunk = ser.read_until(b"\n", size=1024)
                pending.extend(chunk)
                if chunk.endswith(b"\n"):
                    line_received(ANSI.sub("", pending.decode(errors="replace")).strip())
                    pending.clear()
                elif len(pending) > 4096:
                    pending.clear()
                if contact and time.monotonic() - last_sample > 1.5:
                    pointer(*contact, False)
        finally:
            if contact:
                with suppress(OSError, EOFError, RuntimeError, queue.Empty):
                    pointer(*contact, False)
            if idle and mode == "pointer":
                with suppress(OSError):
                    ser.write(b"touchstream off\n")
