#!/usr/bin/env python3
# SPDX-License-Identifier: Apache-2.0
"""Run the ESP-Shoal aquarium in Espressif's GSP simulator."""

import argparse
import functools
import json
import os
import signal
import subprocess
import sys
import tempfile
import webbrowser
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlencode, urlsplit

from gsp_session import Backend, open_session

ROOT = Path(__file__).resolve().parents[1]


class Web(SimpleHTTPRequestHandler):
    def do_GET(self):
        if urlsplit(self.path).path == "/" and not urlsplit(self.path).query:
            self.send_response(302)
            self.send_header("Location", "/?" + urlencode({"ws": self.server.ws_url}))
            self.end_headers()
        else:
            super().do_GET()


def host(args):
    backend = Backend.prepare(ROOT / "simulator/backend", "aquarium")
    env = {**os.environ, "SHOAL_SEED": str(args.seed), "SHOAL_FPS": str(args.fps)}
    if args.school_size is not None:
        env["SHOAL_SCHOOL_SIZE"] = str(args.school_size)
    manifest = backend.build()
    if args.prepare or args.scenario:
        binary = Path(manifest["executable"])
        checker = binary.with_name("aquarium_check_assets" + binary.suffix)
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
    handler = functools.partial(Web, directory=str(ROOT / "simulator/web"))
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
        address = urlsplit(info["browser"]).netloc
        server.ws_url = f"ws://{address}/ws"
        url = f"http://127.0.0.1:{server.server_port}/?" + urlencode(
            {"ws": server.ws_url}
        )
        print(f"ESP-Shoal {url}\nGSP control {info['api']}", flush=True)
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
        choices=range(1, 16),
        help="base fish population, plus one bottom feeder",
    )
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
        default=ROOT / "assets",
        help="directory of packed aquarium assets",
    )
    parser.add_argument(
        "--scenario", type=Path, help="run an official GSP scenario and exit"
    )
    parser.add_argument("--report-dir", type=Path, help="new scenario report directory")
    args = parser.parse_args()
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
