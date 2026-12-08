# SPDX-License-Identifier: Apache-2.0
"""Prepare a native GSP backend and own the processes for one local session."""

import hashlib
import json
import os
import signal
import subprocess
import sys
import tempfile
import time
import venv
from contextlib import ExitStack, contextmanager
from dataclasses import dataclass
from pathlib import Path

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


def install_tools():
    manager = CACHE / "manager"
    python = manager / ("Scripts/python.exe" if os.name == "nt" else "bin/python")
    if not python.exists():
        venv.EnvBuilder(with_pip=True).create(manager)
    check = subprocess.run(
        [
            python,
            "-c",
            "from importlib.metadata import version; assert version('esp-gsp-tools') == '0.1.2'",
        ],
        check=False,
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


@dataclass(frozen=True)
class Backend:
    project: Path
    target: str
    component: Path
    gspc: str
    simulator: str
    build_dir: Path

    @classmethod
    def prepare(cls, project, target):
        project = Path(project).resolve()
        checkout = hashlib.sha256(os.fsencode(project)).hexdigest()[:12]
        component = source_checkout()
        gspc, sim = install_tools()
        return cls(project, target, component, gspc, sim, CACHE / f"build-{checkout}")

    def run_tool(self, script, extra=(), *, cwd=None, env=None):
        tool = self.component / "tools" / "sim_bridge" / script
        argv = [
            sys.executable,
            tool,
            "--project",
            self.project,
            "--target",
            self.target,
            "--component-dir",
            self.component,
            "--gspc",
            self.gspc,
            "--build-dir",
            self.build_dir,
            *extra,
        ]
        # The scenario runner handles Ctrl+C by shutting down its own GSP processes.
        windows = os.name == "nt"
        proc = subprocess.Popen(
            argv,
            cwd=cwd,
            env=env,
            start_new_session=not windows,
            creationflags=subprocess.CREATE_NEW_PROCESS_GROUP if windows else 0,
        )
        try:
            code = proc.wait()
            if code:
                raise subprocess.CalledProcessError(code, argv)
        finally:
            if proc.poll() is None:
                proc.send_signal(signal.CTRL_BREAK_EVENT if windows else signal.SIGINT)
                try:
                    proc.wait(timeout=8)
                except subprocess.TimeoutExpired:
                    stop(proc)

    def build(self):
        self.run_tool("build.py")
        return json.loads((self.build_dir / f"{self.target}-Release.json").read_text())


def stop(process):
    if process.poll() is None:
        process.terminate()
        try:
            process.wait(timeout=4)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()


@contextmanager
def open_session(backend, manifest, *, asset_dir, env=None, fps=60, ready_env=None):
    """Yield the official endpoints and child processes until the caller exits."""
    with (
        tempfile.TemporaryDirectory(prefix="gsp-session-") as tmp,
        ExitStack() as children,
    ):
        ready = Path(tmp) / "ready.json"
        command = [
            backend.simulator,
            "--bundle",
            manifest["bundle"],
            "--backend-enable",
            "--backend-required",
            "--visual-listen",
            "127.0.0.1:0",
            "--api-listen",
            "tcp://127.0.0.1:0",
            "--fps",
            str(fps),
            "--frames",
            "0",
            "--ready-file",
            ready,
        ]
        if manifest.get("api_json"):
            command.extend(["--api-json", manifest["api_json"]])
        host = subprocess.Popen(command, cwd=asset_dir, env=env)
        children.callback(stop, host)
        deadline = time.monotonic() + 40
        while not ready.is_file():
            if host.poll() is not None:
                raise RuntimeError(
                    f"GSP host exited during startup ({host.returncode})"
                )
            if time.monotonic() > deadline:
                raise RuntimeError("GSP host did not announce its endpoints")
            time.sleep(0.05)
        info = json.loads(ready.read_text())
        app_env = env
        app_ready = Path(tmp) / "backend.ready"
        if ready_env:
            app_env = {
                **(os.environ if env is None else env),
                ready_env: str(app_ready),
            }
        app = subprocess.Popen(
            [manifest["executable"], "--endpoint", info["backend"]],
            cwd=asset_dir,
            env=app_env,
        )
        children.callback(stop, app)
        if ready_env:
            deadline = time.monotonic() + 40
            while not app_ready.is_file():
                if app.poll() is not None or host.poll() is not None:
                    raise RuntimeError(
                        "The native backend exited during initialization"
                    )
                if time.monotonic() >= deadline:
                    raise RuntimeError(
                        "The native backend did not finish initialization"
                    )
                time.sleep(0.025)
        yield info, host, app
