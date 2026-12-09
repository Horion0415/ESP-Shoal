#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Run the ESP-Shoal Studio aquarium in Espressif's native GSP simulator."""

import argparse
import functools
import json
import os
import signal
import subprocess
import sys
import tempfile
import threading
import webbrowser
from contextlib import closing
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlencode, urlsplit

from device import DeviceLink, serial_ports
from gsp_session import Backend, open_session
from sd_export import export_pack

ROOT = Path(__file__).resolve().parents[1]


def default_assets_dir():
    pack = ROOT / "assets/pack"
    return pack if (pack / "pack.bin").is_file() else ROOT / "assets"


class StudioHandler(SimpleHTTPRequestHandler):
    def log_message(self, fmt, *args):
        # Keep terminal clean unless debugging API errors
        if len(args) >= 2 and str(args[1]).startswith(("4", "5")):
            super().log_message(fmt, *args)

    def _send_json(self, payload, status=200):
        body = json.dumps(payload, ensure_ascii=False).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        parsed = urlsplit(self.path)
        if parsed.path == "/" and not parsed.query:
            self.send_response(302)
            self.send_header("Location", "/?" + urlencode({"ws": self.server.ws_url}))
            self.end_headers()
            return
        if parsed.path == "/api/device/ports":
            try:
                self._send_json({"ports": serial_ports()})
            except ImportError:
                self._send_json({"ports": [], "error": "Install pyserial in the Python environment running Studio."})
            return
        if parsed.path == "/api/state":
            st_file = self.server.state_file
            if st_file and st_file.is_file():
                try:
                    data = json.loads(st_file.read_text(encoding="utf-8"))
                    data["device"] = self.server.device.status()
                    self._send_json(data)
                    return
                except Exception:
                    pass
            self._send_json({"ready": False, "device": self.server.device.status()})
            return
        if parsed.path == "/api/manifest":
            mf = self.server.assets_dir / "pack.json"
            if mf.is_file():
                try:
                    data = json.loads(mf.read_text(encoding="utf-8"))
                    data["assets_dir"] = str(self.server.assets_dir)
                    self._send_json(data)
                    return
                except Exception:
                    pass
            self._send_json({
                "version": 1,
                "assets_dir": str(self.server.assets_dir),
                "habitats": [
                    {"id": "wood", "label": "WOOD", "marine": False},
                    {"id": "river", "label": "RIVER", "marine": False},
                    {"id": "blackwater", "label": "AMBER", "marine": False},
                ],
                "species": [
                    {"id": "neon-tetra", "name": "NEON", "marine": False, "bottom": False},
                    {"id": "bronze-cory", "name": "BRONZE", "marine": False, "bottom": True},
                    {"id": "cherry-barb", "name": "CHERRY", "marine": False, "bottom": False},
                    {"id": "harlequin", "name": "RASBORA", "marine": False, "bottom": False},
                    {"id": "honey-gourami", "name": "HONEY", "marine": False, "bottom": False},
                    {"id": "panda-cory", "name": "PANDA", "marine": False, "bottom": True},
                ],
                "stocks": [
                    {"name": "MIXED", "marine": False},
                    {"name": "NEON", "marine": False},
                    {"name": "CHERRY", "marine": False},
                    {"name": "RASBORA", "marine": False},
                    {"name": "HONEY", "marine": False},
                    {"name": "BRONZE", "marine": False},
                    {"name": "PANDA", "marine": False},
                ],
            })
            return
        super().do_GET()

    def do_POST(self):
        parsed = urlsplit(self.path)
        origin = self.headers.get("Origin")
        host = self.headers.get("Host", "")
        if host != f"127.0.0.1:{self.server.server_port}" and host != f"localhost:{self.server.server_port}":
            self._send_json({"ok": False, "error": "Use the local Studio URL."}, status=403)
            return
        if origin and origin != "http://" + host:
            self._send_json({"ok": False, "error": "Foreign origin."}, status=403)
            return
        try:
            length = int(self.headers.get("Content-Length", "0"))
            if not 0 < length <= 65536 or self.headers.get_content_type() != "application/json":
                raise ValueError
            body = json.loads(self.rfile.read(length))
            if not isinstance(body, dict):
                raise ValueError
        except (ValueError, UnicodeError):
            self._send_json({"ok": False, "error": "Expected a JSON object."}, status=400)
            return

        if parsed.path == "/api/device":
            try:
                action = body.get("action")
                if action == "connect":
                    port = body.get("port")
                    if not isinstance(port, str) or port not in {p["port"] for p in serial_ports()}:
                        raise ValueError("Select an available USB serial port.")
                    self.server.device.select(port)
                elif action == "disconnect":
                    self.server.device.select("")
                elif action == "layout":
                    self.server.device.request(action)
                else:
                    raise ValueError("Unknown USB action.")
                self._send_json({"ok": True, "device": self.server.device.status()})
            except (ImportError, OSError, ValueError) as exc:
                self._send_json({"ok": False, "error": str(exc)}, status=400)
            return
        if parsed.path == "/api/cmd":
            cmd = body.get("cmd")
            if not isinstance(cmd, str) or not cmd.strip() or len(cmd) > 256 or not cmd.isascii() or not cmd.isprintable():
                self._send_json({"ok": False, "error": "Expected one Studio command."}, status=400)
                return
            with self.server.ctrl_lock:
                with open(self.server.ctrl_file, "a", encoding="utf-8") as fh:
                    fh.write(cmd + "\n")
            self._send_json({"ok": True})
            return

        if parsed.path == "/api/export-sd":
            target = body.get("target", "")
            if not isinstance(target, str):
                self._send_json({"ok": False, "error": "Expected a directory name."}, status=400)
                return
            try:
                with self.server.export_lock:
                    dest, total = export_pack(self.server.assets_dir, target.strip(), self.server.checker, ROOT / "exports")
                self._send_json({
                    "ok": True,
                    "path": str(dest.resolve()),
                    "bytes": total,
                    "hint": "Copy this 'shoal' directory to the root of your FAT32 microSD card (/sdcard/shoal).",
                })
            except (ValueError, OSError, subprocess.CalledProcessError) as exc:
                self._send_json({"ok": False, "error": str(exc)}, status=400)
            return

        self._send_json({"ok": False, "error": "not found"}, status=404)


def host(args):
    backend = Backend.prepare(ROOT / "simulator/backend", "aquarium")
    env = {**os.environ, "SHOAL_SEED": str(args.seed), "SHOAL_FPS": str(args.fps)}
    if args.school_size is not None:
        env["SHOAL_SCHOOL_SIZE"] = str(args.school_size)
    manifest = backend.build()
    binary = Path(manifest["executable"])
    checker = binary.with_name("aquarium_check_assets" + binary.suffix)
    if args.prepare or args.scenario:
        subprocess.run([checker], cwd=args.assets_dir, check=True)
    if args.prepare:
        return
    if args.scenario:
        options = [
            "--host",
            backend.simulator,
            "--socket-backend",
            "--scenario",
            args.scenario.resolve(),
        ]
        if args.report_dir:
            options.extend(["--report-dir", args.report_dir.resolve()])
        backend.run_tool("run.py", options, cwd=args.assets_dir, env=env)
        return

    with tempfile.TemporaryDirectory(prefix="shoal-studio-") as ipc_dir:
        ctrl_file = Path(ipc_dir) / "ctrl.txt"
        ctrl_file.touch()
        state_file = Path(ipc_dir) / "state.json"
        env["SHOAL_CTRL_FILE"] = str(ctrl_file)
        env["SHOAL_STATE_FILE"] = str(state_file)
        handler = functools.partial(StudioHandler, directory=str(ROOT / "simulator/web"))
        with (
            ThreadingHTTPServer(("127.0.0.1", args.port), handler) as server,
            open_session(
                backend,
                manifest,
                asset_dir=args.assets_dir,
                env=env,
                fps=args.fps,
                ready_env="SHOAL_BACKEND_READY",
            ) as session,
        ):
            info, process, app = session
            with closing(DeviceLink(backend, info["api"], args.layout)) as device:
                server.device = device
                if args.device:
                    device.select(args.device)
                address = urlsplit(info["browser"]).netloc
                server.ws_url = f"ws://{address}/ws"
                server.ctrl_file = ctrl_file
                server.state_file = state_file
                server.assets_dir = args.assets_dir
                server.ctrl_lock = threading.Lock()
                server.export_lock = threading.Lock()
                server.checker = checker
                url = f"http://127.0.0.1:{server.server_port}/?" + urlencode(
                    {"ws": server.ws_url}
                )
                print(
                    f"ESP-Shoal Studio {url}\nAssets {args.assets_dir}\nGSP control {info['api']}",
                    flush=True,
                )
                if args.ready_file:
                    with tempfile.NamedTemporaryFile(
                        mode="w", dir=args.ready_file.parent, delete=False
                    ) as handle:
                        json.dump({**info, "url": url, "ws": server.ws_url}, handle)
                    Path(handle.name).replace(args.ready_file)
                if not args.no_browser:
                    webbrowser.open(url)
                server.timeout = 0.25
                while process.poll() is None and app.poll() is None:
                    server.handle_request()
                if app.returncode:
                    raise RuntimeError(f"Aquarium backend exited with code {app.returncode}")
                if process.returncode:
                    raise RuntimeError(f"GSP host exited with code {process.returncode}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--port", type=int, default=8080, help="web UI port, 0 to select a free port"
    )
    parser.add_argument(
        "--fps",
        type=int,
        choices=(30, 60),
        default=60,
        help="requested aquarium refresh rate",
    )
    parser.add_argument("--seed", type=lambda v: int(v, 0), default=0x53484F41)
    parser.add_argument(
        "--school-size",
        type=int,
        choices=range(1, 24),
        help="base fish population, plus one bottom feeder",
    )
    parser.add_argument("--device", metavar="PORT", help="connect a board's USB serial port on startup")
    parser.add_argument("--layout", type=Path, metavar="SCENE", help="GSP scene JSON to compile for USB layout pushes")
    parser.add_argument("--no-browser", action="store_true")
    parser.add_argument(
        "--prepare",
        action="store_true",
        help="build and validate the selected asset directory without starting",
    )
    parser.add_argument(
        "--ready-file", type=Path, help="write resolved local endpoints as JSON"
    )
    parser.add_argument(
        "--assets-dir",
        type=Path,
        default=default_assets_dir(),
        help="directory containing an aquarium pack or embedded-format artwork",
    )
    parser.add_argument(
        "--scenario", type=Path, help="run an official GSP scenario and exit"
    )
    parser.add_argument("--report-dir", type=Path, help="new scenario report directory")
    args = parser.parse_args()
    if (args.device or args.layout) and (args.prepare or args.scenario):
        parser.error("--device and --layout require an interactive Studio session")
    if args.layout:
        args.layout = args.layout.resolve()
        if not args.layout.is_file():
            parser.error("--layout must name a GSP scene JSON file")
    args.assets_dir = args.assets_dir.resolve()
    if not args.assets_dir.is_dir():
        parser.error("--assets-dir must be a directory")
    if args.report_dir and not args.scenario:
        parser.error("--report-dir requires --scenario")
    if args.scenario and (args.prepare or args.ready_file):
        parser.error("--scenario is a separate headless session")
    if not 0 <= args.port <= 65535 or not 0 <= args.seed <= 0xFFFFFFFF:
        parser.error(
            "port must be 0..65535 and seed must be an unsigned 32-bit integer"
        )
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    try:
        host(args)
    except KeyboardInterrupt:
        pass
    except (OSError, ValueError, RuntimeError, subprocess.CalledProcessError) as exc:
        parser.exit(1, f"ESP-Shoal: {exc}\n")


if __name__ == "__main__":
    main()
