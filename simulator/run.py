#!/usr/bin/env python3
"""Build and run the ESP-Shoal C backend in Espressif's GSP browser simulator."""

import argparse
from contextlib import ExitStack
import functools
import hashlib
import json
import os
import shutil
import signal
import subprocess
import sys
import tempfile
import time
import venv
import webbrowser
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from urllib.parse import urlencode, urlsplit

ROOT = Path(__file__).resolve().parents[1]
GSP_COMMIT = "53a328e0ab772480137dabb6a9ac11aaa04b7222"
GSP_REMOTE = "https://github.com/espressif/esp-gsp.git"
CACHE = Path(os.environ.get("XDG_CACHE_HOME", Path.home() / ".cache")) / "esp-shoal"


def output(argv):
    return subprocess.check_output(argv, text=True).strip()


def source_checkout():
    source = CACHE / "sdk" / GSP_COMMIT
    if not source.exists():
        source.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.TemporaryDirectory(dir=source.parent) as scratch:
            clone = Path(scratch) / "checkout"
            subprocess.run(["git", "init", "-q", str(clone)], check=True)
            subprocess.run(
                [
                    "git",
                    "-C",
                    str(clone),
                    "fetch",
                    "--quiet",
                    "--depth",
                    "1",
                    GSP_REMOTE,
                    GSP_COMMIT,
                ],
                check=True,
            )
            subprocess.run(
                ["git", "-C", str(clone), "checkout", "-q", "--detach", GSP_COMMIT],
                check=True,
            )
            if not source.exists():
                clone.rename(source)
    if output(["git", "-C", str(source), "rev-parse", "HEAD"]) != GSP_COMMIT:
        raise ValueError(f"Unexpected GSP revision in {source}")
    return source


def tools():
    manager = CACHE / "manager"
    python = manager / ("Scripts/python.exe" if os.name == "nt" else "bin/python")
    if not python.exists():
        venv.EnvBuilder(with_pip=True).create(manager)
    check = subprocess.run(
        [
            python,
            "-c",
            "from importlib.metadata import version;"
            "assert version('esp-gsp-tools') == '0.1.2'",
        ],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
    )
    if check.returncode:
        subprocess.run(
            [python, "-m", "pip", "install", "esp-gsp-tools==0.1.2"], check=True
        )
    # The official manager verifies downloaded artifacts before publishing them.
    result = []
    for name, ver in (("gspc", "0.13.0"), ("sim", "1.12.1")):
        result.append(output([python, "-m", "gsp.manager", "install", name, ver]))
    return result


def build():
    for program in ("cmake", "git"):
        if shutil.which(program) is None:
            raise ValueError(f"Install {program} to run the simulator")
    CACHE.mkdir(parents=True, exist_ok=True)
    component = source_checkout()
    gspc, sim = tools()
    checkout_id = hashlib.sha256(os.fsencode(ROOT)).hexdigest()[:12]
    out = CACHE / f"build-{checkout_id}"
    subprocess.run(
        [
            "cmake",
            "-S",
            str(ROOT / "simulator/backend"),
            "-B",
            str(out),
            f"-DESP_GSP_COMPONENT_DIR={component}",
            f"-DGSPC_EXECUTABLE={gspc}",
            "-DCMAKE_BUILD_TYPE=Release",
        ],
        check=True,
    )
    subprocess.run(
        [
            "cmake",
            "--build",
            str(out),
            "--config",
            "Release",
            "--parallel",
            "4",
            "--target",
            "aquarium",
        ],
        check=True,
    )
    manifest = json.loads((out / "aquarium-Release.json").read_text())
    return sim, manifest


class Web(SimpleHTTPRequestHandler):
    def do_GET(self):
        if urlsplit(self.path).path == "/" and not urlsplit(self.path).query:
            self.send_response(302)
            self.send_header("Location", "/?" + urlencode({"ws": self.server.ws_url}))
            self.end_headers()
        else:
            super().do_GET()


def stop(process):
    if process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=4)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


def host(args):
    sim, manifest = build()
    if args.prepare:
        return
    handler = functools.partial(Web, directory=str(ROOT / "simulator/web"))
    with (
        ThreadingHTTPServer(("127.0.0.1", args.port), handler) as server,
        tempfile.TemporaryDirectory(prefix="esp-shoal-") as session,
    ):
        ready = Path(session) / "gsp.json"
        command = [
            sim,
            "--bundle",
            manifest["bundle"],
            "--api-json",
            manifest["api_json"],
            "--backend-enable",
            "--backend-required",
            "--visual-listen",
            "127.0.0.1:0",
            "--api-listen",
            "tcp://127.0.0.1:0",
            "--fps",
            "60",
            "--frames",
            "0",
            "--ready-file",
            str(ready),
        ]
        env = {**os.environ, "SHOAL_SEED": str(args.seed), "SHOAL_FPS": str(args.fps)}
        if args.school_size is not None:
            env["SHOAL_SCHOOL_SIZE"] = str(args.school_size)
        with ExitStack() as children:
            process = subprocess.Popen(command, cwd=ROOT / "assets", env=env)
            children.callback(stop, process)
            deadline = time.monotonic() + 40
            while not ready.is_file():
                if process.poll() is not None:
                    raise RuntimeError(
                        f"GSP host exited during startup ({process.returncode})"
                    )
                if time.monotonic() > deadline:
                    raise RuntimeError("GSP host did not announce its endpoints")
                time.sleep(0.05)
            info = json.loads(ready.read_text())
            backend = subprocess.Popen(
                [manifest["executable"], "--endpoint", info["backend"]],
                cwd=ROOT / "assets",
                env=env,
            )
            children.callback(stop, backend)
            address = urlsplit(info["browser"]).netloc
            server.ws_url = f"ws://{address}/ws"
            url = f"http://127.0.0.1:{server.server_port}/?" + urlencode(
                {"ws": server.ws_url}
            )
            print(f"ESP-Shoal {url}\nGSP control {info['api']}", flush=True)
            if args.ready_file:
                args.ready_file.write_text(
                    json.dumps({**info, "url": url, "ws": server.ws_url})
                )
            if not args.no_browser:
                webbrowser.open(url)
            server.timeout = 0.25
            while process.poll() is None and backend.poll() is None:
                server.handle_request()
            if backend.returncode:
                raise RuntimeError(
                    f"Aquarium backend exited with code {backend.returncode}"
                )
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
        help="prepare tools and build without starting",
    )
    parser.add_argument(
        "--ready-file", type=Path, help="write resolved local endpoints as JSON"
    )
    args = parser.parse_args()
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
